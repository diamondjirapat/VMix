#include "MainComponent.h"
#include "engine/PluginHost.h"

namespace vm
{
namespace layout
{
    constexpr int headerW = 300, rowH = 56, headH = 62, gap = 6, addColW = 84, addRowH = 38, masterGap = 20;
    constexpr int minColW = 176, maxColW = 380;
}

//==============================================================================
MonitorBar::MonitorBar (Engine& e)
    : eng (e), level (e.monitorDb, e.monitorMuted, e.monitorMeter, theme::text.withAlpha (0.85f))
{
    icon.setInterceptsMouseClicks (false, false);
    icon.setToggleState (true, juce::dontSendNotification);
    icon.onColour = theme::textDim;
    addAndMakeVisible (icon);

    source.setTooltip ("Which mix you hear");
    source.onClick = [this]
    {
        juce::PopupMenu m;
        for (int slot : eng.getMixOrder())
            if (auto* b = eng.getBus (slot)) m.addItem (100 + slot, b->name, true, eng.monitorBus.load() == slot);
        juce::Component::SafePointer<MonitorBar> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&source), [safe] (int r)
        {
            if (safe == nullptr || r < 100) return;
            safe->eng.monitorBus = r - 100;
            safe->refresh();
        });
    };
    addAndMakeVisible (source);

    device.setTooltip ("Monitor output device");
    device.setColour (juce::TextButton::textColourOffId, theme::textDim);
    device.onClick = [this]
    {
        auto devices = eng.getPlaybackDevices();
        juce::PopupMenu m;
        m.addItem (2000, "None", true, eng.getMonitorDevice().isEmpty());
        for (int i = 0; i < devices.size(); ++i)
            m.addItem (2001 + i, devices[i], true, devices[i] == eng.getMonitorDevice());
        juce::Component::SafePointer<MonitorBar> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&device), [safe, devices] (int r)
        {
            if (safe == nullptr || r < 2000) return;
            safe->eng.setMonitorDevice (r == 2000 ? juce::String() : devices[r - 2001]);
            safe->refresh();
        });
    };
    addAndMakeVisible (device);

    level.setPlain (true);
    level.setDescription ("Monitor Out volume");
    addAndMakeVisible (level);
    refresh();
    startTimer (500);
}

void MonitorBar::refresh()
{
    auto* b = eng.getBus (eng.monitorBus.load());
    const auto t = "Listening to  " + (b ? b->name : juce::String ("-"));
    if (source.getButtonText() != t) source.setButtonText (t);
    if (b)
    {
        source.setColour (juce::TextButton::buttonColourId, b->colour.withAlpha (0.2f));
        source.setColour (juce::TextButton::textColourOffId, b->colour.brighter (0.4f));
    }
    auto d = eng.getMonitorDevice().isEmpty() ? juce::String ("No output device") : eng.getMonitorDevice();
    if (device.getButtonText() != d) device.setButtonText (d);
}

void MonitorBar::resized()
{
    auto r = getLocalBounds().reduced (16, 10);
    icon.setBounds (r.removeFromLeft (26).withSizeKeepingCentre (26, 26));
    r.removeFromLeft (8);
    labelArea = r.removeFromLeft (96);
    level.setBounds (r.removeFromRight (juce::jmin (420, r.getWidth() / 2)));
    r.removeFromRight (12);
    const int srcW = juce::jmin (190, r.getWidth() / 2);
    source.setBounds (r.removeFromLeft (srcW).withSizeKeepingCentre (srcW, 28));
    r.removeFromLeft (8);
    const int devW = juce::jmin (320, r.getWidth());
    device.setBounds (r.removeFromLeft (devW).withSizeKeepingCentre (devW, 28));
}

void MonitorBar::paint (juce::Graphics& g)
{
    g.setColour (theme::panel);
    g.fillRect (getLocalBounds());
    g.setColour (theme::line);
    g.drawHorizontalLine (0, 0.0f, (float) getWidth());
    auto t = labelArea.withSizeKeepingCentre (labelArea.getWidth(), 34);
    g.setColour (theme::text);
    g.setFont (theme::font (12.5f, true));
    g.drawText ("Monitor Out", t.removeFromTop (18), juce::Justification::centredLeft);
    g.setColour (theme::textFaint);
    g.setFont (theme::font (10.5f));
    g.drawText ("What you hear", t, juce::Justification::centredLeft);
}

//==============================================================================
void MainComponent::RowStrip::paint (juce::Graphics& g)
{
    if (masterLabel.isEmpty()) return;
    g.setColour (theme::panel);
    g.fillRoundedRectangle (masterLabel.toFloat(), 8.0f);
    auto t = masterLabel.reduced (16, 0).withSizeKeepingCentre (masterLabel.getWidth() - 32, 34);
    g.setColour (theme::text);
    g.setFont (theme::font (13.0f, true));
    g.drawText ("Mix level", t.removeFromTop (18), juce::Justification::centredLeft);
    g.setColour (theme::textFaint);
    g.setFont (theme::font (11.0f));
    g.drawText ("Master volume of each mix", t, juce::Justification::centredLeft);
}

MainComponent::MainComponent (Core& c, AppControl& a) : core (c), app (a), monitorBar (c.engine)
{
    levelDisplay::setPercent (core.showLevelsAsPercent());
    title.setText (kAppName, juce::dontSendNotification);
    title.setFont (theme::font (16.0f, true));
    addAndMakeVisible (title);
    status.setFont (theme::font (11.5f));
    status.setColour (juce::Label::textColourId, theme::textFaint);
    status.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (status);

    pluginsButton.setTooltip ("Scan and manage VST3 plugins");
    pluginsButton.onClick = [] { PluginHost::get().showScanner(); };
    addAndMakeVisible (pluginsButton);
    settingsButton.setTooltip ("Settings");
    settingsButton.onClick = [this] { showSettingsMenu(); };
    addAndMakeVisible (settingsButton);

    addChannelButton.setTooltip ("Add an app channel or an input device");
    addChannelButton.onClick = [this] { showAddChannelMenu (&addChannelButton); };
    addMixButton.setTooltip ("Add a mix (e.g. a second stream or recording mix)");
    addMixButton.onClick = [this] { addMix(); };
    rowInner.addAndMakeVisible (addChannelButton);
    colInner.addAndMakeVisible (addMixButton);
    colClip.addAndMakeVisible (colInner);
    rowClip.addAndMakeVisible (rowInner);
    addAndMakeVisible (colClip);
    addAndMakeVisible (rowClip);

    view.setViewedComponent (&body, false);
    view.setScrollBarsShown (true, true);
    view.setScrollBarThickness (8);
    view.onScroll = [this] { syncScroll(); };
    addAndMakeVisible (view);
    addAndMakeVisible (monitorBar);

    if (! core.audioOk && ! core.isPreview())
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Audio server unavailable", core.audioError);

    core.engine.addChangeListener (this);
    rebuild();
    startTimerHz (2);
    setSize (1240, 720);
}

MainComponent::~MainComponent()
{
    core.engine.removeChangeListener (this);
}

//==============================================================================
juce::String MainComponent::structureSignature() const
{
    juce::String s;
    for (auto& st : core.engine.getStrips()) s << st->id << ':' << st->name << ';';
    s << '|';
    for (int slot : core.engine.getMixOrder())
        if (auto* b = core.engine.getBus (slot)) s << slot << ':' << b->name << ';';
    return s;
}

void MainComponent::rebuild()
{
    auto& eng = core.engine;
    lastSignature = structureSignature();
    cells.clear();
    masters.clear();
    rowHeaders.clear();
    colHeaders.clear();

    colOrder.clear();
    rowOrder.clear();
    dragCol = dragRow = -1;
    std::vector<Bus*> mixes;
    for (int slot : eng.getMixOrder()) if (auto* b = eng.getBus (slot)) mixes.push_back (b);

    for (auto* b : mixes)
    {
        colInner.addAndMakeVisible (colHeaders.add (new MixHeader (*this, *b)));
        auto* m = masters.add (new LevelCell (b->gainDb, b->muted, b->meter, b->colour));
        m->setDescription (b->name + " mix master");
        body.addAndMakeVisible (m);
    }

    for (auto& sp : eng.getStrips())
    {
        auto* s = sp.get();
        rowInner.addAndMakeVisible (rowHeaders.add (new ChannelHeader (*this, *s)));
        for (auto* b : mixes)
        {
            body.addAndMakeVisible (cells.add (new SendCell (*s, *b)));
        }
    }
    addMixButton.setVisible (eng.getNumBuses() < kMaxBuses);
    layoutGrid();
    monitorBar.refresh();
    repaint();
}

void MainComponent::layoutGrid()
{
    using namespace layout;
    const int nMix = colHeaders.size(), nRows = rowHeaders.size();
    const int availW = view.getWidth() - view.getScrollBarThickness();
    const int addW = addMixButton.isVisible() ? addColW + gap : 0;
    colW = nMix > 0 ? juce::jlimit (minColW, maxColW, (availW - addW - gap * nMix) / nMix) : minColW;

    addMixButton.setBounds (nMix * (colW + gap), 0, addColW, headH);
    const int bodyW = nMix * (colW + gap) + addW;
    colInner.setSize (juce::jmax (bodyW, availW) + 20, headH);

    // rows: headers on the left (cells are placed with their columns)
    for (int r = 0; r < nRows; ++r)
        placeComponent (rowHeaders[r], { 0, rowY (r), headerW, rowH }, false);
    int y = nRows * (rowH + gap);
    addChannelButton.setBounds (0, y, headerW, addRowH);
    y += addRowH + masterGap;
    rowInner.masterLabel = { 0, y, headerW, rowH };
    y += rowH + 8;

    // columns: header + one cell per row + master
    for (int col = 0; col < nMix; ++col)
        placeColumn (col, false);

    body.setSize (juce::jmax (bodyW, availW), y);
    rowInner.setSize (headerW, y + 20);
    rowInner.repaint();
    syncScroll();
}

//==============================================================================
// Grid positions. Columns and rows are indices into colHeaders / rowHeaders (build
// order); colOrder / rowOrder hold their display order while a drag rearranges them.
static int displayIndex (const std::vector<int>& order, int i)
{
    if (order.empty()) return i;
    const auto it = std::find (order.begin(), order.end(), i);
    return it != order.end() ? (int) std::distance (order.begin(), it) : i;
}

int MainComponent::colX (int col) const
{
    return col == dragCol ? dragLeft : displayIndex (colOrder, col) * (colW + layout::gap);
}

int MainComponent::rowY (int row) const
{
    return row == dragRow ? dragTop : displayIndex (rowOrder, row) * (layout::rowH + layout::gap);
}

void MainComponent::placeComponent (juce::Component* c, juce::Rectangle<int> r, bool animate)
{
    auto& animator = juce::Desktop::getInstance().getAnimator();
    if (animate)
    {
        if (animator.getComponentDestination (c) != r) animator.animateComponent (c, r, 1.0f, 140, false, 1.0, 1.0);
    }
    else
    {
        animator.cancelAnimation (c, false);
        c->setBounds (r);
    }
}

void MainComponent::placeColumn (int col, bool animate)
{
    using namespace layout;
    const int nMix = colHeaders.size(), nRows = rowHeaders.size(), x = colX (col);
    placeComponent (colHeaders[col], { x, 0, colW, headH }, animate);
    for (int r = 0; r < nRows; ++r)
        placeComponent (cells[r * nMix + col], { x, rowY (r), colW, rowH }, animate);
    placeComponent (masters[col], { x, nRows * (rowH + gap) + addRowH + masterGap, colW, rowH }, animate);
}

void MainComponent::placeRow (int row, bool animate)
{
    using namespace layout;
    const int nMix = colHeaders.size(), y = rowY (row);
    placeComponent (rowHeaders[row], { 0, y, headerW, rowH }, animate);
    for (int col = 0; col < nMix; ++col)
        placeComponent (cells[row * nMix + col], { colX (col), y, colW, rowH }, animate);
}

// Reorders the component arrays to the dragged order, so the grid matches the
// engine again without being rebuilt (which would cut the settle animation short).
void MainComponent::commitColumnOrder()
{
    if (colOrder.empty()) return;
    const int nMix = colHeaders.size(), nRows = rowHeaders.size();
    juce::OwnedArray<MixHeader> heads;
    juce::OwnedArray<LevelCell> mast;
    juce::OwnedArray<SendCell> cel;
    for (int col : colOrder) { heads.add (colHeaders[col]); mast.add (masters[col]); }
    for (int r = 0; r < nRows; ++r)
        for (int col : colOrder) cel.add (cells[r * nMix + col]);
    colHeaders.clear (false); masters.clear (false); cells.clear (false);
    colHeaders.swapWith (heads); masters.swapWith (mast); cells.swapWith (cel);
    colOrder.clear();
}

void MainComponent::commitRowOrder()
{
    if (rowOrder.empty()) return;
    const int nMix = colHeaders.size();
    juce::OwnedArray<ChannelHeader> heads;
    juce::OwnedArray<SendCell> cel;
    for (int r : rowOrder)
    {
        heads.add (rowHeaders[r]);
        for (int col = 0; col < nMix; ++col) cel.add (cells[r * nMix + col]);
    }
    rowHeaders.clear (false); cells.clear (false);
    rowHeaders.swapWith (heads); cells.swapWith (cel);
    rowOrder.clear();
}

// Moves `item` to the index nearest to `offset` (pixels from the first slot).
static bool reorder (std::vector<int>& order, int item, int offset, int pitch)
{
    const int target = juce::jlimit (0, (int) order.size() - 1, juce::roundToInt ((float) offset / (float) pitch));
    std::vector<int> next;
    for (int i : order) if (i != item) next.push_back (i);
    next.insert (next.begin() + target, item);
    if (next == order) return false;
    order = std::move (next);
    return true;
}

//==============================================================================
void MainComponent::beginMixDrag (Bus& b, int grabX)
{
    if (dragRow >= 0) return; // one drag at a time
    dragCol = -1;
    for (int i = 0; i < colHeaders.size(); ++i)
        if (&colHeaders[i]->getBus() == &b) dragCol = i;
    if (dragCol < 0) return;
    if (colOrder.empty())
        for (int i = 0; i < colHeaders.size(); ++i) colOrder.push_back (i);
    dragGrabX = grabX;
    dragLeft = colHeaders[dragCol]->getX();

    // lift the dragged column above its neighbours
    colHeaders[dragCol]->setDragging (true);
    colHeaders[dragCol]->toFront (false);
    for (int r = 0; r < rowHeaders.size(); ++r) cells[r * colHeaders.size() + dragCol]->toFront (false);
    masters[dragCol]->toFront (false);
}

void MainComponent::dragMix (int x, juce::Point<int> screenPos)
{
    if (dragCol < 0) return;
    const int pitch = colW + layout::gap, last = colHeaders.size() - 1;
    dragLeft = juce::jlimit (-pitch / 2, last * pitch + pitch / 2, x - dragGrabX);
    if (reorder (colOrder, dragCol, dragLeft, pitch))
        for (int col : colOrder) if (col != dragCol) placeColumn (col, true);
    placeColumn (dragCol, false);

    if (screenPos.x >= 0)
    {
        const auto local = view.getLocalPoint (nullptr, screenPos);
        view.autoScroll (local.x, view.getHeight() / 2, 40, 14);
    }
}

void MainComponent::endMixDrag()
{
    if (dragCol < 0) return;
    const int col = dragCol;
    dragCol = -1;
    colHeaders[col]->setDragging (false);
    placeColumn (col, true); // settle into its slot

    auto& bus = colHeaders[col]->getBus();
    const int newIndex = displayIndex (colOrder, col);
    const bool inSync = structureSignature() == lastSignature;
    commitColumnOrder();
    core.engine.moveMix (bus.slot, newIndex);
    if (inSync) lastSignature = structureSignature(); // the grid already shows the new order
}

void MainComponent::beginChannelDrag (Strip& s, int grabY)
{
    if (dragCol >= 0) return;
    dragRow = -1;
    for (int i = 0; i < rowHeaders.size(); ++i)
        if (&rowHeaders[i]->getStrip() == &s) dragRow = i;
    if (dragRow < 0) return;
    if (rowOrder.empty())
        for (int i = 0; i < rowHeaders.size(); ++i) rowOrder.push_back (i);
    dragGrabY = grabY;
    dragTop = rowHeaders[dragRow]->getY();

    rowHeaders[dragRow]->setDragging (true);
    rowHeaders[dragRow]->toFront (false);
    for (int col = 0; col < colHeaders.size(); ++col) cells[dragRow * colHeaders.size() + col]->toFront (false);
}

void MainComponent::dragChannel (int y, juce::Point<int> screenPos)
{
    if (dragRow < 0) return;
    const int pitch = layout::rowH + layout::gap, last = rowHeaders.size() - 1;
    dragTop = juce::jlimit (-pitch / 2, last * pitch + pitch / 2, y - dragGrabY);
    if (reorder (rowOrder, dragRow, dragTop, pitch))
        for (int r : rowOrder) if (r != dragRow) placeRow (r, true);
    placeRow (dragRow, false);

    if (screenPos.y >= 0)
    {
        const auto local = view.getLocalPoint (nullptr, screenPos);
        view.autoScroll (view.getWidth() / 2, local.y, 40, 14);
    }
}

void MainComponent::endChannelDrag()
{
    if (dragRow < 0) return;
    const int row = dragRow;
    dragRow = -1;
    rowHeaders[row]->setDragging (false);
    placeRow (row, true);

    auto& strip = rowHeaders[row]->getStrip();
    const int newIndex = displayIndex (rowOrder, row);
    const bool inSync = structureSignature() == lastSignature;
    commitRowOrder();
    core.engine.moveStrip (&strip, newIndex);
    if (inSync) lastSignature = structureSignature();
}

void MainComponent::debugDrag (bool row, int index, int offset, bool release)
{
    if (release) { if (row) endChannelDrag(); else endMixDrag(); return; }
    if (row)
    {
        if (! juce::isPositiveAndBelow (index, rowHeaders.size())) return;
        beginChannelDrag (rowHeaders[index]->getStrip(), 20);
        dragChannel (offset + 20, { -1, -1 });
    }
    else
    {
        if (! juce::isPositiveAndBelow (index, colHeaders.size())) return;
        beginMixDrag (colHeaders[index]->getBus(), 20);
        dragMix (offset + 20, { -1, -1 });
    }
}

void MainComponent::syncScroll()
{
    colInner.setTopLeftPosition (-view.getViewPositionX(), 0);
    rowInner.setTopLeftPosition (0, -view.getViewPositionY());
}

void MainComponent::relayout()
{
    if (structureSignature() != lastSignature) { rebuild(); return; }
    for (auto* h : colHeaders) h->refresh();
    monitorBar.refresh();
    repaint();
}

void MainComponent::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (! core.engine.isRunning() && core.audioOk)
    {
        core.audioOk = false;
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Audio server disconnected",
                                                "The connection to PipeWire was lost. Restart " + juce::String (kAppName) + " to reconnect.");
    }
    relayout();
}

static void closeEditorsFor (FxChain& chain)
{
    for (auto& s : chain.getSlots()) PluginHost::get().closeEditor (s->processor.get());
}

void MainComponent::removeStripLater (Strip* s)
{
    const int id = s->id;
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (this), id]
    {
        if (safe == nullptr) return;
        auto& eng = safe->core.engine;
        if (auto* st = eng.findStrip (id))
        {
            closeEditorsFor (st->fx);
            safe->cells.clear();       // cells reference the strip's atomics
            safe->rowHeaders.clear();
            eng.removeStrip (st);
            safe->rebuild();
        }
    });
}

void MainComponent::removeBusLater (Bus* b)
{
    const int slot = b->slot;
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (this), slot]
    {
        if (safe == nullptr) return;
        auto& eng = safe->core.engine;
        if (auto* bus = eng.getBus (slot))
        {
            closeEditorsFor (bus->fx);
            safe->cells.clear();
            safe->masters.clear();
            safe->colHeaders.clear();
            eng.removeBus (bus);
            safe->rebuild();
        }
    });
}

void MainComponent::addMix()
{
    auto& eng = core.engine;
    if (eng.getNumBuses() >= kMaxBuses) return;
    if (auto* b = eng.addBus ("Mix " + juce::String (eng.getNumBuses() + 1), false))
        for (auto& s : eng.getStrips()) s->sendOn[(size_t) b->slot] = false; // start empty: route by hand
    rebuild();
    view.setViewPosition (body.getWidth(), view.getViewPositionY());
}

void MainComponent::showAddChannelMenu (juce::Component* target)
{
    auto devices = core.engine.getCaptureDevices();
    juce::PopupMenu m, inputs;
    m.addItem (1, "App channel (virtual output)");
    for (int i = 0; i < devices.size(); ++i) inputs.addItem (100 + i, devices[i]);
    if (devices.isEmpty()) inputs.addItem (-1, "No input devices found", false);
    m.addSubMenu ("Input device", inputs);
    juce::Component::SafePointer<MainComponent> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target), [safe, devices] (int r)
    {
        if (safe == nullptr) return;
        auto& eng = safe->core.engine;
        Strip* s = nullptr;
        if (r == 1)
            s = eng.addStrip (Strip::Kind::Virtual, "App " + juce::String ((int) eng.getStrips().size() + 1));
        else if (r >= 100 && r - 100 < devices.size())
        {
            auto d = devices[r - 100];
            auto shortName = d.upToFirstOccurrenceOf (" Analog", false, false).upToFirstOccurrenceOf (" Digital", false, false).substring (0, 24);
            s = eng.addStrip (Strip::Kind::Input, shortName, d);
        }
        if (s == nullptr) return;
        for (auto& on : s->sendOn) on = false; // start unrouted: pick its mixes by hand
        safe->rebuild();
        safe->view.setViewPosition (safe->view.getViewPositionX(), safe->body.getHeight());
    });
}

void MainComponent::showSettingsMenu()
{
    juce::PopupMenu m;
    m.addSectionHeader ("Background");
    m.addItem (1, "Keep running when the window is closed", true, core.runInBackground());
    m.addItem (2, "Start on login (in the background)", true, Core::autostartEnabled());
    m.addSectionHeader ("Level display");
    m.addItem (5, "Decibels (dB)", true, ! levelDisplay::percent());
    m.addItem (6, "Percent (%)", true, levelDisplay::percent());
    m.addSeparator();
    m.addItem (3, "Hide window");
    addDangerItem (m, 4, "Quit " + juce::String (kAppName));
    juce::Component::SafePointer<MainComponent> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&settingsButton), [safe] (int r)
    {
        if (safe == nullptr) return;
        if (r == 1) safe->core.setRunInBackground (! safe->core.runInBackground());
        else if (r == 2) Core::setAutostart (! Core::autostartEnabled());
        else if (r == 3) safe->app.hideWindow();
        else if (r == 4) safe->app.quitApp();
        else if (r == 5 || r == 6)
        {
            safe->core.setShowLevelsAsPercent (r == 6);
            levelDisplay::setPercent (r == 6);
        }
    });
}

//==============================================================================
void MainComponent::timerCallback()
{
    auto& eng = core.engine;
    juce::String s;
    if (eng.isRunning())
    {
        const double sr = eng.getSampleRate();
        const int bs = eng.getBlockSize();
        const auto dot = u8 ("  \xc2\xb7  ");
        s << juce::String (sr / 1000.0, 1) << " kHz" << dot << bs << " samples" << dot
          << juce::String (1000.0 * bs / sr, 1) << " ms" << dot << "DSP " << juce::String (eng.getDspLoad(), 1) << "%";
    }
    else s = "Audio server not connected";
    status.setText (s, juce::dontSendNotification);
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (theme::bg);
    g.setColour (theme::line);
    g.drawHorizontalLine (topBar.getBottom(), 0.0f, (float) getWidth());

    auto t = corner.withSizeKeepingCentre (corner.getWidth(), 36).withTrimmedLeft (4);
    g.setColour (theme::text);
    g.setFont (theme::font (13.0f, true));
    g.drawText ("Channels", t.removeFromTop (18), juce::Justification::centredLeft);
    g.setColour (theme::textFaint);
    g.setFont (theme::font (11.0f));
    g.drawText (u8 ("Each cell is a channel's level in that mix  \xe2\x86\x92"), t, juce::Justification::centredLeft);
}

void MainComponent::resized()
{
    auto r = getLocalBounds();
    topBar = r.removeFromTop (52);
    auto tb = topBar.reduced (16, 12);
    title.setBounds (tb.removeFromLeft (140));
    settingsButton.setBounds (tb.removeFromRight (28));
    tb.removeFromRight (6);
    pluginsButton.setBounds (tb.removeFromRight (76));
    tb.removeFromRight (16);
    status.setBounds (tb);

    monitorBar.setBounds (r.removeFromBottom (58));
    r = r.reduced (12, 0).withTrimmedTop (12);
    auto head = r.removeFromTop (layout::headH);
    r.removeFromTop (layout::gap);
    corner = head.removeFromLeft (layout::headerW);
    head.removeFromLeft (layout::gap);
    colClip.setBounds (head);
    auto left = r.removeFromLeft (layout::headerW);
    r.removeFromLeft (layout::gap);
    rowClip.setBounds (left.withTrimmedBottom (view.getScrollBarThickness()));
    view.setBounds (r);
    layoutGrid();
}
}
