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
    void moveApp (int index, const juce::String& sinkNodeName);
    void refreshNow() { notify(); }

private:
    void run() override;
    void poll();

    mutable juce::CriticalSection lock;
    std::vector<App> apps;
};
}
