#pragma once
#include <juce_core/juce_core.h>
#include <functional>

namespace vm
{
// One mixer per user. A second launch hands its command line to the running
// instance over a Unix socket (e.g. "show" or "--quit") and exits.
class SingleInstance : private juce::Thread
{
public:
    SingleInstance();
    ~SingleInstance() override;

    // True if another instance is running (the message has been delivered).
    // legacy: the instance of a build from before the rename ("Virtual Mixer").
    static bool sendToRunning (const juce::String& message, bool legacy = false);
    static bool isRunning (bool legacy = false);

    // Starts listening; handler is called on the message thread.
    bool listen (std::function<void (const juce::String&)> handler);

    static juce::String socketPath (bool legacy = false);

private:
    void run() override;

    int fd = -1;
    std::function<void (const juce::String&)> onMessage;
};
}
