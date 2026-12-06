#include "GridCells.h"
#include "engine/Pulse.h"
#include "engine/PluginHost.h"

namespace vm
{
//==============================================================================
namespace
{
    // Content of the FX call-out: a title and the insert list, resized to fit.
    class FxPanel : public juce::Component
    {
    public:
        FxPanel (FxChain& chain, std::function<double()> sr, std::function<juce::String()> owner, std::function<void()> onChanged)
            : list (chain, std::move (sr), owner), changed (std::move (onChanged))
        {
            title.setText ("Effects  " + u8 ("\xc2\xb7") + "  " + owner(), juce::dontSendNotification);
            title.setFont (theme::font (12.5f, true));
            addAndMakeVisible (title);
            hint.setText (u8 ("Drag to reorder (audio runs top to bottom)\nClick a name to edit  \xc2\xb7  right-click for more"), juce::dontSendNotification);
            hint.setJustificationType (juce::Justification::topLeft);
            hint.setMinimumHorizontalScale (1.0f);
            hint.setFont (theme::font (10.5f));
            hint.setColour (juce::Label::textColourId, theme::textFaint);
            addAndMakeVisible (hint);
            list.onChanged = [this] { fit(); if (changed) changed(); };
            addAndMakeVisible (list);
            fit();
        }
        void fit() { setSize (270, 30 + list.getIdealHeight() + 36); }
        void resized() override
        {
            auto r = getLocalBounds();
            title.setBounds (r.removeFromTop (26));
            hint.setBounds (r.removeFromBottom (34));
            list.setBounds (r);
        }
    private:
        juce::Label title, hint;
        FxList list;
        std::function<void()> changed;
    };
}

FxChip::FxChip (FxChain& c, std::function<double()> sr, std::function<juce::String()> owner)
    : juce::TextButton ("FX"), chain (c), sampleRate (std::move (sr)), ownerName (std::move (owner))
{
    refresh();
}

void FxChip::refresh()
{
    int active = 0;
    for (auto& s : chain.getSlots()) if (! s->bypassed.load()) ++active;
    juce::StringArray names;
    for (auto& s : chain.getSlots()) names.add (s->getName() + (s->bypassed.load() ? " (off)" : ""));
    const auto text = chain.size() == 0 ? juce::String ("FX") : "FX " + juce::String (chain.size());
    if (getButtonText() != text) setButtonText (text);
    setToggleState (active > 0, juce::dontSendNotification);
    setTooltip (chain.size() == 0 ? juce::String ("Add effects") : names.joinIntoString (u8 ("  \xe2\x86\x92  ")));
}

void FxChip::clicked()
{
    juce::Component::SafePointer<FxChip> safe (this);
    auto panel = std::make_unique<FxPanel> (chain, sampleRate, ownerName, [safe] { if (safe) safe->refresh(); });
    juce::CallOutBox::launchAsynchronously (std::move (panel), getScreenBounds(), nullptr);
}

void FxChip::paintButton (juce::Graphics& g, bool over, bool)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool on = getToggleState();
    g.setColour (on ? theme::accent.withAlpha (over ? 0.28f : 0.18f) : theme::raised.brighter (over ? 0.08f : 0.0f));
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (on ? theme::accent.brighter (0.3f) : theme::textDim);
    g.setFont (theme::font (11.0f, true));
    g.drawText (getButtonText(), getLocalBounds(), juce::Justification::centred);
}

//==============================================================================
LevelCell::LevelCell (std::atomic<float>& d, std::atomic<bool>& m, LevelMeter& meter, juce::Colour a, std::function<float()> scale)
    : db (d), muted (m), accent (a)
{
    muteButton.setClickingTogglesState (true);
    muteButton.setColour (juce::TextButton::buttonOnColourId, theme::red.withAlpha (0.9f));
    muteButton.setColour (juce::TextButton::buttonColourId, theme::raised);
    muteButton.onClick = [this] { muted = muteButton.getToggleState(); syncMute(); };
    addAndMakeVisible (muteButton);

    slider.setAccent (accent);
    slider.setValue (db.load(), juce::dontSendNotification);
    slider.onValueChange = [this] { db = (float) slider.getValue(); value.setDb (db.load()); };
    slider.setSource (&meter, std::move (scale));
    addAndMakeVisible (slider);

    value.setDb (db.load());
    value.onValueTyped = [this] (float v) { slider.setValue (v, juce::sendNotificationSync); };
    addAndMakeVisible (value);
    syncMute();
}

void LevelCell::setControlsVisible (bool v)
{
    muteButton.setVisible (v);
    slider.setVisible (v);
    value.setVisible (v);
}

void LevelCell::syncMute()
{
    const bool m = muted.load();
    muteButton.setToggleState (m, juce::dontSendNotification);
    slider.setDimmed (m);
    value.setColour (juce::Label::textColourId, m ? theme::textFaint : theme::textDim);
    repaint();
}

void LevelCell::setDescription (const juce::String& d)
{
    muteButton.setTooltip ("Mute " + d);
    slider.setTooltip (d + "  (double-click: 0 dB, shift-drag: fine)");
    value.setTooltip ("Double-click to type a level");
}

void LevelCell::resized()
{
    auto r = getLocalBounds().reduced (10, 0);
    muteButton.setBounds (r.removeFromLeft (26).withSizeKeepingCentre (26, 24));
    r.removeFromLeft (4);
    value.setBounds (r.removeFromRight (48));
    slider.setBounds (r.withSizeKeepingCentre (r.getWidth(), 34));
}

void LevelCell::paint (juce::Graphics& g)
{
    if (plain) return;
    auto b = getLocalBounds().toFloat();
    g.setColour (isMouseOver (true) ? theme::panel2 : theme::panel);
    g.fillRoundedRectangle (b, 8.0f);
}

//==============================================================================
SendCell::SendCell (Strip& s, Bus& b)
    : LevelCell (s.sendDb[(size_t) b.slot], s.sendMute[(size_t) b.slot], s.meter, b.colour,
                 [&s, slot = b.slot] { return s.sendMute[(size_t) slot].load() ? 0.0f : dbToGain (s.sendDb[(size_t) slot].load()); }),
      strip (s), bus (b)
{
    setDescription (s.name + " in " + b.name + " mix");
    cross.setTooltip ("Remove " + s.name + " from the " + b.name + " mix");
    cross.onClick = [this] { setRouted (false); };
    addChildComponent (cross);
    setRouted (isRouted());
}

void SendCell::setRouted (bool on)
{
    strip.sendOn[(size_t) bus.slot] = on;
    setControlsVisible (on);
    setMouseCursor (on ? juce::MouseCursor::NormalCursor : juce::MouseCursor::PointingHandCursor);
    setTooltip (on ? juce::String() : "Click to send " + strip.name + " to the " + bus.name + " mix again");
    updateCross();
    repaint();
}

void SendCell::updateCross()
{
    cross.setVisible (isRouted() && isMouseOver (true));
}

void SendCell::resized()
{
    LevelCell::resized();
    cross.setBounds (getWidth() - 21, 3, 18, 18);
}

void SendCell::mouseUp (const juce::MouseEvent& e)
{
    if (! isRouted() && ! e.mods.isPopupMenu() && getLocalBounds().contains (e.getPosition()))
        setRouted (true);
}

void SendCell::paint (juce::Graphics& g)
{
    if (isRouted()) { LevelCell::paint (g); return; }

    // removed: an empty slot that only says what it does when you point at it
    const bool over = isMouseOver (true);
    auto b = getLocalBounds().toFloat().reduced (1.0f);
    juce::Path p, dashed;
    p.addRoundedRectangle (b, 8.0f);
    const float dashes[] = { 4.0f, 4.0f };
    juce::PathStrokeType (1.0f).createDashedStroke (dashed, p, dashes, 2);
    if (over)
    {
        g.setColour (theme::panel.withAlpha (0.7f));
        g.fillPath (p);
    }
    g.setColour (over ? theme::textDim : theme::line.withAlpha (0.6f));
    g.fillPath (dashed);
    if (over)
    {
        g.setColour (theme::text);
        g.setFont (theme::font (12.0f, true));
        g.drawFittedText ("+  Add to " + bus.name, getLocalBounds().reduced (10, 4), juce::Justification::centred, 1);
    }
}

void SendCell::CrossButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    auto r = getLocalBounds().toFloat();
    if (over || down)
    {
        g.setColour (theme::red.withAlpha (down ? 0.3f : 0.18f));
        g.fillRoundedRectangle (r, 4.0f);
    }
    const auto c = r.getCentre();
    const float d = 3.5f;
    juce::Path x;
    x.startNewSubPath (c.x - d, c.y - d); x.lineTo (c.x + d, c.y + d);
    x.startNewSubPath (c.x + d, c.y - d); x.lineTo (c.x - d, c.y + d);
    g.setColour (over || down ? theme::red : theme::textDim);
    g.strokePath (x, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

//==============================================================================
ChannelHeader::ChannelHeader (MixerActions& a, Strip& s)
    : actions (a), strip (s),
      fx (s.fx, [this] { return actions.engine().getSampleRate(); }, [this] { return strip.name; })
{
    power.setClickingTogglesState (true);
    power.setToggleState (strip.enabled.load(), juce::dontSendNotification);
    power.onColour = theme::green;
    power.setTooltip ("Channel on / off in every mix");
    power.onClick = [this] { strip.enabled = power.getToggleState(); repaint(); };
    addAndMakeVisible (power);

    name.setText (strip.name, juce::dontSendNotification);
    name.setFont (theme::font (13.5f, true));
    name.setMinimumHorizontalScale (0.75f);
    name.onTextChange = [this] { actions.engine().renameStrip (&strip, name.getText()); };
    name.setInterceptsMouseClicks (false, true); // header handles drag + double-click; the editor still gets clicks
    addAndMakeVisible (name);
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);

    subtitle.setFont (theme::font (11.0f));
    subtitle.setColour (juce::Label::textColourId, theme::textDim);
    subtitle.setMinimumHorizontalScale (0.9f);
    subtitle.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (subtitle);

    gain.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    gain.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    gain.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    gain.setRange (-24.0, 24.0, 0.1);
    gain.setTextValueSuffix (" dB");
    gain.setDoubleClickReturnValue (true, 0.0);
    gain.setPopupDisplayEnabled (true, true, nullptr);
    gain.setValue (strip.trimDb.load(), juce::dontSendNotification);
    gain.setColour (juce::Slider::thumbColourId, theme::textDim);
    gain.setTooltip ("Input gain (all mixes)");
    gain.onValueChange = [this] { strip.trimDb = (float) gain.getValue(); };
    addAndMakeVisible (gain);

    addAndMakeVisible (fx);
    menu.onClick = [this] { showMenu(); };
    addAndMakeVisible (menu);

    meter.setSource (&strip.meter);
    addAndMakeVisible (meter);

    updateSubtitle();
    startTimer (1000);
}

void ChannelHeader::timerCallback()
{
    updateSubtitle();
    fx.refresh();
}

void ChannelHeader::updateSubtitle()
{
    juce::String t;
    if (strip.kind == Strip::Kind::Virtual)
    {
        auto apps = actions.router().appsOnSink (strip.sinkNodeName);
        t = apps.isEmpty() ? "No apps  " + u8 ("\xc2\xb7") + "  " + strip.sinkDescription : apps.joinIntoString (", ");
    }
    else
        t = strip.device.isEmpty() ? juce::String ("No input selected") : strip.device;
    if (subtitle.getText() != t) { subtitle.setText (t, juce::dontSendNotification); subtitle.setTooltip (t); }
}

void ChannelHeader::resized()
{
    auto r = getLocalBounds().reduced (10, 8);
    meter.setBounds (r.removeFromRight (9).reduced (0, 2));
    r.removeFromRight (8);
    menu.setBounds (r.removeFromRight (22).withSizeKeepingCentre (22, 26));
    r.removeFromRight (2);
    fx.setBounds (r.removeFromRight (42).withSizeKeepingCentre (42, 24));
    r.removeFromRight (6);
    gain.setBounds (r.removeFromRight (34).withSizeKeepingCentre (34, 34));
    r.removeFromRight (6);
    r.removeFromLeft (10); // drag grip
    power.setBounds (r.removeFromLeft (26).withSizeKeepingCentre (26, 26));
    r.removeFromLeft (6);
    auto text = r.withSizeKeepingCentre (r.getWidth(), 38);
    name.setBounds (text.removeFromTop (21).withTrimmedLeft (-4));
    subtitle.setBounds (text.withTrimmedLeft (-4));
}

void ChannelHeader::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    g.setColour (dragging ? theme::raised : isMouseOver (true) ? theme::panel2 : theme::panel);
    g.fillRoundedRectangle (b, 8.0f);
    if (dragging)
    {
        g.setColour (theme::accent.withAlpha (0.8f));
        g.drawRoundedRectangle (b.reduced (0.5f), 8.0f, 1.2f);
    }
    // channel-type marker: app channels blue-grey, inputs green
    g.setColour (strip.kind == Strip::Kind::Virtual ? theme::textFaint : theme::green.withAlpha (0.7f));
    g.fillRoundedRectangle (b.getX(), b.getY() + 12.0f, 3.0f, b.getHeight() - 24.0f, 1.5f);

    // drag grip (2 x 3 dots) left of the power switch
    g.setColour (isMouseOver (true) || dragging ? theme::textDim : theme::textFaint.withAlpha (0.7f));
    const float gx = 11.0f, gy = b.getCentreY() - 5.0f;
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 2; ++col)
            g.fillEllipse (gx + (float) col * 4.0f, gy + (float) row * 4.0f, 2.2f, 2.2f);

    if (! strip.enabled.load())
    {
        g.setColour (theme::bg.withAlpha (0.4f));
        g.fillRoundedRectangle (b, 8.0f);
    }
}

juce::String ChannelHeader::getTooltip()
{
    const juce::String hint = "Drag to reorder  " + u8 ("\xc2\xb7") + "  double-click to rename";
    if (subtitle.getBounds().contains (getMouseXYRelative()))
        return subtitle.getText() + "\n" + hint; // the full app list, which is often cut off
    return hint;
}

void ChannelHeader::mouseDown (const juce::MouseEvent& e)
{
    dragStarted = false;
    if (e.mods.isPopupMenu()) showMenu();
}

void ChannelHeader::mouseDrag (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) return;
    if (! dragStarted)
    {
        if (e.getDistanceFromDragStart() < 5) return;
        dragStarted = true;
        actions.beginChannelDrag (strip, e.getMouseDownY());
        beginDragAutoRepeat (30); // keeps auto-scroll going while the mouse rests at an edge
    }
    if (auto* parent = getParentComponent())
        actions.dragChannel (e.getEventRelativeTo (parent).getPosition().y, e.getScreenPosition());
}

void ChannelHeader::mouseUp (const juce::MouseEvent&)
{
    if (! dragStarted) return;
    dragStarted = false;
    actions.endChannelDrag();
}

void ChannelHeader::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu()) name.showEditor();
}

void ChannelHeader::showMenu()
{
    juce::PopupMenu m;
    auto& eng = actions.engine();
    m.addItem (1, "Rename");

    juce::StringArray devices;
    std::vector<AppRouter::App> apps;
    if (strip.kind == Strip::Kind::Virtual)
    {
        juce::PopupMenu appMenu, removeMenu;
        apps = actions.router().getApps();
        for (int i = 0; i < (int) apps.size(); ++i)
        {
            const bool here = apps[(size_t) i].sinkName == strip.sinkNodeName;
            appMenu.addItem (1000 + i, apps[(size_t) i].name, true, here); // ticked: click again to remove
            if (here) removeMenu.addItem (3000 + i, apps[(size_t) i].name);
        }
        if (apps.empty()) appMenu.addItem (-1, "No apps are playing audio", false);
        m.addSubMenu ("Route app here", appMenu);
        m.addSubMenu ("Remove app from channel", removeMenu, removeMenu.getNumItems() > 0);
        m.addItem (2, "Make default system output");
    }
    else
    {
        juce::PopupMenu devMenu;
        devices = eng.getCaptureDevices();
        for (int i = 0; i < devices.size(); ++i)
            devMenu.addItem (2000 + i, devices[i], true, devices[i] == strip.device);
        if (devices.isEmpty()) devMenu.addItem (-1, "No input devices found", false);
        m.addSubMenu ("Input device", devMenu);
    }
    m.addSeparator();
    addDangerItem (m, 5, "Remove channel");

    juce::Component::SafePointer<ChannelHeader> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menu),
                     [safe, apps, devices] (int r)
                     {
                         if (safe == nullptr || r == 0) return;
                         auto& self = *safe;
                         auto& e = self.actions.engine();
                         if (r == 1) self.name.showEditor();
                         else if (r == 2) pulse::setDefaultSink (self.strip.sinkNodeName);
                         else if (r == 5) self.actions.removeStripLater (&self.strip);
                         else if (r >= 2000 && r - 2000 < devices.size()) { e.setStripDevice (&self.strip, devices[r - 2000]); self.updateSubtitle(); }
                         else if ((r >= 1000 && r - 1000 < (int) apps.size()) || (r >= 3000 && r - 3000 < (int) apps.size()))
                         {
                             auto& app = apps[(size_t) (r % 1000)];
                             auto& router = self.actions.router();
                             if (r >= 3000 || app.sinkName == self.strip.sinkNodeName)
                                 router.unrouteApp (app.index, self.strip.sinkNodeName, e.getMonitorDevice());
                             else
                                 router.moveApp (app.index, self.strip.sinkNodeName);
                             juce::Timer::callAfterDelay (400, [safe] { if (safe) safe->updateSubtitle(); });
                         }
                     });
}

//==============================================================================
MixHeader::MixHeader (MixerActions& a, Bus& b)
    : actions (a), bus (b),
      fx (b.fx, [this] { return actions.engine().getSampleRate(); }, [this] { return bus.name + " mix"; })
{
    name.setText (bus.name, juce::dontSendNotification);
    name.setFont (theme::font (13.5f, true));
    name.setEditable (false, false, false);
    name.onTextChange = [this] { actions.engine().renameBus (&bus, name.getText()); };
    name.setInterceptsMouseClicks (false, true); // header handles drag + double-click; the editor still gets clicks
    addAndMakeVisible (name);
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    setTooltip ("Drag to reorder  " + u8 ("\xc2\xb7") + "  double-click to rename");

    subtitle.setFont (theme::font (11.0f));
    subtitle.setColour (juce::Label::textColourId, theme::textDim);
    subtitle.setMinimumHorizontalScale (0.9f);
    subtitle.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (subtitle);

    listen.onColour = bus.colour;
    listen.setTooltip ("Listen to this mix on Monitor Out");
    listen.onClick = [this] { actions.engine().monitorBus = bus.slot; actions.relayout(); };
    addAndMakeVisible (listen);
    addAndMakeVisible (fx);
    menu.onClick = [this] { showMenu(); };
    addAndMakeVisible (menu);
    refresh();
    startTimer (500);
}

void MixHeader::refresh()
{
    juce::StringArray parts;
    if (bus.outputDevice.isNotEmpty()) parts.add (bus.outputDevice);
    if (bus.virtualMic) parts.add ("Virtual mic");
    auto t = parts.isEmpty() ? juce::String ("No output") : parts.joinIntoString (" + ");
    if (subtitle.getText() != t) { subtitle.setText (t, juce::dontSendNotification); subtitle.setTooltip (t); }
    const bool listening = actions.engine().monitorBus.load() == bus.slot;
    if (listen.getToggleState() != listening) listen.setToggleState (listening, juce::dontSendNotification);
    fx.refresh();
}

void MixHeader::resized()
{
    auto r = getLocalBounds().reduced (12, 8);
    r.removeFromTop (4); // colour bar
    r.removeFromLeft (10); // drag grip
    auto top = r.removeFromTop (24);
    menu.setBounds (top.removeFromRight (22));
    top.removeFromRight (2);
    fx.setBounds (top.removeFromRight (42).withSizeKeepingCentre (42, 24));
    top.removeFromRight (4);
    listen.setBounds (top.removeFromRight (28).withSizeKeepingCentre (28, 24));
    name.setBounds (top.withTrimmedLeft (-4));
    subtitle.setBounds (r.removeFromTop (18).withTrimmedLeft (-4));
}

void MixHeader::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    if (dragging)
    {
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillRoundedRectangle (b.translated (0.0f, 3.0f), 8.0f);
    }
    g.setColour (dragging ? theme::raised : isMouseOver (true) ? theme::panel2 : theme::panel);
    g.fillRoundedRectangle (b, 8.0f);
    if (dragging)
    {
        g.setColour (bus.colour.withAlpha (0.8f));
        g.drawRoundedRectangle (b.reduced (0.5f), 8.0f, 1.2f);
    }
    g.setColour (bus.colour);
    g.fillRoundedRectangle (b.getX() + 12.0f, b.getY() + 6.0f, b.getWidth() - 24.0f, 3.0f, 1.5f);

    // drag grip (2 x 3 dots) left of the name
    g.setColour (isMouseOver (true) || dragging ? theme::textDim : theme::textFaint.withAlpha (0.7f));
    const float gx = 12.0f, gy = (float) name.getBounds().getCentreY() - 5.0f;
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 2; ++col)
            g.fillEllipse (gx + (float) col * 4.0f, gy + (float) row * 4.0f, 2.2f, 2.2f);
}

void MixHeader::mouseDown (const juce::MouseEvent& e)
{
    dragStarted = false;
    if (e.mods.isPopupMenu()) showMenu();
}

void MixHeader::mouseDrag (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) return;
    if (! dragStarted)
    {
        if (e.getDistanceFromDragStart() < 5) return;
        dragStarted = true;
        actions.beginMixDrag (bus, e.getMouseDownX());
        beginDragAutoRepeat (30); // keeps auto-scroll going while the mouse rests at an edge
    }
    if (auto* parent = getParentComponent())
        actions.dragMix (e.getEventRelativeTo (parent).getPosition().x, e.getScreenPosition());
}

void MixHeader::mouseUp (const juce::MouseEvent&)
{
    if (! dragStarted) return;
    dragStarted = false;
    actions.endMixDrag(); // may rebuild the grid (asynchronously) and delete this header
}

void MixHeader::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu()) name.showEditor();
}

void MixHeader::showMenu()
{
    auto& eng = actions.engine();
    auto devices = eng.getPlaybackDevices();
    juce::PopupMenu m, out;
    out.addItem (2000, "None", true, bus.outputDevice.isEmpty());
    for (int i = 0; i < devices.size(); ++i)
        out.addItem (2001 + i, devices[i], true, devices[i] == bus.outputDevice);
    m.addItem (1, "Rename");
    m.addSubMenu ("Hardware output", out);
    m.addItem (2, "Publish as virtual microphone", true, bus.virtualMic);
    m.addItem (3, "Make default system microphone", bus.virtualMic);
    m.addItem (6, "Listen on Monitor Out");
    m.addSeparator();
    addDangerItem (m, 4, eng.getNumBuses() > 1 ? "Remove mix" : "Remove mix (at least one is needed)", eng.getNumBuses() > 1);

    juce::Component::SafePointer<MixHeader> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menu),
                     [safe, devices] (int r)
                     {
                         if (safe == nullptr || r == 0) return;
                         auto& self = *safe;
                         auto& e = self.actions.engine();
                         if (r == 1) self.name.showEditor();
                         else if (r == 2) e.setBusVirtualMic (&self.bus, ! self.bus.virtualMic);
                         else if (r == 3) pulse::setDefaultSource (self.bus.micNodeName);
                         else if (r == 4) { self.actions.removeBusLater (&self.bus); return; }
                         else if (r == 6) { e.monitorBus = self.bus.slot; self.actions.relayout(); }
                         else if (r == 2000) e.setBusOutputDevice (&self.bus, {});
                         else if (r > 2000 && r - 2001 < devices.size()) e.setBusOutputDevice (&self.bus, devices[r - 2001]);
                         if (safe) safe->refresh();
                     });
}

//==============================================================================
void AddButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    auto b = getLocalBounds().toFloat().reduced (1.0f);
    juce::Path p;
    p.addRoundedRectangle (b, 8.0f);
    juce::Path dashed;
    const float dashes[] = { 4.0f, 4.0f };
    juce::PathStrokeType (1.0f).createDashedStroke (dashed, p, dashes, 2);
    if (over || down)
    {
        g.setColour (theme::panel.withAlpha (0.7f));
        g.fillPath (p);
    }
    g.setColour (over ? theme::textDim : theme::line.brighter (0.15f));
    g.fillPath (dashed);
    g.setColour (over ? theme::text : theme::textDim);
    g.setFont (theme::font (12.0f, true));
    g.drawFittedText ("+  " + getButtonText(), getLocalBounds().reduced (6), juce::Justification::centred, 2);
}
}
