#pragma once
#include "MixerActions.h"
#include "FxList.h"

namespace vm
{
// Repaints a component when the mouse enters or leaves it or any of its children,
// so hover highlights also clear when the mouse leaves through a child button.
struct HoverRepainter : juce::MouseListener
{
    explicit HoverRepainter (juce::Component& c) : owner (c) { owner.addMouseListener (this, true); }
    ~HoverRepainter() override { owner.removeMouseListener (this); }
    void mouseEnter (const juce::MouseEvent&) override { owner.repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { owner.repaint(); }
    juce::Component& owner;
};

// "FX" chip that opens the insert list for a channel or mix in a call-out.
class FxChip : public juce::TextButton
{
public:
    FxChip (FxChain&, std::function<double()> sampleRate, std::function<juce::String()> ownerName);
    void refresh();
    void clicked() override;
    void paintButton (juce::Graphics&, bool over, bool down) override;

private:
    FxChain& chain;
    std::function<double()> sampleRate;
    std::function<juce::String()> ownerName;
};

// Mute button + meter-fader + dB read-out. Used for every send in the grid,
// for each mix's master level and for the monitor output.
class LevelCell : public juce::Component
{
public:
    LevelCell (std::atomic<float>& db, std::atomic<bool>& mute, LevelMeter& meter,
               juce::Colour accent, std::function<float()> meterScale = {});
    void paint (juce::Graphics&) override;
    void resized() override;
    void setDescription (const juce::String& d);
    void setPlain (bool p) { plain = p; repaint(); }

protected:
    void setControlsVisible (bool);

private:
    void syncMute();
    std::atomic<float>& db;
    std::atomic<bool>& muted;
    juce::TextButton muteButton { "M" };
    MeterSlider slider;
    ValueLabel value;
    juce::Colour accent;
    bool plain = false;
    HoverRepainter hover { *this };
};

// One channel's send into one mix (a cell of the routing grid). An "x" at the
// top right (shown on hover) takes the channel out of that mix: the cell
// becomes an empty slot, and clicking the slot routes the channel back in with
// its previous level and mute.
class SendCell : public LevelCell, public juce::SettableTooltipClient
{
public:
    SendCell (Strip&, Bus&);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;
    bool isRouted() const { return strip.sendOn[(size_t) bus.slot].load(); }
    void setRouted (bool);

private:
    struct CrossButton : juce::Button
    {
        CrossButton() : juce::Button ("remove") {}
        void paintButton (juce::Graphics&, bool over, bool down) override;
    };
    struct HoverWatch : juce::MouseListener   // shows the "x" while the mouse is over the cell
    {
        explicit HoverWatch (SendCell& c) : cell (c) { cell.addMouseListener (this, true); }
        ~HoverWatch() override { cell.removeMouseListener (this); }
        void mouseEnter (const juce::MouseEvent&) override { cell.updateCross(); }
        void mouseExit (const juce::MouseEvent&) override  { cell.updateCross(); }
        SendCell& cell;
    };
    void updateCross();

    Strip& strip;
    Bus& bus;
    CrossButton cross;
    HoverWatch hoverWatch { *this };
};

// Row header: one input channel.
class ChannelHeader : public juce::Component, public juce::TooltipClient, private juce::Timer
{
public:
    ChannelHeader (MixerActions&, Strip&);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    juce::String getTooltip() override;
    void setDragging (bool d) { dragging = d; repaint(); }
    Strip& getStrip() { return strip; }

private:
    void timerCallback() override;
    void updateSubtitle();
    void showMenu();
    bool dragStarted = false, dragging = false;

    MixerActions& actions;
    Strip& strip;
    IconButton power { IconButton::Icon::Power }, menu { IconButton::Icon::Menu };
    juce::Label name, subtitle;
    juce::Slider gain;
    FxChip fx;
    Meter meter;
    HoverRepainter hover { *this };
};

// Column header: one mix.
class MixHeader : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    MixHeader (MixerActions&, Bus&);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void refresh();
    void setDragging (bool d) { dragging = d; repaint(); }
    Bus& getBus() { return bus; }

private:
    void timerCallback() override { refresh(); }
    void showMenu();
    bool dragStarted = false, dragging = false;

    MixerActions& actions;
    Bus& bus;
    juce::Label name, subtitle;
    IconButton listen { IconButton::Icon::Headphones }, menu { IconButton::Icon::Menu };
    FxChip fx;
    HoverRepainter hover { *this };
};

// Dashed "+" placeholder that sits at the end of a row or column.
class AddButton : public juce::Button
{
public:
    explicit AddButton (const juce::String& text) : juce::Button (text) {}
    void paintButton (juce::Graphics&, bool over, bool down) override;
};
}
