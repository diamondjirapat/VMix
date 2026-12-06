#pragma once
#include <juce_core/juce_core.h>
#include <vector>

namespace vm
{
// Polls PipeWire (through pactl) for applications that are playing audio,
// so they can be shown on, and moved to, a virtual channel.
class AppRouter : private juce::Thread
{
public:
    struct App { int index; juce::String name; juce::String sinkName; };

    AppRouter();
    ~AppRouter() override;

    std::vector<App> getApps() const;
    juce::StringArray appsOnSink (const juce::String& sinkNodeName) const;
    // Both are queued and done on the router thread (they run pactl / PipeWire tools).
    void moveApp (int index, const juce::String& sinkNodeName);
    // Takes an app off `sinkNodeName` and back to the system output.
    // `preferredOutput`: device description to use if the default is that sink.
    void unrouteApp (int index, const juce::String& sinkNodeName, const juce::String& preferredOutput = {});
    void refreshNow() { notify(); }

private:
    struct Move { int index; juce::String sink; bool unroute; juce::String preferred; };

    void run() override;
    void poll();
    void doMove (int index, const juce::String& sink);
    // For streams pipewire-pulse won't move (node.dont-reconnect, e.g. OpenAL Soft games):
    // retarget them through WirePlumber metadata, then drop their links to the old output.
    bool moveNative (int index, const juce::String& sink);

    mutable juce::CriticalSection lock;
    std::vector<App> apps;
    std::vector<Move> pending;
};
}
