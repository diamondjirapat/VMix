#pragma once
#include "Theme.h"
#include "engine/FxChain.h"

namespace vm
{
// Compact list of the inserts on a channel, plus an "add effect" row.
// Each row: drag grip, power (on / bypass) button, name. Drag a row to change
// the processing order (top to bottom); click its name to open the editor.
class FxList : public juce::Component
{
public:
    FxList (FxChain& chain, std::function<double()> sampleRate, std::function<juce::String()> ownerName);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

    int getIdealHeight() const { return (chain.size() + 1) * rowH + 4; }
    std::function<void()> onChanged;

    static constexpr int rowH = 26;

private:
    enum class Part { none, grip, power, name, add };
    struct Hit { int row = -1; Part part = Part::none; };

    Hit find (juce::Point<int>) const;
    juce::Rectangle<int> rowBounds (int row) const { return { 0, 2 + row * rowH, getWidth(), rowH }; }
    static juce::Rectangle<int> powerArea (juce::Rectangle<int> row) { return { row.getX() + 18, row.getY() + 2, 24, rowH - 4 }; }
    void paintRow (juce::Graphics&, const FxSlot&, juce::Rectangle<int>, Part hoverPart, bool lifted) const;
    void updateHover (juce::Point<int>);

    void showAddMenu();
    void showSlotMenu (FxSlot*);
    void addEffect (const juce::String& typeId, const juce::PluginDescription& desc);
    void openEditor (FxSlot*);
    void toggle (FxSlot*);
    void removeSlot (FxSlot*);
    void changed();

    FxChain& chain;
    std::function<double()> sampleRate;
    std::function<juce::String()> ownerName;
    Hit hover;

    // press / drag state
    FxSlot* pressed = nullptr;
    Part pressedPart = Part::none;
    bool dragging = false;
    int dragFrom = -1, dragTo = -1, dragY = 0, grabOffset = 0;
};
}
