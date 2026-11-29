#pragma once
#include "GridCells.h"
#include "Core.h"

namespace vm
{
// Callbacks into the application (window management).
struct AppControl
{
    virtual ~AppControl() = default;
    virtual void hideWindow() = 0;
    virtual void quitApp() = 0;
    virtual bool trayAvailable() const = 0;
};

// Bottom bar: which mix you hear on the monitor output, where, and how loud.
class MonitorBar : public juce::Component, private juce::Timer
{
public:
    explicit MonitorBar (Engine&);
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();

private:
    void timerCallback() override { refresh(); }
    Engine& eng;
    IconButton icon { IconButton::Icon::Headphones };
    juce::TextButton source, device;
    LevelCell level;
    juce::Rectangle<int> labelArea;
};

// Routing matrix: one row per channel, one column per mix, a level cell at
// every crossing, plus "+" placeholders to add channels and mixes.
class MainComponent : public juce::Component, public MixerActions,
                      private juce::ChangeListener, private juce::Timer
{
public:
    MainComponent (Core&, AppControl&);
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    Engine& engine() override { return core.engine; }
    AppRouter& router() override { return core.router; }
    void removeStripLater (Strip*) override;
    void removeBusLater (Bus*) override;
    void relayout() override;
    void showAddChannelMenu (juce::Component* target) override;
    void addMix() override;
    void beginMixDrag (Bus&, int grabX) override;
    void dragMix (int x, juce::Point<int> screenPos) override;
    void endMixDrag() override;
    void beginChannelDrag (Strip&, int grabY) override;
    void dragChannel (int y, juce::Point<int> screenPos) override;
    void endChannelDrag() override;

    // Test hooks (used by --preview): drag a column (or row) so its left (top) edge
    // is at `offset`, or release it; rebuild the grid from the engine.
    void debugDrag (bool row, int index, int offset, bool release);
    void debugRebuild() { rebuild(); }

private:
    // Row headers (left) scroll vertically with the body; column headers (top)
    // scroll horizontally with it; the body scrolls both ways.
    class RowStrip : public juce::Component
    {
    public:
        void paint (juce::Graphics&) override;
        juce::Rectangle<int> masterLabel;
    };
    class BodyView : public juce::Viewport
    {
    public:
        std::function<void()> onScroll;
        void visibleAreaChanged (const juce::Rectangle<int>&) override { if (onScroll) onScroll(); }
    };

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void rebuild();
    void layoutGrid();
    int colX (int col) const;
    int rowY (int row) const;
    static void placeComponent (juce::Component*, juce::Rectangle<int>, bool animate);
    void placeColumn (int col, bool animate);
    void placeRow (int row, bool animate);
    void commitColumnOrder();
    void commitRowOrder();
    juce::String structureSignature() const;
    void showSettingsMenu();

    Core& core;
    AppControl& app;

    juce::Label title, status;
    juce::TextButton pluginsButton { "Plugins" };
    IconButton settingsButton { IconButton::Icon::Menu };
    BodyView view;
    juce::Component body, colClip, colInner, rowClip;
    RowStrip rowInner;
    juce::OwnedArray<ChannelHeader> rowHeaders;
    juce::OwnedArray<MixHeader> colHeaders;
    juce::OwnedArray<SendCell> cells;    // row-major: one per channel and mix
    juce::OwnedArray<LevelCell> masters;
    AddButton addChannelButton { "Add channel" }, addMixButton { "Add mix" };
    MonitorBar monitorBar;
    juce::TooltipWindow tooltips { this, 600 };

    juce::Rectangle<int> topBar, corner;
    void syncScroll();
    juce::String lastSignature;
    int ticks = 0;

    // drag state: display order of colHeaders / rowHeaders indices while dragging (empty = as built)
    std::vector<int> colOrder, rowOrder;
    int dragCol = -1, dragGrabX = 0, dragLeft = 0, colW = 0;
    int dragRow = -1, dragGrabY = 0, dragTop = 0;
};
}
