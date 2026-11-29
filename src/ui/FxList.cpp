#include "FxList.h"
#include "engine/PluginHost.h"

namespace vm
{
FxList::FxList (FxChain& c, std::function<double()> sr, std::function<juce::String()> owner)
    : chain (c), sampleRate (std::move (sr)), ownerName (std::move (owner))
{
}

void FxList::changed()
{
    repaint();
    if (onChanged) onChanged();
}

FxList::Hit FxList::find (juce::Point<int> p) const
{
    if (p.y < 2 || ! getLocalBounds().contains (p)) return {};
    const int row = (p.y - 2) / rowH;
    if (row == chain.size()) return { row, Part::add };
    if (! juce::isPositiveAndBelow (row, chain.size())) return {};
    const auto r = rowBounds (row);
    if (powerArea (r).contains (p)) return { row, Part::power };
    if (p.x < powerArea (r).getX()) return { row, Part::grip };
    return { row, Part::name };
}

//==============================================================================
void FxList::paintRow (juce::Graphics& g, const FxSlot& s, juce::Rectangle<int> row, Part hoverPart, bool lifted) const
{
    const auto r = row.toFloat().reduced (2.0f, 1.0f);
    const bool hover = hoverPart != Part::none;
    if (lifted)
    {
        juce::DropShadow (juce::Colours::black.withAlpha (0.5f), 10, { 0, 3 }).drawForRectangle (g, r.toNearestInt());
        g.setColour (theme::raised);
        g.fillRoundedRectangle (r, 5.0f);
        g.setColour (theme::accent.withAlpha (0.8f));
        g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.2f);
    }
    else if (hover)
    {
        g.setColour (theme::raised.withAlpha (0.6f));
        g.fillRoundedRectangle (r, 5.0f);
    }

    // drag grip (2 x 3 dots), as on the channel headers
    g.setColour (hover || lifted ? theme::textDim : theme::textFaint.withAlpha (0.7f));
    const float gx = r.getX() + 5.0f, gy = r.getCentreY() - 5.0f;
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 2; ++x)
            g.fillEllipse (gx + (float) x * 4.0f, gy + (float) y * 4.0f, 2.2f, 2.2f);

    // on / bypass: the same power button as a channel's
    const bool on = ! s.bypassed.load();
    IconButton::paintIcon (g, powerArea (row).toFloat(), IconButton::Icon::Power, on,
                           hoverPart == Part::power, pressed == &s && pressedPart == Part::power, theme::green);

    auto text = row.withLeft (powerArea (row).getRight() + 8).withTrimmedRight (10);
    if (! on)
    {
        g.setColour (theme::textFaint);
        g.setFont (theme::font (9.5f, true));
        g.drawText ("OFF", text.removeFromRight (28), juce::Justification::centredRight);
    }
    g.setColour (on ? theme::text : theme::textFaint);
    g.setFont (theme::font (11.5f));
    g.drawFittedText (s.getName(), text, juce::Justification::centredLeft, 1, 0.8f);
}

void FxList::paint (juce::Graphics& g)
{
    const int n = chain.size();
    // While dragging, the other rows close up around a gap where the lifted one will land.
    for (int pos = 0, src = 0; pos < n; ++pos)
    {
        const auto r = rowBounds (pos);
        if (dragging && pos == dragTo)
        {
            const auto gap = r.toFloat().reduced (2.0f, 1.0f);
            g.setColour (theme::accent.withAlpha (0.08f));
            g.fillRoundedRectangle (gap, 5.0f);
            g.setColour (theme::accent.withAlpha (0.45f));
            g.drawRoundedRectangle (gap.reduced (0.5f), 5.0f, 1.0f);
            continue;
        }
        if (dragging && src == dragFrom) ++src;
        if (auto* s = chain.get (src))
            paintRow (g, *s, r, ! dragging && hover.row == src ? hover.part : Part::none, false);
        ++src;
    }

    const auto add = rowBounds (n);
    const bool addHover = ! dragging && hover.part == Part::add;
    if (addHover)
    {
        g.setColour (theme::raised.withAlpha (0.6f));
        g.fillRoundedRectangle (add.toFloat().reduced (2.0f, 1.0f), 5.0f);
    }
    g.setColour (addHover ? theme::text : theme::textFaint);
    g.setFont (theme::font (11.5f));
    g.drawText ("+  Add effect", add.reduced (10, 0), juce::Justification::centredLeft);

    if (dragging)
        if (auto* s = chain.get (dragFrom))
            paintRow (g, *s, rowBounds (0).withY (dragY), Part::grip, true);
}

//==============================================================================
void FxList::updateHover (juce::Point<int> p)
{
    const auto h = find (p);
    if (h.row != hover.row || h.part != hover.part) { hover = h; repaint(); }
    setMouseCursor (dragging || h.part == Part::grip ? juce::MouseCursor::DraggingHandCursor
                  : h.part == Part::none           ? juce::MouseCursor::NormalCursor
                                                   : juce::MouseCursor::PointingHandCursor);
}

void FxList::mouseMove (const juce::MouseEvent& e) { updateHover (e.getPosition()); }

void FxList::mouseExit (const juce::MouseEvent&)
{
    if (dragging) return;
    hover = {};
    repaint();
}

void FxList::mouseDown (const juce::MouseEvent& e)
{
    pressed = nullptr;
    dragging = false;
    const auto h = find (e.getPosition());
    if (h.part == Part::add) { showAddMenu(); return; }
    auto* s = chain.get (h.row);
    if (s == nullptr) return;
    if (e.mods.isPopupMenu()) { showSlotMenu (s); return; }

    pressed = s;
    pressedPart = h.part;
    dragFrom = h.row;
    grabOffset = e.y - rowBounds (h.row).getY();
    repaint();
}

void FxList::mouseDrag (const juce::MouseEvent& e)
{
    if (pressed == nullptr || pressedPart == Part::power || e.mods.isPopupMenu()) return;
    if (! dragging)
    {
        if (e.getDistanceFromDragStart() < 4 || chain.size() < 2) return;
        if (chain.indexOf (pressed) != dragFrom) { pressed = nullptr; return; } // the chain changed underneath
        dragging = true;
        dragTo = dragFrom;
        hover = {};
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    }
    const int top = rowBounds (0).getY(), bottom = rowBounds (chain.size() - 1).getY();
    dragY = juce::jlimit (top, bottom, e.y - grabOffset);
    dragTo = juce::jlimit (0, chain.size() - 1, juce::roundToInt ((float) (dragY - top) / (float) rowH));
    repaint();
}

void FxList::mouseUp (const juce::MouseEvent& e)
{
    auto* s = pressed;
    const auto part = pressedPart;
    const bool wasDragging = dragging;
    pressed = nullptr;
    pressedPart = Part::none;
    dragging = false;

    if (s != nullptr && chain.indexOf (s) >= 0)
    {
        const auto h = find (e.getPosition());
        if (wasDragging)
        {
            if (dragTo != chain.indexOf (s)) { chain.moveTo (s, dragTo); changed(); }
        }
        else if (chain.get (h.row) == s && h.part == part)   // a click: released where it was pressed
        {
            if (part == Part::power)     toggle (s);
            else if (part == Part::name) openEditor (s);
        }
    }
    repaint();
    updateHover (e.getPosition());
}

void FxList::openEditor (FxSlot* s)
{
    PluginHost::get().openEditor (s->processor.get(), s->getName() + u8 ("  \xc2\xb7  ") + ownerName());
}

void FxList::toggle (FxSlot* s)
{
    s->bypassed = ! s->bypassed.load();
    changed();
}

void FxList::showAddMenu()
{
    juce::PopupMenu m, vst;
    m.addSectionHeader ("Built-in");
    m.addItem (1, "Parametric EQ");
    m.addItem (2, "Compressor");
    m.addItem (3, "Limiter");
    m.addItem (5, "Expander");
    m.addItem (6, "Noise Gate");
    m.addItem (4, "Noise Suppression (RNNoise)");
    auto plugins = PluginHost::get().addPluginsToMenu (vst, 100);
    if (plugins.isEmpty()) vst.addItem (-1, "No VST3 plugins scanned yet", false);
    m.addSeparator();
    m.addSubMenu ("VST3", vst);
    m.addItem (50, u8 ("Manage VST3 plugins\xe2\x80\xa6"));

    juce::Component::SafePointer<FxList> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                     [safe, plugins] (int r)
                     {
                         if (safe == nullptr || r == 0) return;
                         if (r == 1) safe->addEffect ("builtin:eq", {});
                         else if (r == 2) safe->addEffect ("builtin:comp", {});
                         else if (r == 3) safe->addEffect ("builtin:limiter", {});
                         else if (r == 4) safe->addEffect ("builtin:rnnoise", {});
                         else if (r == 5) safe->addEffect ("builtin:expander", {});
                         else if (r == 6) safe->addEffect ("builtin:gate", {});
                         else if (r == 50) PluginHost::get().showScanner();
                         else if (r >= 100 && r - 100 < plugins.size()) safe->addEffect ("vst3", plugins[r - 100]);
                     });
}

void FxList::addEffect (const juce::String& typeId, const juce::PluginDescription& desc)
{
    juce::String err;
    auto p = PluginHost::get().create (typeId, desc, sampleRate(), err);
    if (p == nullptr)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Could not load effect", err);
        return;
    }
    auto* slot = chain.insert (std::move (p), typeId, desc);
    changed();
    if (slot != nullptr) openEditor (slot);
}

void FxList::removeSlot (FxSlot* s)
{
    PluginHost::get().closeEditor (s->processor.get());
    auto owned = chain.remove (s);
    owned.reset();
    changed();
}

void FxList::showSlotMenu (FxSlot* s)
{
    juce::PopupMenu m;
    m.addItem (1, "Open editor");
    m.addItem (2, "Bypass", true, s->bypassed.load());
    m.addSeparator();
    const int index = chain.indexOf (s);
    m.addItem (3, "Move up", index > 0);
    m.addItem (4, "Move down", index < chain.size() - 1);
    m.addSeparator();
    addDangerItem (m, 5, "Remove effect");
    juce::Component::SafePointer<FxList> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                     [safe, s] (int r)
                     {
                         if (safe == nullptr) return;
                         // the slot may have been removed while the menu was open
                         if (safe->chain.indexOf (s) < 0) return;
                         switch (r)
                         {
                             case 1: safe->openEditor (s); break;
                             case 2: safe->toggle (s); break;
                             case 3: safe->chain.move (s, -1); safe->changed(); break;
                             case 4: safe->chain.move (s, 1); safe->changed(); break;
                             case 5: safe->removeSlot (s); break;
                             default: break;
                         }
                     });
}
}
