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
    void moveSinkInput (int sinkInputIndex, const juce::String& sinkName);

    // Returns the description of the current default sink ("" if unknown).
    juce::String defaultSinkDescription();
    juce::String defaultSourceDescription();

    // Runs pactl and returns stdout ("" on failure).
    juce::String run (const juce::StringArray& args, int timeoutMs = 3000);
}
