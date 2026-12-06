#pragma once
#include "Common.h"
#include <functional>

namespace vm
{
namespace theme
{
    const juce::Colour bg       { 0xff101215 };
    const juce::Colour panel    { 0xff17191d };
    const juce::Colour panel2   { 0xff1e2126 };
    const juce::Colour raised   { 0xff252930 };
    const juce::Colour line     { 0xff2a2e35 };
    const juce::Colour text     { 0xffe8eaed };
    const juce::Colour textDim  { 0xff8b919a };
    const juce::Colour textFaint{ 0xff5c626b };
    const juce::Colour accent   { 0xff4c9aff };
    const juce::Colour red      { 0xffff5a5f };
    const juce::Colour green    { 0xff3ddc84 };
    const juce::Colour amber    { 0xfff5c542 };

    juce::Font font (float size, bool bold = false);
}

//==============================================================================
class Theme : public juce::LookAndFeel_V4
{
public:
    Theme();

    void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float minPos, float maxPos,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool over, bool down) override;
    juce::Font getTextButtonFont (juce::TextButton&, int) override { return theme::font (12.0f, true); }
    juce::Font getPopupMenuFont() override { return theme::font (13.5f); }
    juce::Font getLabelFont (juce::Label& l) override { return l.getFont(); }
    void drawPopupMenuBackground (juce::Graphics&, int w, int h) override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>& area, bool isSeparator, bool isActive,
                            bool isHighlighted, bool isTicked, bool hasSubMenu, const juce::String& text,
                            const juce::String& shortcutKeyText, const juce::Drawable* icon,
                            const juce::Colour* textColour) override;
    void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int w, int h, bool vertical,
                        int thumbPos, int thumbSize, bool over, bool down) override;
    int getDefaultScrollbarWidth() override { return 8; }
    int getSliderThumbRadius (juce::Slider&) override { return 7; }
    void fillTextEditorBackground (juce::Graphics&, int w, int h, juce::TextEditor&) override;
    void drawTextEditorOutline (juce::Graphics&, int w, int h, juce::TextEditor&) override;
};

//==============================================================================
// Meter ballistics (fall-off + peak hold), shared by the meter widgets.
struct MeterBallistics
{
    float peakDb[2] { -100, -100 }, rmsDb[2] { -100, -100 }, holdDb[2] { -100, -100 };
    double holdTime[2] {};
    bool update (LevelMeter* source, float scale); // returns true if it changed
};

juce::ColourGradient meterGradient (juce::Rectangle<float> r, bool horizontal);

// Vertical stereo peak/RMS meter with peak hold.
class Meter : public juce::Component, private juce::Timer
{
public:
    Meter();
    void setSource (LevelMeter* m, std::function<float()> scale = {}) { source = m; scaleFn = std::move (scale); }
    void paint (juce::Graphics&) override;
    float getPeakHoldDb() const { return juce::jmax (bal.holdDb[0], bal.holdDb[1]); } // louder side

private:
    void timerCallback() override;
    LevelMeter* source = nullptr;
    std::function<float()> scaleFn;
    MeterBallistics bal;
};

// Single vertical gain-reduction bar (grows downward).
class GrMeter : public juce::Component, private juce::Timer
{
public:
    explicit GrMeter (std::atomic<float>& src) : source (src) { startTimerHz (30); }
    void paint (juce::Graphics&) override;
    float getShownDb() const { return shown; } // gain reduction on display (positive dB)
private:
    void timerCallback() override;
    std::atomic<float>& source;
    float shown = 0.0f;
};

//==============================================================================
// Horizontal fader whose track is a stereo level meter.
class MeterSlider : public juce::Slider, private juce::Timer
{
public:
    MeterSlider();
    void setSource (LevelMeter* m, std::function<float()> scale = {}) { source = m; scaleFn = std::move (scale); }
    void setAccent (juce::Colour c) { accent = c; repaint(); }
    void setDimmed (bool d) { if (d != dimmed) { dimmed = d; repaint(); } }
    void paint (juce::Graphics&) override;

private:
    void timerCallback() override;
    LevelMeter* source = nullptr;
    std::function<float()> scaleFn;
    MeterBallistics bal;
    juce::Colour accent { 0xff4c9aff };
    bool dimmed = false;
};

// Small rotary knob with a value read-out underneath.
class Knob : public juce::Component
{
public:
    Knob (const juce::String& label, const juce::String& suffix = {});
    void resized() override;
    juce::Slider slider;
private:
    juce::Label name;
};

// Small icon toggle (power / headphones / menu) drawn with paths.
class IconButton : public juce::Button
{
public:
    enum class Icon { Power, Headphones, Menu };
    IconButton (Icon i) : juce::Button ("icon"), icon (i) {}
    juce::Colour onColour { 0xff4c9aff };

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        paintIcon (g, getLocalBounds().toFloat(), icon, getToggleState(), over, down, onColour);
    }

    // Also used by lists that draw the same toggle without a component per row.
    static void paintIcon (juce::Graphics&, juce::Rectangle<float> area, Icon, bool on, bool over, bool down, juce::Colour onColour);

private:
    Icon icon;
};

// How level read-outs are shown: dB, or percent like PulseAudio / pavucontrol
// (cubic volume: 0 dB = 100 %, -6 dB ~ 79 %, +6 dB ~ 126 %).
namespace levelDisplay
{
    bool percent();
    void setPercent (bool);
    juce::ChangeBroadcaster& changed(); // fires when the unit changes
    float dbToPercent (float db);
    float percentToDb (float pct);
}

// Label that shows a level and can be clicked to type one (in the current unit).
// onValueTyped always receives dB.
class ValueLabel : public juce::Label, private juce::ChangeListener
{
public:
    ValueLabel();
    ~ValueLabel() override;
    void setDb (float db);
    std::function<void (float)> onValueTyped;
private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override { setDb (lastDb); }
    float lastDb = 0.0f;
};

juce::String formatDb (float db, int decimals = 1);
juce::String formatLevel (float db); // "-6.0 dB" or "79 %" depending on levelDisplay

// Menu entry for a destructive action (remove, quit): shown in red.
inline void addDangerItem (juce::PopupMenu& m, int id, const juce::String& text, bool enabled = true)
{
    m.addItem (juce::PopupMenu::Item (text).setID (id).setEnabled (enabled).setColour (theme::red));
}
}
