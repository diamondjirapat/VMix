#pragma once
#include "Common.h"
#include <vector>
#include <memory>

namespace vm
{
// One insert in a channel's effect chain: either a built-in processor
// (EQ / compressor / limiter / expander / gate / noise suppression) or a hosted VST3 plugin instance.
struct FxSlot
{
    std::unique_ptr<juce::AudioProcessor> processor;
    juce::String typeId;                    // "builtin:<eq|comp|limiter|expander|gate|rnnoise>" | "vst3"
    juce::PluginDescription description;    // valid for vst3
    std::atomic<bool> bypassed { false };
    int numChannels = 2;                    // channels the plugin's buffer needs

    juce::String getName() const { return processor != nullptr ? processor->getName() : juce::String(); }
};

// An ordered chain of inserts processed in place on a stereo buffer.
// Mutations happen on the message thread; processing on the audio thread.
class FxChain
{
public:
    FxChain();
    ~FxChain();

    void prepare (double sampleRate);                  // message thread
    void process (float* left, float* right, int numSamples) noexcept; // audio thread

    // Takes ownership. The processor is prepared before it is inserted.
    FxSlot* insert (std::unique_ptr<juce::AudioProcessor> proc, const juce::String& typeId,
                    const juce::PluginDescription& desc = {}, int index = -1);
    std::unique_ptr<FxSlot> remove (FxSlot* slot);
    void move (FxSlot* slot, int delta);
    void moveTo (FxSlot* slot, int index);             // index in the new order, clamped
    int indexOf (const FxSlot* slot) const;            // -1 if it is not in this chain
    void clear();

    int size() const { return (int) slots.size(); }
    FxSlot* get (int i) const { return juce::isPositiveAndBelow (i, slots.size()) ? slots[(size_t) i].get() : nullptr; }
    const std::vector<std::unique_ptr<FxSlot>>& getSlots() const { return slots; }

    static void configureStereo (juce::AudioProcessor& p);

private:
    void prepareSlot (FxSlot& s);

    std::vector<std::unique_ptr<FxSlot>> slots;
    juce::SpinLock lock;
    juce::AudioBuffer<float> scratch;
    juce::MidiBuffer midi;
    double sampleRate = 48000.0;
};
}
