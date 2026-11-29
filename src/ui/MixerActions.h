#pragma once
#include "engine/Engine.h"
#include "engine/AppRouter.h"

namespace vm
{
// What strips need from the main window.
struct MixerActions
{
    virtual ~MixerActions() = default;
    virtual Engine& engine() = 0;
    virtual AppRouter& router() = 0;
    virtual void removeStripLater (Strip*) = 0;
    virtual void removeBusLater (Bus*) = 0;
    virtual void relayout() = 0;
    virtual void showAddChannelMenu (juce::Component* target) = 0;
    virtual void addMix() = 0;

    // Reordering mixes by dragging a column header. x is in column-header coordinates.
    virtual void beginMixDrag (Bus&, int grabX) = 0;
    virtual void dragMix (int x, juce::Point<int> screenPos) = 0;
    virtual void endMixDrag() = 0;

    // Reordering channels by dragging a row header. y is in row-header coordinates.
    virtual void beginChannelDrag (Strip&, int grabY) = 0;
    virtual void dragChannel (int y, juce::Point<int> screenPos) = 0;
    virtual void endChannelDrag() = 0;
};
}
