#include "Engine.h"
#include "Pulse.h"
#include <algorithm>
#include <cstdlib>

namespace vm
{
static const juce::uint32 busPalette[kMaxBuses] = {
    0xff4c9aff, 0xffb57bff, 0xff3ddc97, 0xffffb547, 0xffff6b8b, 0xff5ed3e6, 0xffc8e05a, 0xffff8a5b };

Strip::Strip()
{
    for (auto& d : sendDb)   d.store (0.0f);
    for (auto& m : sendMute) m.store (false);
    for (auto& o : sendOn)   o.store (true);
    buffer.setSize (2, kMaxBlock);
}

Bus::Bus() { buffer.setSize (2, kMaxBlock); }

static void rampStereo (float* l, float* r, int n, float& current, float target) noexcept
{
    float c = current;
    applyGainRamp (l, n, c, target);
    applyGainRamp (r, n, current, target);
}

static void addStereo (float* dl, float* dr, const float* l, const float* r, int n, float& current, float target) noexcept
{
    float c = current;
    addWithGainRamp (dl, l, n, c, target);
    addWithGainRamp (dr, r, n, current, target);
}

//==============================================================================
Engine::Engine() { monitorBuffer.setSize (2, kMaxBlock); }
Engine::~Engine() { stop(); }

bool Engine::start (juce::String& error)
{
    if (client != nullptr) return true;

    // Ask PipeWire for a reasonably low latency unless the user overrides it.
    ::setenv ("PIPEWIRE_LATENCY", "256/48000", 0);

    jack_status_t status {};
    client = jack_client_open (kAppName, JackNoStartServer, &status);
    if (client == nullptr)
    {
        error = "Could not connect to the audio server (PipeWire/JACK).\n"
                "Make sure pipewire and pipewire-jack are installed and running.";
        return false;
    }

    clientName = jack_get_client_name (client);
    sampleRate = (double) jack_get_sample_rate (client);
    blockSize = (int) jack_get_buffer_size (client);

    jack_set_process_callback (client, processCallback, this);
    jack_set_sample_rate_callback (client, sampleRateCallback, this);
    jack_set_buffer_size_callback (client, bufferSizeCallback, this);
    jack_set_port_registration_callback (client, portRegistrationCallback, this);
    jack_set_port_connect_callback (client, portConnectCallback, this);
    jack_on_shutdown (client, shutdownCallback, this);

    monitorOut[0] = registerPort ("monitor_L", false);
    monitorOut[1] = registerPort ("monitor_R", false);

    if (jack_activate (client) != 0)
    {
        error = "Could not activate the audio client.";
        jack_client_close (client);
        client = nullptr;
        return false;
    }
    return true;
}

void Engine::stop()
{
    if (client != nullptr)
    {
        jack_deactivate (client);
        jack_client_close (client);
        client = nullptr;
    }
    for (auto& s : strips) destroySink (*s);
    for (auto& b : buses) if (b) destroyMic (*b);
    strips.clear();
    for (auto& b : buses) b.reset();
    mixOrder.clear();
}

//==============================================================================
jack_port_t* Engine::registerPort (const juce::String& name, bool isInput)
{
    if (client == nullptr) return nullptr;
    return jack_port_register (client, name.toRawUTF8(), JACK_DEFAULT_AUDIO_TYPE,
                               isInput ? JackPortIsInput : JackPortIsOutput, 0);
}

void Engine::unregisterPort (jack_port_t*& p)
{
    if (client != nullptr && p != nullptr) jack_port_unregister (client, p);
    p = nullptr;
}

juce::String Engine::uniqueDescription (const juce::String& base) const
{
    auto taken = [this] (const juce::String& d)
    {
        for (auto& s : strips) if (s->sinkDescription == d) return true;
        for (auto& b : buses)  if (b && b->micDescription == d) return true;
        return false;
    };
    auto d = base;
    for (int i = 2; taken (d); ++i) d = base + " " + juce::String (i);
    return d;
}

void Engine::createSink (Strip& s)
{
    if (client == nullptr) return; // no audio server (or UI preview): don't touch the system
    s.sinkNodeName = nodePrefix() + "ch" + juce::String (s.id);
    s.sinkDescription = uniqueDescription ("VMix " + s.name);
    s.pulseModule = pulse::createVirtualSink (s.sinkNodeName, s.sinkDescription);
    graphChanged = true;
}

void Engine::destroySink (Strip& s)
{
    pulse::unloadModule (s.pulseModule);
    s.pulseModule = -1;
    s.sinkDescription.clear();
}

void Engine::createMic (Bus& b)
{
    if (client == nullptr) return;
    b.micNodeName = nodePrefix() + "mix" + juce::String (b.slot);
    b.micDescription = uniqueDescription ("VMix " + b.name + " Mix");
    b.pulseModule = pulse::createVirtualSource (b.micNodeName, b.micDescription);
    graphChanged = true;
}

void Engine::destroyMic (Bus& b)
{
    pulse::unloadModule (b.pulseModule);
    b.pulseModule = -1;
    b.micDescription.clear();
}

//==============================================================================
Strip* Engine::addStrip (Strip::Kind kind, const juce::String& name, const juce::String& device, int forcedId)
{
    auto s = std::make_unique<Strip>();
    s->id = forcedId > 0 ? forcedId : nextStripId;
    nextStripId = juce::jmax (nextStripId, s->id + 1);
    s->kind = kind;
    s->name = sanitiseName (name);
    s->device = device;
    s->in[0] = registerPort ("ch" + juce::String (s->id) + "_L", true);
    s->in[1] = registerPort ("ch" + juce::String (s->id) + "_R", true);
    if (kind == Strip::Kind::Virtual) createSink (*s);
    s->fx.prepare (sampleRate);

    auto* raw = s.get();
    {
        const juce::SpinLock::ScopedLockType sl (topology);
        strips.push_back (std::move (s));
    }
    graphChanged = true;
    sendChangeMessage();
    return raw;
}

void Engine::removeStrip (Strip* s)
{
    std::unique_ptr<Strip> owned;
    {
        const juce::SpinLock::ScopedLockType sl (topology);
        for (auto it = strips.begin(); it != strips.end(); ++it)
            if (it->get() == s) { owned = std::move (*it); strips.erase (it); break; }
    }
    if (! owned) return;
    unregisterPort (owned->in[0]);
    unregisterPort (owned->in[1]);
    destroySink (*owned);
    owned.reset();
    sendChangeMessage();
}

void Engine::renameStrip (Strip* s, const juce::String& newName)
{
    auto n = sanitiseName (newName);
    if (n == s->name) return;
    s->name = n;
    if (s->kind == Strip::Kind::Virtual)
    {
        destroySink (*s);
        createSink (*s);
    }
    sendChangeMessage();
}

void Engine::setStripDevice (Strip* s, const juce::String& device)
{
    s->device = device;
    graphChanged = true;
    sendChangeMessage();
}

void Engine::moveStrip (Strip* s, int newIndex)
{
    {
        const juce::SpinLock::ScopedLockType sl (topology);
        auto it = std::find_if (strips.begin(), strips.end(), [s] (auto& p) { return p.get() == s; });
        if (it == strips.end()) return;
        const int from = (int) std::distance (strips.begin(), it);
        newIndex = juce::jlimit (0, (int) strips.size() - 1, newIndex);
        if (from == newIndex) return;
        // rotate instead of erase + insert: no reallocation while the audio thread is locked out
        if (from < newIndex) std::rotate (it, it + 1, strips.begin() + newIndex + 1);
        else                 std::rotate (strips.begin() + newIndex, it, it + 1);
    }
    sendChangeMessage();
}

Strip* Engine::findStrip (int id) const
{
    for (auto& s : strips) if (s->id == id) return s.get();
    return nullptr;
}

//==============================================================================
int Engine::getNumBuses() const
{
    int n = 0;
    for (auto& b : buses) if (b) ++n;
    return n;
}

Bus* Engine::addBus (const juce::String& name, bool virtualMic, int forcedSlot)
{
    int slot = -1;
    if (juce::isPositiveAndBelow (forcedSlot, kMaxBuses) && buses[(size_t) forcedSlot] == nullptr)
        slot = forcedSlot;
    else
        for (int i = 0; i < kMaxBuses; ++i) if (buses[(size_t) i] == nullptr) { slot = i; break; }
    if (slot < 0) return nullptr;

    auto b = std::make_unique<Bus>();
    b->slot = slot;
    b->name = sanitiseName (name);
    b->colour = juce::Colour (busPalette[slot]);
    b->out[0] = registerPort ("mix" + juce::String (slot) + "_L", false);
    b->out[1] = registerPort ("mix" + juce::String (slot) + "_R", false);
    b->virtualMic = virtualMic;
    if (virtualMic) createMic (*b);
    b->fx.prepare (sampleRate);

    for (auto& s : strips) { s->sendDb[(size_t) slot] = 0.0f; s->sendMute[(size_t) slot] = false; s->sendOn[(size_t) slot] = true; }

    auto* raw = b.get();
    {
        const juce::SpinLock::ScopedLockType sl (topology);
        buses[(size_t) slot] = std::move (b);
    }
    mixOrder.push_back (slot);
    graphChanged = true;
    sendChangeMessage();
    return raw;
}

void Engine::removeBus (Bus* b)
{
    if (b == nullptr || getNumBuses() <= 1) return; // always keep one mix
    std::unique_ptr<Bus> owned;
    {
        const juce::SpinLock::ScopedLockType sl (topology);
        owned = std::move (buses[(size_t) b->slot]);
    }
    mixOrder.erase (std::remove (mixOrder.begin(), mixOrder.end(), owned->slot), mixOrder.end());
    if (monitorBus.load() == owned->slot && ! mixOrder.empty())
        monitorBus = mixOrder.front();
    unregisterPort (owned->out[0]);
    unregisterPort (owned->out[1]);
    destroyMic (*owned);
    owned.reset();
    sendChangeMessage();
}

void Engine::moveMix (int slot, int newIndex)
{
    auto it = std::find (mixOrder.begin(), mixOrder.end(), slot);
    if (it == mixOrder.end()) return;
    mixOrder.erase (it);
    newIndex = juce::jlimit (0, (int) mixOrder.size(), newIndex);
    mixOrder.insert (mixOrder.begin() + newIndex, slot);
    sendChangeMessage();
}

void Engine::renameBus (Bus* b, const juce::String& newName)
{
    auto n = sanitiseName (newName);
    if (n == b->name) return;
    b->name = n;
    if (b->virtualMic) { destroyMic (*b); createMic (*b); }
    sendChangeMessage();
}

void Engine::setBusVirtualMic (Bus* b, bool enabled)
{
    if (b->virtualMic == enabled) return;
    b->virtualMic = enabled;
    if (enabled) createMic (*b); else destroyMic (*b);
    graphChanged = true;
    sendChangeMessage();
}

void Engine::setBusOutputDevice (Bus* b, const juce::String& device)
{
    b->outputDevice = device;
    graphChanged = true;
    sendChangeMessage();
}

void Engine::setMonitorDevice (const juce::String& device)
{
    monitorDevice = device;
    graphChanged = true;
    sendChangeMessage();
}

void Engine::prepareAllChains()
{
    for (auto& s : strips) s->fx.prepare (sampleRate);
    for (auto& b : buses) if (b) b->fx.prepare (sampleRate);
}

//==============================================================================
// Device discovery & connection management (message thread)

static juce::String clientOf (jack_port_t* p)
{
    juce::String full (jack_port_name (p)), shortName (jack_port_short_name (p));
    return full.dropLastCharacters (shortName.length() + 1);
}

static juce::StringArray listClients (jack_client_t* c, unsigned long flags, const char* shortPrefix, const juce::String& self)
{
    juce::StringArray out;
    if (c == nullptr) return out;
    if (auto** ports = jack_get_ports (c, nullptr, JACK_DEFAULT_AUDIO_TYPE, flags))
    {
        for (int i = 0; ports[i] != nullptr; ++i)
            if (auto* p = jack_port_by_name (c, ports[i]))
            {
                if (! juce::String (jack_port_short_name (p)).startsWith (shortPrefix)) continue;
                auto cl = clientOf (p);
                if (cl == self || cl.startsWith ("VMix ")) continue;
                out.addIfNotAlreadyThere (cl);
            }
        jack_free (ports);
    }
    return out;
}

juce::StringArray Engine::getCaptureDevices() const  { return listClients (client, JackPortIsOutput, "capture_", clientName); }
juce::StringArray Engine::getPlaybackDevices() const { return listClients (client, JackPortIsInput, "playback_", clientName); }

juce::StringArray Engine::portsOfClient (const juce::String& clientName_, unsigned long flags, const juce::String& shortPrefix) const
{
    juce::StringArray out;
    if (client == nullptr || clientName_.isEmpty()) return out;
    if (auto** ports = jack_get_ports (client, nullptr, JACK_DEFAULT_AUDIO_TYPE, flags))
    {
        for (int i = 0; ports[i] != nullptr; ++i)
            if (auto* p = jack_port_by_name (client, ports[i]))
                if (clientOf (p) == clientName_ && juce::String (jack_port_short_name (p)).startsWith (shortPrefix))
                    out.add (ports[i]);
        jack_free (ports);
    }
    out.sort (true);
    return out;
}

juce::StringArray Engine::pickStereo (const juce::StringArray& ports, int ch)
{
    if (ports.isEmpty()) return {};
    if (ports.size() == 1) return { ports[0] };
    const char* suffix = ch == 0 ? "_FL" : "_FR";
    for (auto& p : ports) if (p.endsWith (suffix)) return { p };
    return { ports[juce::jmin (ch, ports.size() - 1)] };
}

juce::StringArray Engine::playbackPortsFor (const juce::String& device, int ch) const
{
    return pickStereo (portsOfClient (device, JackPortIsInput, "playback_"), ch);
}

void Engine::syncInput (jack_port_t* port, const juce::StringArray& wanted)
{
    if (port == nullptr) return;
    const char* me = jack_port_name (port);
    juce::StringArray current;
    if (auto** conns = jack_port_get_all_connections (client, port))
    {
        for (int i = 0; conns[i] != nullptr; ++i) current.add (conns[i]);
        jack_free (conns);
    }
    for (auto& c : current)
        if (! wanted.contains (c)) jack_disconnect (client, c.toRawUTF8(), me);
    for (auto& w : wanted)
        if (! current.contains (w) && jack_port_by_name (client, w.toRawUTF8()) != nullptr)
            jack_connect (client, w.toRawUTF8(), me);
}

void Engine::syncOutput (jack_port_t* port, const juce::StringArray& wanted)
{
    if (port == nullptr) return;
    const char* me = jack_port_name (port);
    juce::StringArray current;
    if (auto** conns = jack_port_get_all_connections (client, port))
    {
        for (int i = 0; conns[i] != nullptr; ++i) current.add (conns[i]);
        jack_free (conns);
    }
    for (auto& c : current)
        if (! wanted.contains (c)) jack_disconnect (client, me, c.toRawUTF8());
    for (auto& w : wanted)
        if (! current.contains (w) && jack_port_by_name (client, w.toRawUTF8()) != nullptr)
            jack_connect (client, me, w.toRawUTF8());
}

void Engine::reconcileConnections()
{
    if (client == nullptr) return;

    for (auto& s : strips)
    {
        for (int ch = 0; ch < 2; ++ch)
        {
            juce::StringArray wanted;
            if (s->kind == Strip::Kind::Virtual)
            {
                if (s->sinkDescription.isNotEmpty())
                    wanted.add (s->sinkDescription + (ch == 0 ? ":monitor_FL" : ":monitor_FR"));
            }
            else
            {
                wanted = pickStereo (portsOfClient (s->device, JackPortIsOutput, "capture_"), ch);
            }
            syncInput (s->in[ch], wanted);
        }
    }

    for (auto& b : buses)
    {
        if (! b) continue;
        for (int ch = 0; ch < 2; ++ch)
        {
            auto wanted = playbackPortsFor (b->outputDevice, ch);
            if (b->virtualMic && b->micDescription.isNotEmpty())
                wanted.add (b->micDescription + (ch == 0 ? ":input_FL" : ":input_FR"));
            syncOutput (b->out[ch], wanted);
        }
    }

    for (int ch = 0; ch < 2; ++ch)
        syncOutput (monitorOut[ch], playbackPortsFor (monitorDevice, ch));
}

//==============================================================================
// Audio thread

int Engine::processCallback (jack_nframes_t n, void* arg)        { return static_cast<Engine*> (arg)->process (n); }
int Engine::bufferSizeCallback (jack_nframes_t bs, void* arg)    { static_cast<Engine*> (arg)->blockSize = (int) bs; return 0; }
void Engine::portRegistrationCallback (jack_port_id_t, int, void* arg)            { static_cast<Engine*> (arg)->graphChanged = true; }
void Engine::portConnectCallback (jack_port_id_t, jack_port_id_t, int, void* arg) { static_cast<Engine*> (arg)->graphChanged = true; }

int Engine::sampleRateCallback (jack_nframes_t sr, void* arg)
{
    auto* e = static_cast<Engine*> (arg);
    if ((double) sr != e->sampleRate)
    {
        e->sampleRate = (double) sr;
        e->sampleRateChanged = true;
    }
    return 0;
}

void Engine::shutdownCallback (void* arg)
{
    auto* e = static_cast<Engine*> (arg);
    e->client = nullptr;
    juce::MessageManager::callAsync ([e] { e->sendChangeMessage(); });
}

int Engine::process (jack_nframes_t nframes) noexcept
{
    const juce::ScopedNoDenormals noDenormals;
    const int n = (int) juce::jmin<jack_nframes_t> (nframes, (jack_nframes_t) kMaxBlock);

    float* mon[2] = { (float*) jack_port_get_buffer (monitorOut[0], nframes),
                      (float*) jack_port_get_buffer (monitorOut[1], nframes) };
    juce::FloatVectorOperations::clear (mon[0], (int) nframes);
    juce::FloatVectorOperations::clear (mon[1], (int) nframes);

    // The message thread only holds this lock for a few instructions.
    bool locked = false;
    for (int i = 0; i < 4096 && ! (locked = topology.tryEnter()); ++i) {}
    if (! locked) return 0;

    for (auto& b : buses)
        if (b) b->buffer.clear (0, n);

    for (auto& sp : strips)
    {
        auto& s = *sp;
        float* L = s.buffer.getWritePointer (0);
        float* R = s.buffer.getWritePointer (1);
        juce::FloatVectorOperations::copy (L, (const float*) jack_port_get_buffer (s.in[0], nframes), n);
        juce::FloatVectorOperations::copy (R, (const float*) jack_port_get_buffer (s.in[1], nframes), n);

        const float trim = s.enabled.load (std::memory_order_relaxed) ? dbToGain (s.trimDb.load (std::memory_order_relaxed)) : 0.0f;
        rampStereo (L, R, n, s.trimCurrent, trim);

        s.fx.process (L, R, n);
        s.meter.push (L, R, n);

        for (int bi = 0; bi < kMaxBuses; ++bi)
        {
            auto* b = buses[(size_t) bi].get();
            if (b == nullptr) { s.sendCurrent[bi] = 0.0f; continue; }
            const bool silent = s.sendMute[(size_t) bi].load (std::memory_order_relaxed) || ! s.sendOn[(size_t) bi].load (std::memory_order_relaxed);
            const float target = silent ? 0.0f : dbToGain (s.sendDb[(size_t) bi].load (std::memory_order_relaxed));
            addStereo (b->buffer.getWritePointer (0), b->buffer.getWritePointer (1), L, R, n, s.sendCurrent[bi], target);
        }
    }

    for (auto& bp : buses)
    {
        if (! bp) continue;
        auto& b = *bp;
        float* L = b.buffer.getWritePointer (0);
        float* R = b.buffer.getWritePointer (1);
        b.fx.process (L, R, n);
        const float g = b.muted.load (std::memory_order_relaxed) ? 0.0f : dbToGain (b.gainDb.load (std::memory_order_relaxed));
        rampStereo (L, R, n, b.gainCurrent, g);
        b.meter.push (L, R, n);

        auto* oL = (float*) jack_port_get_buffer (b.out[0], nframes);
        auto* oR = (float*) jack_port_get_buffer (b.out[1], nframes);
        juce::FloatVectorOperations::copy (oL, L, n);
        juce::FloatVectorOperations::copy (oR, R, n);
    }

    const int mb = monitorBus.load (std::memory_order_relaxed);
    if (auto* b = getBus (mb))
    {
        float* L = monitorBuffer.getWritePointer (0);
        float* R = monitorBuffer.getWritePointer (1);
        juce::FloatVectorOperations::copy (L, b->buffer.getReadPointer (0), n);
        juce::FloatVectorOperations::copy (R, b->buffer.getReadPointer (1), n);
        const float g = monitorMuted.load (std::memory_order_relaxed) ? 0.0f : dbToGain (monitorDb.load (std::memory_order_relaxed));
        rampStereo (L, R, n, monitorCurrent, g);
        monitorMeter.push (L, R, n);
        juce::FloatVectorOperations::copy (mon[0], L, n);
        juce::FloatVectorOperations::copy (mon[1], R, n);
    }

    topology.exit();
    return 0;
}
}
