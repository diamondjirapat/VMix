#include "Theme.h"

namespace vm
{
juce::Font theme::font (float size, bool bold)
{
    return juce::Font (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain));
}

juce::String formatDb (float db, int decimals)
{
    if (db <= -99.0f) return juce::String (juce::CharPointer_UTF8 ("-\xe2\x88\x9e"));
    return (db > 0.05f ? "+" : "") + juce::String (db, decimals);
}

namespace levelDisplay
{
    static bool usePercent = false;
    bool percent() { return usePercent; }
    void setPercent (bool p)
    {
        if (p == usePercent) return;
        usePercent = p;
        changed().sendChangeMessage();
    }
    juce::ChangeBroadcaster& changed()
    {
        static juce::ChangeBroadcaster b;
        return b;
    }
    float dbToPercent (float db) { return std::cbrt (dbToGain (db)) * 100.0f; }
    float percentToDb (float pct)
    {
        const float v = juce::jmax (0.0f, pct) / 100.0f;
        return gainToDb (v * v * v);
    }
}

juce::String formatLevel (float db)
{
    if (levelDisplay::percent())
        return juce::String (juce::roundToInt (levelDisplay::dbToPercent (db))) + " %";
    return formatDb (db) + " dB";
}

//==============================================================================
Theme::Theme()
{
    using namespace theme;
    setColour (juce::ResizableWindow::backgroundColourId, bg);
    setColour (juce::DocumentWindow::textColourId, text);
    setColour (juce::Label::textColourId, text);
    setColour (juce::TextButton::buttonColourId, raised);
    setColour (juce::TextButton::buttonOnColourId, accent);
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    setColour (juce::ToggleButton::textColourId, text);
    setColour (juce::ToggleButton::tickColourId, accent);
    setColour (juce::PopupMenu::backgroundColourId, panel2);
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::headerTextColourId, textDim);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, raised.brighter (0.15f));
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
    setColour (juce::TextEditor::backgroundColourId, panel2);
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::highlightColourId, accent.withAlpha (0.35f));
    setColour (juce::TextEditor::outlineColourId, line);
    setColour (juce::TextEditor::focusedOutlineColourId, accent);
    setColour (juce::CaretComponent::caretColourId, accent);
    setColour (juce::ComboBox::backgroundColourId, panel2);
    setColour (juce::ComboBox::outlineColourId, line);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::ComboBox::arrowColourId, textDim);
    setColour (juce::ListBox::backgroundColourId, panel);
    setColour (juce::ListBox::textColourId, text);
    setColour (juce::ScrollBar::thumbColourId, raised);
    setColour (juce::Slider::thumbColourId, accent);
    setColour (juce::Slider::trackColourId, line);
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::AlertWindow::backgroundColourId, panel);
    setColour (juce::AlertWindow::textColourId, text);
    setColour (juce::AlertWindow::outlineColourId, line);
    setColour (juce::TableHeaderComponent::backgroundColourId, panel2);
    setColour (juce::TableHeaderComponent::textColourId, textDim);
    setColour (juce::TableHeaderComponent::outlineColourId, line);
    setColour (juce::TableListBox::backgroundColourId, panel);
    setColour (juce::ProgressBar::foregroundColourId, accent);
    setColour (juce::ProgressBar::backgroundColourId, panel2);
    setColour (juce::HyperlinkButton::textColourId, accent);

    getCurrentColourScheme().setUIColour (ColourScheme::widgetBackground, panel2);
    getCurrentColourScheme().setUIColour (ColourScheme::windowBackground, bg);
    getCurrentColourScheme().setUIColour (ColourScheme::outline, line);
    getCurrentColourScheme().setUIColour (ColourScheme::defaultText, text);
    getCurrentColourScheme().setUIColour (ColourScheme::highlightedFill, accent);
    getCurrentColourScheme().setUIColour (ColourScheme::menuBackground, panel2);
    getCurrentColourScheme().setUIColour (ColourScheme::menuText, text);

    setDefaultSansSerifTypefaceName ("Noto Sans");
}

void Theme::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float,
                              juce::Slider::SliderStyle style, juce::Slider& s)
{
    const auto accent = s.findColour (juce::Slider::thumbColourId);
    const bool enabled = s.isEnabled();

    if (style == juce::Slider::LinearVertical)
    {
        const float cx = (float) x + (float) w * 0.5f;
        const float top = (float) y + 7.0f, bottom = (float) (y + h) - 7.0f;
        g.setColour (theme::line);
        g.fillRoundedRectangle (cx - 2.0f, top, 4.0f, bottom - top, 2.0f);
        g.setColour (accent.withAlpha (enabled ? 0.85f : 0.3f));
        g.fillRoundedRectangle (cx - 2.0f, pos, 4.0f, juce::jmax (0.0f, bottom - pos), 2.0f);

        // fader cap
        juce::Rectangle<float> cap (cx - 13.0f, pos - 7.0f, 26.0f, 14.0f);
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillRoundedRectangle (cap.translated (0, 1.5f), 4.0f);
        g.setColour (s.isMouseOverOrDragging() ? juce::Colour (0xfff4f5f7) : juce::Colour (0xffd9dce1));
        g.fillRoundedRectangle (cap, 4.0f);
        g.setColour (juce::Colour (0xff6b717a));
        g.fillRect (cap.getCentreX() - 7.0f, cap.getCentreY() - 0.5f, 14.0f, 1.0f);
    }
    else
    {
        const float cy = (float) y + (float) h * 0.5f;
        g.setColour (theme::line);
        g.fillRoundedRectangle ((float) x, cy - 1.5f, (float) w, 3.0f, 1.5f);
        g.setColour (accent);
        g.fillRoundedRectangle ((float) x, cy - 1.5f, pos - (float) x, 3.0f, 1.5f);
        g.setColour (theme::text);
        g.fillEllipse (pos - 5.0f, cy - 5.0f, 10.0f, 10.0f);
    }
}

void Theme::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider& s)
{
    const auto accent = s.findColour (juce::Slider::thumbColourId);
    auto b = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (3.0f);
    const float r = juce::jmin (b.getWidth(), b.getHeight()) * 0.5f;
    const auto c = b.getCentre();
    const float angle = start + pos * (end - start);
    const float thick = juce::jmax (2.5f, r * 0.14f);

    juce::Path bgArc;
    bgArc.addCentredArc (c.x, c.y, r - thick, r - thick, 0.0f, start, end, true);
    g.setColour (theme::line);
    g.strokePath (bgArc, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // bipolar ranges draw from the centre
    const bool bipolar = s.getMinimum() < 0.0 && s.getMaximum() > 0.0;
    const float from = bipolar ? start + (float) s.valueToProportionOfLength (0.0) * (end - start) : start;
    juce::Path valArc;
    valArc.addCentredArc (c.x, c.y, r - thick, r - thick, 0.0f, juce::jmin (from, angle), juce::jmax (from, angle), true);
    g.setColour (accent);
    g.strokePath (valArc, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    g.setColour (theme::panel2);
    g.fillEllipse (juce::Rectangle<float> (r * 1.2f, r * 1.2f).withCentre (c));
    const auto tip = c.getPointOnCircumference (r * 0.45f, angle);
    g.setColour (theme::text);
    g.drawLine ({ c.getPointOnCircumference (r * 0.12f, angle), tip }, 2.0f);
}

void Theme::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& base, bool over, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    auto c = b.getToggleState() ? b.findColour (juce::TextButton::buttonOnColourId) : base;
    if (! b.isEnabled()) c = c.withMultipliedAlpha (0.4f);
    if (down) c = c.brighter (0.15f); else if (over) c = c.brighter (0.08f);
    g.setColour (c);
    g.fillRoundedRectangle (r, 6.0f);
}

void Theme::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.setColour (b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId)
                  .withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.5f));
    g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (4, 0), juce::Justification::centred, 1);
}

void Theme::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool)
{
    // minimal switch
    auto r = b.getLocalBounds().toFloat();
    auto sw = r.removeFromLeft (30.0f).withSizeKeepingCentre (26.0f, 14.0f);
    const bool on = b.getToggleState();
    g.setColour (on ? b.findColour (juce::ToggleButton::tickColourId) : theme::line.brighter (over ? 0.15f : 0.0f));
    g.fillRoundedRectangle (sw, 7.0f);
    g.setColour (theme::text);
    g.fillEllipse (on ? sw.getRight() - 12.0f : sw.getX() + 2.0f, sw.getY() + 2.0f, 10.0f, 10.0f);
    g.setColour (b.findColour (juce::ToggleButton::textColourId));
    g.setFont (theme::font (12.5f));
    g.drawFittedText (b.getButtonText(), r.toNearestInt().withTrimmedLeft (4), juce::Justification::centredLeft, 1);
}

void Theme::drawPopupMenuBackground (juce::Graphics& g, int w, int h)
{
    g.fillAll (theme::panel2);
    g.setColour (theme::line);
    g.drawRect (0, 0, w, h);
}

void Theme::drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool isSeparator, bool isActive,
                               bool isHighlighted, bool isTicked, bool hasSubMenu, const juce::String& text,
                               const juce::String& shortcutKeyText, const juce::Drawable* icon, const juce::Colour* textColour)
{
    // Destructive items (red text) keep their colour when hovered, on a red-tinted highlight.
    if (textColour != nullptr && *textColour == theme::red && isHighlighted && isActive && ! isSeparator)
    {
        g.setColour (theme::red.withAlpha (0.16f));
        g.fillRect (area.reduced (2, 0));
        const auto brighter = theme::red.brighter (0.25f);
        juce::LookAndFeel_V4::drawPopupMenuItem (g, area, false, true, false, isTicked, hasSubMenu, text,
                                                 shortcutKeyText, icon, &brighter);
        return;
    }
    juce::LookAndFeel_V4::drawPopupMenuItem (g, area, isSeparator, isActive, isHighlighted, isTicked, hasSubMenu, text,
                                             shortcutKeyText, icon, textColour);
}

void Theme::drawScrollbar (juce::Graphics& g, juce::ScrollBar&, int x, int y, int w, int h, bool vertical,
                           int thumbPos, int thumbSize, bool over, bool down)
{
    juce::Rectangle<int> t = vertical ? juce::Rectangle<int> (x + 1, thumbPos, w - 2, thumbSize)
                                      : juce::Rectangle<int> (thumbPos, y + 1, thumbSize, h - 2);
    g.setColour (theme::raised.brighter (down ? 0.3f : over ? 0.15f : 0.0f));
    g.fillRoundedRectangle (t.toFloat(), 3.0f);
}

void Theme::fillTextEditorBackground (juce::Graphics& g, int w, int h, juce::TextEditor& e)
{
    g.setColour (e.findColour (juce::TextEditor::backgroundColourId));
    g.fillRoundedRectangle (0, 0, (float) w, (float) h, 4.0f);
}

void Theme::drawTextEditorOutline (juce::Graphics& g, int w, int h, juce::TextEditor& e)
{
    g.setColour (e.hasKeyboardFocus (true) ? e.findColour (juce::TextEditor::focusedOutlineColourId)
                                           : e.findColour (juce::TextEditor::outlineColourId));
    g.drawRoundedRectangle (0.5f, 0.5f, (float) w - 1.0f, (float) h - 1.0f, 4.0f, 1.0f);
}

//==============================================================================
bool MeterBallistics::update (LevelMeter* source, float scale)
{
    if (source == nullptr) return false;
    const auto rd = source->readShared();
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    bool changed = false;
    for (int c = 0; c < 2; ++c)
    {
        const float p = gainToDb (rd.peak[c] * scale), r = gainToDb (rd.rms[c] * scale);
        const float fall = 0.9f; // dB per frame (~27 dB/s)
        const float np = juce::jmax (p, peakDb[c] - fall), nr = juce::jmax (r, rmsDb[c] - fall);
        if (np >= holdDb[c] || now - holdTime[c] > 1.5) { holdDb[c] = np; holdTime[c] = now; }
        if (std::abs (np - peakDb[c]) > 0.05f || std::abs (nr - rmsDb[c]) > 0.05f) changed = true;
        peakDb[c] = np; rmsDb[c] = nr;
    }
    return changed;
}

juce::ColourGradient meterGradient (juce::Rectangle<float> r, bool horizontal)
{
    juce::ColourGradient grad = horizontal
        ? juce::ColourGradient (theme::green, r.getX(), 0, theme::red, r.getRight(), 0, false)
        : juce::ColourGradient (theme::green, 0, r.getBottom(), theme::red, 0, r.getY(), false);
    grad.addColour (law::dbToPos (-18.0f), theme::green);
    grad.addColour (law::dbToPos (-6.0f), theme::amber);
    grad.addColour (law::dbToPos (0.0f), theme::red.withMultipliedSaturation (0.9f));
    return grad;
}

Meter::Meter() { startTimerHz (30); setInterceptsMouseClicks (false, false); }

void Meter::timerCallback()
{
    if (bal.update (source, scaleFn ? scaleFn() : 1.0f)) repaint();
}

void Meter::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat();
    const float gap = 2.0f;
    const float bw = (area.getWidth() - gap) * 0.5f;
    for (int c = 0; c < 2; ++c)
    {
        auto bar = juce::Rectangle<float> (area.getX() + (float) c * (bw + gap), area.getY(), bw, area.getHeight());
        g.setColour (theme::panel2.brighter (0.03f));
        g.fillRoundedRectangle (bar, 2.0f);

        const auto heightFor = [&] (float db) { return bar.getHeight() * law::dbToPos (db); };
        g.setGradientFill (meterGradient (bar, false));
        g.setOpacity (0.35f);
        g.fillRoundedRectangle (bar.withTop (bar.getBottom() - heightFor (bal.peakDb[c])), 2.0f);
        g.setOpacity (1.0f);
        g.fillRoundedRectangle (bar.withTop (bar.getBottom() - heightFor (bal.rmsDb[c])), 2.0f);

        if (bal.holdDb[c] > -60.0f)
        {
            const float hy = bar.getBottom() - heightFor (bal.holdDb[c]);
            g.setColour (bal.holdDb[c] > -0.1f ? theme::red : theme::text.withAlpha (0.8f));
            g.fillRect (bar.getX(), hy, bar.getWidth(), 1.5f);
        }
    }
}

//==============================================================================
MeterSlider::MeterSlider()
{
    setSliderStyle (juce::Slider::LinearHorizontal);
    setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    setNormalisableRange (law::faderRange());
    setDoubleClickReturnValue (true, 0.0);
    setValue (0.0, juce::dontSendNotification);
    setScrollWheelEnabled (false); // never change a level by accident while scrolling the grid
    setVelocityModeParameters (0.6, 1, 0.0, true, juce::ModifierKeys::shiftModifier);
    startTimerHz (30);
}

void MeterSlider::timerCallback()
{
    if (bal.update (source, scaleFn ? scaleFn() : 1.0f)) repaint();
}

void MeterSlider::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    const float x0 = r.getX() + 7.0f, x1 = r.getRight() - 7.0f, w = x1 - x0;
    const float cy = r.getCentreY() - 2.0f;
    auto track = juce::Rectangle<float> (x0, cy - 6.0f, w, 12.0f);

    g.setColour (theme::bg.brighter (0.06f));
    g.fillRoundedRectangle (track.expanded (1.0f), 4.0f);

    // stereo meter inside the track (L top, R bottom)
    {
        juce::Graphics::ScopedSaveState ss (g);
        if (dimmed) g.setOpacity (0.35f);
        auto grad = meterGradient (track, true);
        for (int c = 0; c < 2; ++c)
        {
            auto lane = juce::Rectangle<float> (x0, cy - 5.0f + (float) c * 5.5f, w, 4.5f);
            g.setGradientFill (grad);
            g.setOpacity (dimmed ? 0.12f : 0.35f);
            g.fillRoundedRectangle (lane.withWidth (w * law::dbToPos (bal.peakDb[c])), 1.5f);
            g.setOpacity (dimmed ? 0.35f : 1.0f);
            g.fillRoundedRectangle (lane.withWidth (w * law::dbToPos (bal.rmsDb[c])), 1.5f);
            if (bal.holdDb[c] > -60.0f)
            {
                g.setColour (bal.holdDb[c] > -0.1f ? theme::red : theme::text.withAlpha (dimmed ? 0.3f : 0.75f));
                g.fillRect (x0 + w * law::dbToPos (bal.holdDb[c]) - 0.75f, lane.getY(), 1.5f, lane.getHeight());
            }
        }
    }

    // scale ticks under the track
    for (float db : { -40.0f, -20.0f, -10.0f, 0.0f })
    {
        const float x = x0 + w * law::dbToPos (db);
        g.setColour (db == 0.0f ? theme::textDim : theme::textFaint.withAlpha (0.6f));
        g.fillRect (x - 0.5f, cy + 9.0f, 1.0f, db == 0.0f ? 4.0f : 3.0f);
    }

    // fader set-point: accent underline + cap
    const float pos = (float) getPositionOfValue (getValue());
    g.setColour (accent.withAlpha (isEnabled() ? 0.9f : 0.3f));
    g.fillRoundedRectangle (x0, cy + 9.0f, juce::jmax (0.0f, pos - x0), 2.0f, 1.0f);

    auto cap = juce::Rectangle<float> (pos - 4.5f, cy - 10.0f, 9.0f, 20.0f);
    g.setColour (juce::Colours::black.withAlpha (0.4f));
    g.fillRoundedRectangle (cap.translated (0.0f, 1.0f), 3.0f);
    g.setColour (isMouseOverOrDragging() ? juce::Colour (0xfff4f5f7) : juce::Colour (0xffd2d6dc));
    g.fillRoundedRectangle (cap, 3.0f);
    g.setColour (accent);
    g.fillRect (cap.getCentreX() - 0.75f, cap.getY() + 5.0f, 1.5f, cap.getHeight() - 10.0f);
}

void GrMeter::timerCallback()
{
    const float v = juce::jmin (source.load(), 24.0f); // full scale: a muted gate must not take seconds to fall back
    const float nv = juce::jmax (v, shown - 0.6f);
    if (std::abs (nv - shown) > 0.02f) { shown = nv; repaint(); }
}

void GrMeter::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    auto bar = r.removeFromTop (r.getHeight() - 16.0f);
    g.setColour (theme::panel2.brighter (0.03f));
    g.fillRoundedRectangle (bar, 2.0f);
    const float frac = juce::jlimit (0.0f, 1.0f, shown / 24.0f);
    g.setColour (theme::amber);
    g.fillRoundedRectangle (bar.withHeight (bar.getHeight() * frac), 2.0f);
    g.setColour (theme::textDim);
    g.setFont (theme::font (10.5f));
    g.drawText ("GR", r, juce::Justification::centred);
}

//==============================================================================
Knob::Knob (const juce::String& label, const juce::String& suffix)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, 16);
    slider.setTextValueSuffix (suffix);
    slider.setColour (juce::Slider::textBoxTextColourId, theme::textDim);
    addAndMakeVisible (slider);
    name.setText (label, juce::dontSendNotification);
    name.setJustificationType (juce::Justification::centred);
    name.setFont (theme::font (11.0f, true));
    name.setColour (juce::Label::textColourId, theme::textDim);
    addAndMakeVisible (name);
}

void Knob::resized()
{
    auto r = getLocalBounds();
    name.setBounds (r.removeFromTop (16));
    slider.setBounds (r);
}

//==============================================================================
void IconButton::paintIcon (juce::Graphics& g, juce::Rectangle<float> r, Icon icon, bool on, bool over, bool down, juce::Colour onColour)
{
    if (icon != Icon::Menu)
    {
        g.setColour (on ? onColour.withAlpha (0.18f) : theme::raised.withAlpha (over ? 1.0f : 0.0f));
        g.fillRoundedRectangle (r, 6.0f);
    }
    auto c = icon == Icon::Menu ? theme::textDim.brighter (over ? 0.4f : 0.0f)
                                : (on ? onColour : theme::textDim.brighter (over ? 0.3f : 0.0f));
    if (down) c = c.brighter (0.2f);
    g.setColour (c);
    auto s = r.withSizeKeepingCentre (14.0f, 14.0f);
    juce::Path p;
    switch (icon)
    {
        case Icon::Power:
            p.addCentredArc (s.getCentreX(), s.getCentreY() + 0.5f, 6.0f, 6.0f, 0.0f, 0.65f, juce::MathConstants<float>::twoPi - 0.65f, true);
            p.startNewSubPath (s.getCentreX(), s.getY() - 0.5f);
            p.lineTo (s.getCentreX(), s.getCentreY());
            g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            break;
        case Icon::Headphones:
            p.addCentredArc (s.getCentreX(), s.getCentreY() + 1.0f, 6.0f, 6.0f, 0.0f, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
            g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.fillRoundedRectangle (s.getX() - 0.5f, s.getCentreY() + 1.0f, 3.5f, 6.0f, 1.2f);
            g.fillRoundedRectangle (s.getRight() - 3.0f, s.getCentreY() + 1.0f, 3.5f, 6.0f, 1.2f);
            break;
        case Icon::Menu:
            for (int i = -1; i <= 1; ++i)
                g.fillEllipse (s.getCentreX() + (float) i * 4.5f - 1.4f, s.getCentreY() - 1.4f, 2.8f, 2.8f);
            break;
    }
}

//==============================================================================
ValueLabel::ValueLabel()
{
    setJustificationType (juce::Justification::centred);
    setFont (theme::font (11.5f, true));
    setColour (juce::Label::textColourId, theme::textDim);
    setEditable (false, true, false);
    onTextChange = [this]
    {
        auto t = getText().trim().toLowerCase();
        float v;
        if (t.startsWith ("-inf") || t.startsWith (u8 ("-\xe2\x88\x9e")))
            v = -100.0f;
        else if (t.endsWith ("db"))
            v = t.getFloatValue();
        else if (t.endsWith ("%") || levelDisplay::percent())
            v = levelDisplay::percentToDb (t.getFloatValue());
        else
            v = t.getFloatValue();
        if (onValueTyped) onValueTyped (juce::jlimit (-100.0f, 6.0f, v));
    };
    levelDisplay::changed().addChangeListener (this);
}

ValueLabel::~ValueLabel()
{
    levelDisplay::changed().removeChangeListener (this);
}

void ValueLabel::setDb (float db)
{
    lastDb = db;
    if (! isBeingEdited())
        setText (formatLevel (db), juce::dontSendNotification);
}
}
