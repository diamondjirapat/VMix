#include "FxChain.h"

namespace vm
{
FxChain::FxChain()
{
    scratch.setSize (16, kMaxBlock);
    midi.ensureSize (256);
}

FxChain::~FxChain() { clear(); }

void FxChain::configureStereo (juce::AudioProcessor& p)
{
    // Ask for stereo main buses, disable any extra (side-chain / aux) buses.
    auto layout = p.getBusesLayout();
    for (int i = 0; i < layout.inputBuses.size(); ++i)
        layout.inputBuses.getReference (i) = i == 0 ? juce::AudioChannelSet::stereo() : juce::AudioChannelSet::disabled();
    for (int i = 0; i < layout.outputBuses.size(); ++i)
        layout.outputBuses.getReference (i) = i == 0 ? juce::AudioChannelSet::stereo() : juce::AudioChannelSet::disabled();

    if (! p.setBusesLayout (layout))
    {
        // Fall back to whatever the plugin offers; we will feed/collect the first two channels.
        p.enableAllBuses();
    }
}

void FxChain::prepareSlot (FxSlot& s)
{
    auto& p = *s.processor;
    p.setRateAndBufferSizeDetails (sampleRate, kMaxBlock);
    p.prepareToPlay (sampleRate, kMaxBlock);
    s.numChannels = juce::jmax (2, p.getTotalNumInputChannels(), p.getTotalNumOutputChannels());
}

void FxChain::prepare (double sr)
{
    const juce::SpinLock::ScopedLockType sl (lock);
    sampleRate = sr;
    for (auto& s : slots)
    {
        s->processor->releaseResources();
        prepareSlot (*s);
    }
}

FxSlot* FxChain::insert (std::unique_ptr<juce::AudioProcessor> proc, const juce::String& typeId,
                         const juce::PluginDescription& desc, int index)
{
    if (proc == nullptr) return nullptr;
    auto s = std::make_unique<FxSlot>();
    s->processor = std::move (proc);
    s->typeId = typeId;
    s->description = desc;
    configureStereo (*s->processor);
    prepareSlot (*s);
    auto* raw = s.get();

    const juce::SpinLock::ScopedLockType sl (lock);
    if (index < 0 || index > (int) slots.size()) slots.push_back (std::move (s));
    else slots.insert (slots.begin() + index, std::move (s));
    return raw;
}

std::unique_ptr<FxSlot> FxChain::remove (FxSlot* slot)
{
    std::unique_ptr<FxSlot> out;
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        for (auto it = slots.begin(); it != slots.end(); ++it)
            if (it->get() == slot) { out = std::move (*it); slots.erase (it); break; }
    }
    if (out) out->processor->releaseResources();
    return out;
}

void FxChain::move (FxSlot* slot, int delta)
{
    const juce::SpinLock::ScopedLockType sl (lock);
    for (int i = 0; i < (int) slots.size(); ++i)
        if (slots[(size_t) i].get() == slot)
        {
            const int j = juce::jlimit (0, (int) slots.size() - 1, i + delta);
            std::swap (slots[(size_t) i], slots[(size_t) j]);
            return;
        }
}

void FxChain::moveTo (FxSlot* slot, int index)
{
    const juce::SpinLock::ScopedLockType sl (lock);
    const int from = indexOf (slot);
    if (from < 0) return;
    index = juce::jlimit (0, (int) slots.size() - 1, index);
    // rotate rather than erase + insert: no reallocation while the audio thread waits
    if (index < from) std::rotate (slots.begin() + index, slots.begin() + from, slots.begin() + from + 1);
    else              std::rotate (slots.begin() + from, slots.begin() + from + 1, slots.begin() + index + 1);
}

int FxChain::indexOf (const FxSlot* slot) const
{
    for (int i = 0; i < (int) slots.size(); ++i)
        if (slots[(size_t) i].get() == slot) return i;
    return -1;
}

void FxChain::clear()
{
    std::vector<std::unique_ptr<FxSlot>> old;
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        old.swap (slots);
    }
    for (auto& s : old) s->processor->releaseResources();
}

void FxChain::process (float* left, float* right, int n) noexcept
{
    const juce::SpinLock::ScopedTryLockType sl (lock);
    if (! sl.isLocked()) return; // chain is being edited: pass through dry for this block

    for (auto& s : slots)
    {
        if (s->bypassed.load (std::memory_order_relaxed)) continue;
        auto& p = *s->processor;

        const juce::ScopedLock pl (p.getCallbackLock());
        if (p.isSuspended()) continue;

        midi.clear();
        if (s->numChannels <= 2)
        {
            float* chans[2] = { left, right };
            juce::AudioBuffer<float> buf (chans, 2, n);
            p.processBlock (buf, midi);
        }
        else
        {
            const int nc = juce::jmin (s->numChannels, scratch.getNumChannels());
            for (int c = 2; c < nc; ++c) scratch.clear (c, 0, n);
            scratch.copyFrom (0, 0, left, n);
            scratch.copyFrom (1, 0, right, n);
            float* chans[16];
            for (int c = 0; c < nc; ++c) chans[c] = scratch.getWritePointer (c);
            juce::AudioBuffer<float> buf (chans, nc, n);
            p.processBlock (buf, midi);
            juce::FloatVectorOperations::copy (left, scratch.getReadPointer (0), n);
            juce::FloatVectorOperations::copy (right, scratch.getReadPointer (1), n);
        }
    }
}
}
