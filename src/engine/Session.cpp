#include "Session.h"
#include "Pulse.h"
#include "PluginHost.h"
#include "fx/BuiltinProcessors.h"

namespace vm::session
{
juce::File defaultFile() { return configDir().getChildFile ("session.xml"); }

static void saveChain (FxChain& chain, juce::XmlElement& parent)
{
    for (auto& s : chain.getSlots())
    {
        auto* x = parent.createNewChildElement ("Fx");
        x->setAttribute ("type", s->typeId);
        x->setAttribute ("bypassed", s->bypassed.load());
        juce::MemoryBlock mb;
        s->processor->getStateInformation (mb);
        x->setAttribute ("state", mb.toBase64Encoding());
        if (s->typeId == "vst3")
            x->addChildElement (s->description.createXml().release());
    }
}

static void loadChain (FxChain& chain, const juce::XmlElement& parent, double sr)
{
    for (auto* x : parent.getChildWithTagNameIterator ("Fx"))
    {
        const auto type = x->getStringAttribute ("type");
        juce::PluginDescription desc;
        if (auto* d = x->getChildByName ("PLUGIN")) desc.loadFromXml (*d);
        juce::String err;
        auto p = PluginHost::get().create (type, desc, sr, err);
        if (p == nullptr) { DBG ("Could not restore effect: " << err); continue; }
        juce::MemoryBlock mb;
        if (mb.fromBase64Encoding (x->getStringAttribute ("state")) && mb.getSize() > 0)
            p->setStateInformation (mb.getData(), (int) mb.getSize());
        if (auto* slot = chain.insert (std::move (p), type, desc))
            slot->bypassed = x->getBoolAttribute ("bypassed");
    }
}

void save (Engine& e, const juce::File& f)
{
    juce::XmlElement root ("VMixSession");
    root.setAttribute ("version", 1);
    root.setAttribute ("monitorBus", e.monitorBus.load());
    root.setAttribute ("monitorDb", (double) e.monitorDb.load());
    root.setAttribute ("monitorMuted", e.monitorMuted.load());
    root.setAttribute ("monitorDevice", e.getMonitorDevice());

    for (int slot : e.getMixOrder())   // saved in display order; loading restores it
        if (auto* b = e.getBus (slot))
        {
            auto* x = root.createNewChildElement ("Mix");
            x->setAttribute ("slot", b->slot);
            x->setAttribute ("name", b->name);
            x->setAttribute ("gainDb", (double) b->gainDb.load());
            x->setAttribute ("muted", b->muted.load());
            x->setAttribute ("virtualMic", b->virtualMic);
            x->setAttribute ("outputDevice", b->outputDevice);
            saveChain (b->fx, *x);
        }

    for (auto& s : e.getStrips())
    {
        auto* x = root.createNewChildElement ("Channel");
        x->setAttribute ("id", s->id);
        x->setAttribute ("name", s->name);
        x->setAttribute ("kind", s->kind == Strip::Kind::Virtual ? "virtual" : "input");
        x->setAttribute ("device", s->device);
        x->setAttribute ("trimDb", (double) s->trimDb.load());
        x->setAttribute ("enabled", s->enabled.load());
        for (int i = 0; i < kMaxBuses; ++i)
            if (e.getBus (i) != nullptr)
            {
                auto* sx = x->createNewChildElement ("Send");
                sx->setAttribute ("mix", i);
                sx->setAttribute ("db", (double) s->sendDb[(size_t) i].load());
                sx->setAttribute ("muted", s->sendMute[(size_t) i].load());
                sx->setAttribute ("routed", s->sendOn[(size_t) i].load());
            }
        saveChain (s->fx, *x);
    }

    root.writeTo (f);
}

bool load (Engine& e, const juce::File& f)
{
    auto root = juce::XmlDocument::parse (f);
    if (root == nullptr || ! (root->hasTagName ("VMixSession") || root->hasTagName ("VirtualMixerSession"))) return false; // or saved before the rename
    const double sr = e.getSampleRate();

    for (auto* x : root->getChildWithTagNameIterator ("Mix"))
        if (auto* b = e.addBus (x->getStringAttribute ("name", "Mix"), x->getBoolAttribute ("virtualMic"), x->getIntAttribute ("slot", -1)))
        {
            b->gainDb = (float) x->getDoubleAttribute ("gainDb");
            b->muted = x->getBoolAttribute ("muted");
            b->outputDevice = x->getStringAttribute ("outputDevice");
            loadChain (b->fx, *x, sr);
        }
    if (e.getNumBuses() == 0) e.addBus ("Monitor", false);

    for (auto* x : root->getChildWithTagNameIterator ("Channel"))
    {
        const auto kind = x->getStringAttribute ("kind") == "input" ? Strip::Kind::Input : Strip::Kind::Virtual;
        auto* s = e.addStrip (kind, x->getStringAttribute ("name", "Channel"), x->getStringAttribute ("device"), x->getIntAttribute ("id", -1));
        s->trimDb = (float) x->getDoubleAttribute ("trimDb");
        s->enabled = x->getBoolAttribute ("enabled", true);
        for (auto* sx : x->getChildWithTagNameIterator ("Send"))
        {
            const int m = sx->getIntAttribute ("mix", -1);
            if (! juce::isPositiveAndBelow (m, kMaxBuses)) continue;
            s->sendDb[(size_t) m] = (float) sx->getDoubleAttribute ("db");
            s->sendMute[(size_t) m] = sx->getBoolAttribute ("muted");
            s->sendOn[(size_t) m] = sx->getBoolAttribute ("routed", true);
        }
        loadChain (s->fx, *x, sr);
    }

    e.monitorBus = root->getIntAttribute ("monitorBus", 0);
    if (e.getBus (e.monitorBus.load()) == nullptr && ! e.getMixOrder().empty())
        e.monitorBus = e.getMixOrder().front();
    e.monitorDb = (float) root->getDoubleAttribute ("monitorDb");
    e.monitorMuted = root->getBoolAttribute ("monitorMuted");
    e.setMonitorDevice (root->getStringAttribute ("monitorDevice"));
    return true;
}

void createDefaults (Engine& e)
{
    e.addBus ("Monitor", false);
    e.addBus ("Stream", true);
    e.monitorBus = 0;

    auto sink = pulse::defaultSinkDescription();
    if (sink.startsWith ("VMix ")) sink.clear();
    if (sink.isEmpty())
        if (auto devs = e.getPlaybackDevices(); ! devs.isEmpty()) sink = devs[0];
    e.setMonitorDevice (sink);

    for (auto* n : { "System", "Music", "Game", "Chat" })
        e.addStrip (Strip::Kind::Virtual, n);

    auto mic = pulse::defaultSourceDescription();
    if (mic.isEmpty() || mic.startsWith ("VMix "))
        if (auto devs = e.getCaptureDevices(); ! devs.isEmpty()) mic = devs[0];
    if (auto* s = e.addStrip (Strip::Kind::Input, "Mic", mic))
        s->sendDb[0] = -100.0f; // don't hear yourself in the monitor mix by default
}
}
