#pragma once
#include <juce_core/juce_core.h>

// Thin wrapper over `pactl` (works with pipewire-pulse) used to create the
// virtual devices the mixer exposes to the rest of the system.
namespace vm::pulse
{
    // A virtual output device ("sink") that applications can play into.
    // Returns the module index or -1.
    int createVirtualSink (const juce::String& nodeName, const juce::String& description);

    // A virtual input device ("source", i.e. a virtual microphone) that
    // applications such as OBS / Discord can record from.
    int createVirtualSource (const juce::String& nodeName, const juce::String& description);

    void unloadModule (int moduleIndex);

    // Unloads modules left over from a previous (crashed) run.
    void cleanupOrphans (const juce::String& nodeNamePrefix);

    void setDefaultSink (const juce::String& nodeName);
    void setDefaultSource (const juce::String& nodeName);
    // false if pactl refused, e.g. for streams flagged "don't move" (node.dont-reconnect)
    bool moveSinkInput (int sinkInputIndex, const juce::String& sinkName);

    // The sink an app should go back to when it is taken off `leaving`: the
    // default sink, or (if `leaving` is the default) the sink described as
    // `preferredDescription`, else the first other real output, skipping sinks
    // whose name starts with `ownPrefix`. "" if none.
    juce::String fallbackSink (const juce::String& leaving, const juce::String& ownPrefix,
                               const juce::String& preferredDescription = {});

    // Returns the description of the current default sink ("" if unknown).
    juce::String defaultSinkDescription();
    juce::String defaultSourceDescription();

    // Runs pactl and returns stdout ("" on failure).
    juce::String run (const juce::StringArray& args, int timeoutMs = 3000);

    // Runs any command (args[0] is the program); returns stdout, exit code in *exitCode (-1 if it didn't run).
    juce::String exec (const juce::StringArray& command, int timeoutMs = 3000, int* exitCode = nullptr);
}
