#pragma once
#include "Common.h"
#include "FxChain.h"
#include <jack/jack.h>
#include <array>
#include <vector>
#include <memory>

namespace vm
{
//==============================================================================
// An input channel. Either a virtual sink that programs play into, or a
// hardware/virtual capture device (microphone, line-in, ...).
struct Strip
{
    enum class Kind { Virtual, Input };

    Strip();

    int id = 0;
    Kind kind = Kind::Virtual;
    juce::String name;
    juce::String device;          // Input: JACK client name of the capture device
    juce::String sinkNodeName;    // Virtual: PipeWire node.name of our sink
    juce::String sinkDescription; // Virtual: description (= JACK client name)
    int pulseModule = -1;

    jack_port_t* in[2] { nullptr, nullptr };

    std::atomic<float> trimDb { 0.0f };
    std::atomic<bool>  enabled { true };
    std::array<std::atomic<float>, kMaxBuses> sendDb;   // per mix level
    std::array<std::atomic<bool>,  kMaxBuses> sendMute; // per mix mute
    std::array<std::atomic<bool>,  kMaxBuses> sendOn;   // per mix: routed at all (false = removed from the grid,
                                                         // silent; level and mute are kept for when it comes back)

    FxChain fx;
    LevelMeter meter;             // post-FX, pre-send

    // audio-thread state
    juce::AudioBuffer<float> buffer;
    float trimCurrent = 1.0f;
    float sendCurrent[kMaxBuses] {};
};

//==============================================================================
// A mix ("bus"). Every strip has an individual send level into every mix.
// A mix can feed a hardware output and/or be published as a virtual mic.
struct Bus
{
    Bus();

    int slot = 0;
    juce::String name;
    juce::Colour colour;
    bool virtualMic = false;
    juce::String micNodeName, micDescription;
    int pulseModule = -1;
    juce::String outputDevice;    // JACK client name of a playback device ("" = none)

    jack_port_t* out[2] { nullptr, nullptr };

    std::atomic<float> gainDb { 0.0f };
    std::atomic<bool>  muted { false };

    FxChain fx;
    LevelMeter meter;

    juce::AudioBuffer<float> buffer;
    float gainCurrent = 1.0f;
};

//==============================================================================
class Engine : public juce::ChangeBroadcaster
{
public:
    Engine();
    ~Engine() override;

    bool start (juce::String& error);
    void stop();
    bool isRunning() const { return client != nullptr; }

    double getSampleRate() const { return sampleRate; }
    int getBlockSize() const { return blockSize.load(); }
    float getDspLoad() const { return client ? jack_cpu_load (client) : 0.0f; }

    // --- strips -------------------------------------------------------------
    Strip* addStrip (Strip::Kind kind, const juce::String& name, const juce::String& device = {}, int forcedId = -1);
    void removeStrip (Strip* s);
    void renameStrip (Strip* s, const juce::String& newName);
    void setStripDevice (Strip* s, const juce::String& device);
    void moveStrip (Strip* s, int newIndex);  // position in getStrips() (= display order)
    const std::vector<std::unique_ptr<Strip>>& getStrips() const { return strips; }
    Strip* findStrip (int id) const;

    // --- mixes --------------------------------------------------------------
    Bus* addBus (const juce::String& name, bool virtualMic, int forcedSlot = -1);
    void removeBus (Bus* b);
    void renameBus (Bus* b, const juce::String& newName);
    void setBusVirtualMic (Bus* b, bool enabled);
    void setBusOutputDevice (Bus* b, const juce::String& device);
    Bus* getBus (int slot) const { return juce::isPositiveAndBelow (slot, kMaxBuses) ? buses[(size_t) slot].get() : nullptr; }
    int getNumBuses() const;
    // Display order of the mixes (slots). Purely cosmetic: slots never change,
    // so ports, virtual devices and send levels are unaffected by reordering.
    const std::vector<int>& getMixOrder() const { return mixOrder; }
    void moveMix (int slot, int newIndex);

    // --- monitoring ---------------------------------------------------------
    std::atomic<int>   monitorBus { 0 };   // which mix is sent to the monitor output
    std::atomic<float> monitorDb { 0.0f };
    std::atomic<bool>  monitorMuted { false };
    LevelMeter monitorMeter;
    void setMonitorDevice (const juce::String& device);
    juce::String getMonitorDevice() const { return monitorDevice; }

    // --- devices ------------------------------------------------------------
    juce::StringArray getCaptureDevices() const;
    juce::StringArray getPlaybackDevices() const;

    // Makes the actual JACK/PipeWire links match the desired routing.
    // Call periodically from the message thread.
    void reconcileConnections();
    bool consumeGraphChanged() { return graphChanged.exchange (false); }

    // Re-prepares every effect chain (after a sample-rate change).
    void prepareAllChains();
    bool consumeSampleRateChanged() { return sampleRateChanged.exchange (false); }

    static juce::String nodePrefix() { return "vmix_"; }

private:
    static int processCallback (jack_nframes_t n, void* arg);
    static int sampleRateCallback (jack_nframes_t sr, void* arg);
    static int bufferSizeCallback (jack_nframes_t bs, void* arg);
    static void portRegistrationCallback (jack_port_id_t, int, void* arg);
    static void portConnectCallback (jack_port_id_t, jack_port_id_t, int, void* arg);
    static void shutdownCallback (void* arg);
    int process (jack_nframes_t n) noexcept;

    jack_port_t* registerPort (const juce::String& name, bool isInput);
    void unregisterPort (jack_port_t*& p);
    void createSink (Strip& s);
    void destroySink (Strip& s);
    void createMic (Bus& b);
    void destroyMic (Bus& b);
    juce::String uniqueDescription (const juce::String& base) const;

    juce::StringArray portsOfClient (const juce::String& clientName, unsigned long flags, const juce::String& contains) const;
    void syncInput (jack_port_t* port, const juce::StringArray& wanted);
    void syncOutput (jack_port_t* port, const juce::StringArray& wanted);
    static juce::StringArray pickStereo (const juce::StringArray& ports, int channel);
    juce::StringArray playbackPortsFor (const juce::String& device, int channel) const;

    jack_client_t* client = nullptr;
    juce::String clientName;
    double sampleRate = 48000.0;
    std::atomic<int> blockSize { 1024 };
    std::atomic<bool> graphChanged { true }, sampleRateChanged { false };

    std::vector<std::unique_ptr<Strip>> strips;
    std::array<std::unique_ptr<Bus>, kMaxBuses> buses;
    std::vector<int> mixOrder;
    jack_port_t* monitorOut[2] { nullptr, nullptr };
    juce::String monitorDevice;
    float monitorCurrent = 1.0f;
    juce::AudioBuffer<float> monitorBuffer;

    juce::SpinLock topology;   // guards strips / buses vectors (audio thread try-locks)
    int nextStripId = 1;
};
}
