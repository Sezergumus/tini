#pragma once

#include "../PluginProcessor.h"
#include "../PedalCatalog.h"
#include "Theme.h"
#include "Widgets.h"
#include "Icons.h"

//==============================================================================
/** The block id of the cab: its item in the chain order, like every other block. */
constexpr int cabBlock = PedalCatalog::cabItem;

/** Colour of the page that belongs to a block: cyan for the amp and the cab, the soft colour of
    the category for a pedal. */
inline juce::Colour blockColour (int block)
{
    if (block == PedalCatalog::ampItem)
        return Theme::ampColour;
    if (block == cabBlock)
        return Theme::cabColour;

    return Theme::categoryColour (PedalCatalog::pedalOf (block).category);
}

//==============================================================================
/** A NAM pedal is named after its model: the file name without its extension. Without a model it is
    just "NAM Pedal". */
inline juce::String namPedalName (TiniAudioProcessor& p, int copy)
{
    const auto file = p.pedalNam[(size_t) copy].getFile();
    return file == juce::File() ? juce::String ("NAM Pedal") : file.getFileNameWithoutExtension();
}

/** What the model of a NAM pedal says about itself (empty until the background read is done). */
inline NamMetadata::Info namPedalInfo (TiniAudioProcessor& p, int copy)
{
    const auto file = p.pedalNam[(size_t) copy].getFile();
    return file.existsAsFile() ? p.metadata.get (file) : NamMetadata::Info();
}

//==============================================================================
/** What the menu of a block can do (see ChainBar::perform). */
enum class BlockAction { toggle = 1, duplicate, moveLeft, moveRight, resetKnobs, remove, pin };

/** The three dots of a tile: open the block's menu. */
class TileMenuButton : public juce::Button
{
public:
    TileMenuButton() : juce::Button ("tile_menu")
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setTooltip ("More (or right click)");
        setTriggeredOnMouseDown (true);
    }

    /** The tile behind is filled with the colour (selected). */
    void setOnColour (bool filled) { if (onColour != filled) { onColour = filled; repaint(); } }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        const auto r = getLocalBounds().toFloat();
        if (highlighted || down)
        {
            g.setColour (juce::Colours::white.withAlpha (onColour ? 0.22f : 0.10f));
            g.fillEllipse (r);
        }

        Icons::draw (g, Icons::more(), r.withSizeKeepingCentre (16.0f, 16.0f),
                     onColour ? juce::Colours::white : highlighted ? Theme::textHi : Theme::textLo, 1.5f);
    }

private:
    bool onColour = false;
};

//==============================================================================
/** The round dot of a tile. On a pedal it is the bypass switch (lit = active, hollow ring = bypassed);
    on the amp and the cab it only shows that the block is on. */
class TileDot : public juce::Button
{
public:
    TileDot() : juce::Button ("bypass") {}

    void setTint (juce::Colour c) { tint = c; }

    /** The tile behind is filled with the colour (selected): the dot is drawn in white then. */
    void setOnColour (bool filled) { if (onColour != filled) { onColour = filled; repaint(); } }

    /** Pedals toggle through their attachment; the amp and the cab do not react to clicks. */
    void setSwitchable (bool canSwitch)
    {
        setClickingTogglesState (canSwitch);
        setMouseCursor (canSwitch ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::DraggingHandCursor);
        setInterceptsMouseClicks (canSwitch, false);
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool) override
    {
        const auto dotArea = juce::Rectangle<float> (11.0f, 11.0f).withCentre (getLocalBounds().toFloat().getCentre());
        const bool on = getToggleState();
        const auto colour = onColour ? juce::Colours::white : tint;

        if (highlighted && getClickingTogglesState())
        {
            g.setColour (juce::Colours::white.withAlpha (onColour ? 0.18f : 0.08f));
            g.fillEllipse (dotArea.expanded (6.0f));
        }

        if (on)
        {
            juce::Path dot;
            dot.addEllipse (dotArea);
            juce::DropShadow (colour.withAlpha (0.7f), 8, {}).drawForPath (g, dot);   // a lit LED
            g.setColour (colour);
            g.fillPath (dot);
        }
        else
        {
            g.setColour (onColour ? juce::Colours::white.withAlpha (0.6f) : Theme::textLo);
            g.drawEllipse (dotArea.reduced (0.75f), 1.5f);
        }
    }

private:
    juce::Colour tint = Theme::accent;
    bool onColour = false;
};

//==============================================================================
/** One block in the chain strip: a pedal, the amp or the cab. It shows a dot in the colour of the
    block (the bypass switch on a pedal), the name and one line with the main value ("Time 380 ms",
    the model name, the IR name). Click it to open its page, drag it to another place in the chain. */
class BlockTile : public juce::Component, public juce::TooltipClient
{
public:
    static constexpr int width = 132, height = 104;
    static constexpr int minWidth = 96;   // in a long chain the tiles shrink down to this

    /** `block` is an item of the chain (see PedalCatalog). */
    BlockTile (int blockId, juce::AudioProcessorValueTreeState& state)
        : block (blockId), apvts (state), tint (blockColour (blockId))
    {
        const bool isPedal = PedalCatalog::isPedal (block);

        dot.setTint (tint);
        dot.setSwitchable (isPedal);
        dot.setToggleState (true, juce::dontSendNotification);
        addAndMakeVisible (dot);

        if (isPedal)
        {
            title = PedalCatalog::typeOf (block) == PedalCatalog::captureType ? juce::String ("NAM Pedal")
                                                                              : Theme::titleCase (PedalCatalog::displayName (block));
            activeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, PedalCatalog::onId (block), dot);
            lastActive = isActive();
            updateDetail();
        }
        else
        {
            title = block == cabBlock ? "Cab" : "Amp";
        }

        menuButton.onClick = [this] { if (onMenu) onMenu(); };
        addAndMakeVisible (menuButton);

        addMouseListener (this, true);   // hover over the dot or the menu button counts as hover over the tile
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    }

    int getBlock() const { return block; }
    int getItem() const { return block; }
    juce::Colour getColour() const { return tint; }
    bool isActive() const { return ! isPedalBlock() || dot.getToggleState(); }

    /** The bypass dot of a pedal tile (tests click it). */
    juce::Button& getDot() { return dot; }
    const juce::String& getDetail() const { return detail; }

    void setSelected (bool shouldBeSelected)
    {
        if (selected == shouldBeSelected)
            return;
        selected = shouldBeSelected;
        updateFill();
    }

    /** The page of this block is kept open beside the selected one: an outline in its colour. */
    void setPinned (bool shouldBePinned)
    {
        if (pinned == shouldBePinned)
            return;
        pinned = shouldBePinned;
        repaint();
    }

    bool isPinned() const { return pinned; }

    /** The value line of the amp and the cab tile (a pedal tile reads its own first knob). */
    void setDetail (const juce::String& text)
    {
        if (detail == text)
            return;
        detail = text;
        repaint();
    }

    /** A pedal that is named after something else than its type (the NAM pedal: its model). */
    void setTitle (const juce::String& text)
    {
        if (title == text)
            return;
        title = text;
        repaint();
    }

    const juce::String& getTitle() const { return title; }

    /** A pedal whose value line is not its first knob (a NAM pedal shows what its model is). */
    void setCustomDetail (const juce::String& text)
    {
        customDetail = true;
        setDetail (text);
    }

    std::function<void()> onMenu;
    TileMenuButton& getMenuButton() { return menuButton; }

    /** Called from the UI timer so host automation of the bypass state and the knob is reflected too. */
    bool refresh()
    {
        if (isPedalBlock() && ! customDetail)
            updateDetail();

        const bool now = isActive();
        if (now == lastActive)
            return false;

        lastActive = now;
        updateFill();
        return true;
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        const bool on = isActive();

        constexpr float radius = 16.0f;
        juce::Path card;
        card.addRoundedRectangle (r.reduced (1.0f), radius);

        if (isFilled())
        {
            // a widget filled with the block's colour
            g.setGradientFill (Theme::fillGradient (tint, r));
            g.fillPath (card);
            g.setColour (juce::Colours::white.withAlpha (0.22f));
            g.drawRoundedRectangle (r.reduced (1.5f), radius, 1.0f);
        }
        else
        {
            g.setColour (hover ? Theme::surfaceHi : Theme::surface);
            g.fillPath (card);

            // a faint wash of the block's colour from the top
            g.setGradientFill (juce::ColourGradient (tint.withAlpha (on ? 0.11f : 0.04f), r.getX(), r.getY(),
                                                     tint.withAlpha (0.0f), r.getX(), r.getBottom(), false));
            g.fillPath (card);
            // a selected pedal that is bypassed only gets the outline: filled would read as on
            const bool open = selected || pinned;
            g.setColour (open ? tint : juce::Colours::white.withAlpha (0.06f));
            g.drawRoundedRectangle (r.reduced (open ? 2.0f : 1.5f), radius, open ? 2.0f : 1.0f);
        }

        const auto titleColour  = isFilled() ? juce::Colours::white : on ? Theme::textHi : Theme::textMid;
        const auto detailColour = isFilled() ? juce::Colours::white.withAlpha (0.82f) : on ? Theme::textMid : Theme::textLo;

        const float inset = textInset();
        g.setColour (titleColour);
        g.setFont (titleFont());
        g.drawText (title, juce::Rectangle<float> (r.getX() + inset, r.getY() + 42.0f, r.getWidth() - inset * 2.0f, 20.0f),
                    juce::Justification::centredLeft, true);

        if (detail.isNotEmpty())
        {
            g.setColour (detailColour);
            g.setFont (detailFont());
            g.drawText (detailFits() || shortDetail.isEmpty() ? detail : shortDetail,
                        juce::Rectangle<float> (r.getX() + inset, r.getY() + 64.0f, r.getWidth() - inset * 2.0f, 16.0f),
                        juce::Justification::centredLeft, true);
        }
    }

    void resized() override
    {
        dot.setBounds (4, 4, 32, 32);
        menuButton.setBounds (getWidth() - 32, 6, 26, 26);
    }

    /** The full text, when the tile is too narrow to show it. */
    juce::String getTooltip() override
    {
        const bool titleFits = titleFont().getStringWidthFloat (title) <= textWidth();
        return titleFits && detailFits() ? juce::String() : title + "\n" + detail;
    }

    void mouseEnter (const juce::MouseEvent&) override { updateHover(); }
    void mouseExit  (const juce::MouseEvent&) override { updateHover(); }

private:
    bool isFilled() const            { return selected && isActive(); }

    void updateFill()
    {
        dot.setOnColour (isFilled());
        menuButton.setOnColour (isFilled());
        repaint();
    }

    bool isNarrow() const            { return getWidth() < 120; }
    float textInset() const          { return isNarrow() ? 10.0f : 14.0f; }
    float textWidth() const          { return (float) getWidth() - textInset() * 2.0f; }
    juce::Font titleFont() const     { return Theme::ui (isNarrow() ? 13.0f : 15.0f, true, -0.01f); }
    static juce::Font detailFont()   { return Theme::ui (12.0f); }
    bool detailFits() const          { return detailFont().getStringWidthFloat (detail) <= textWidth(); }

    bool isPedalBlock() const { return PedalCatalog::isPedal (block); }

    void updateHover()
    {
        const bool now = isMouseOver (true);
        if (now == hover)
            return;

        hover = now;
        repaint();
    }

    /** First knob of the pedal and its value, e.g. "Time 380 ms". */
    void updateDetail()
    {
        const auto& knobs = PedalCatalog::pedalOf (block).knobs;
        if (knobs.empty())
            return;

        const auto& k = knobs.front();
        const auto* value = apvts.getRawParameterValue (PedalCatalog::knobId (block, 0));
        if (value == nullptr)
            return;

        shortDetail = Theme::number (value->load(), k.decimals) + k.suffix;

        // a delay that is set to a note says which one
        if (const auto* option = PedalCatalog::pedalOf (block).optionID)
            if (auto* p = apvts.getParameter (PedalCatalog::suffixedId (option, PedalCatalog::copyOf (block))); p->getValue() > 0.0f)
                shortDetail = p->getCurrentValueAsText();

        setDetail (Theme::titleCase (k.label) + " " + shortDetail);
    }

    int block;
    juce::AudioProcessorValueTreeState& apvts;
    juce::Colour tint;
    juce::String title, detail, shortDetail;   // shortDetail: the value alone, for a narrow tile
    bool selected = false, pinned = false, hover = false, lastActive = true, customDetail = false;

    TileDot dot;
    TileMenuButton menuButton;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> activeAttachment;
};

//==============================================================================
/** The scrolling row of chain blocks (pedals, the amp and the cab, in signal order). Blocks can be dragged
    sideways to change their place in the chain; a click without a drag selects the block. */
class ChainStrip : public juce::Component, private juce::Timer
{
public:
    /** One thing in the chain: a pedal, the amp or the cab. */
    struct Item
    {
        int id;
        BlockTile* comp;
    };

    explicit ChainStrip (TiniAudioProcessor& p)
        : processor (p), apvts (p.apvts), ampTile (PedalCatalog::ampItem, p.apvts), cabTile (cabBlock, p.apvts)
    {
        for (auto* tile : { &ampTile, &cabTile })
        {
            addAndMakeVisible (tile);
            tile->addMouseListener (this, false);
        }
    }

    /** True if this pedal item (type + copy) is part of the signal chain. */
    static bool isInChain (juce::AudioProcessorValueTreeState& state, int item)
    {
        return state.getRawParameterValue (PedalCatalog::addedId (item))->load() > 0.5f;
    }

    /** First copy of this pedal type that is not in the chain yet, as an item number; -1 if all are used. */
    static int firstFreeCopy (juce::AudioProcessorValueTreeState& state, int type)
    {
        for (int copy = 0; copy < PedalCatalog::copiesOfType (type); ++copy)
            if (! isInChain (state, PedalCatalog::makeItem (type, copy)))
                return PedalCatalog::makeItem (type, copy);
        return -1;
    }

    static int copiesInChain (juce::AudioProcessorValueTreeState& state, int type)
    {
        int n = 0;
        for (int copy = 0; copy < PedalCatalog::copiesOfType (type); ++copy)
            n += isInChain (state, PedalCatalog::makeItem (type, copy)) ? 1 : 0;
        return n;
    }

    /** Called after the user dropped an item in a new place, with the item ids in their new order. */
    std::function<void (const std::vector<int>&)> onOrderChanged;

    /** Called when a block was clicked (pressed and released without dragging it). */
    std::function<void (int)> onItemClicked;

    /** Called when a block was clicked with the right button. */
    std::function<void (int)> onItemMenu;

    /** Recreates the pedals from the current parameter state and the processor's chain order. */
    void rebuild()
    {
        endDrag();
        animator.cancelAllAnimations (false);

        items.clear();
        pedals.clear();

        for (int id : processor.getChainOrder())
        {
            if (! PedalCatalog::isPedal (id))
            {
                items.push_back ({ id, PedalCatalog::isAmp (id) ? &ampTile : &cabTile });
                continue;
            }

            if (! isInChain (apvts, id))
                continue;

            auto* tile = pedals.add (new BlockTile (id, apvts));
            addAndMakeVisible (tile);
            tile->addMouseListener (this, false);
            items.push_back ({ id, tile });
        }

        applySelection();
    }

    void setSelected (int block)
    {
        selectedBlock = block;
        applySelection();
    }

    /** -1 for none. */
    void setPinned (int block)
    {
        pinnedBlock = block;
        applySelection();
    }

    BlockTile& getAmpTile() { return ampTile; }
    BlockTile& getCabTile() { return cabTile; }

    /** Positions every item for the given height and resizes the strip to fit. In a long chain first the
        gaps and then the tiles get narrower to stay inside `available`; past that the strip scrolls. */
    void layoutItems (int height, int available, bool animate = false)
    {
        stripHeight = height;
        availableWidth = available;
        targets.assign (items.size(), {});

        const int n = juce::jmax (1, (int) items.size());
        const int gap = n > 1 ? juce::jlimit (12, 24, (available - n * BlockTile::width) / (n - 1)) : 0;
        const int tileWidth = juce::jlimit (BlockTile::minWidth, BlockTile::width, (available - (n - 1) * gap) / n);
        const int y = (height - BlockTile::height) / 2;
        int x = 0;

        for (size_t i = 0; i < items.size(); ++i)
        {
            if (i > 0)
                x += gap;
            targets[i] = { x, y, tileWidth, BlockTile::height };
            x += tileWidth;
        }
        itemsRight = x;

        setSize (x, height);

        for (size_t i = 0; i < items.size(); ++i)
            if (! (dragging && (int) i == dragIndex))
                moveTo (*items[i].comp, targets[i], animate);
    }

    bool isDragging() const { return dragging; }

    /** Where a block sits in the strip (empty if it is not in the chain). */
    juce::Rectangle<int> getSlot (int block) const
    {
        for (size_t i = 0; i < items.size() && i < targets.size(); ++i)
            if (items[i].id == block)
                return targets[i];
        return {};
    }

    /** Ids of the items in their current order. */
    std::vector<int> getItemOrder() const
    {
        std::vector<int> ids;
        for (const auto& item : items)
            ids.push_back (item.id);
        return ids;
    }

    //==========================================================================
    // Drag and drop. The mouse handlers below call these; they are public so tests can drive them.

    /** Arms a drag on `comp`; nothing moves until the pointer travels a few pixels. */
    void startDrag (juce::Component& comp, juce::Point<int> stripPos)
    {
        endDrag();

        for (size_t i = 0; i < items.size(); ++i)
        {
            if (items[i].comp != &comp)
                continue;

            dragIndex = (int) i;
            downPos = stripPos;
            grabOffsetX = stripPos.x - comp.getX();
            orderAtStart = getItemOrder();
            armed = true;
            return;
        }
    }

    void dragTo (juce::Point<int> stripPos)
    {
        if (! armed)
            return;

        auto& comp = *items[(size_t) dragIndex].comp;

        if (! dragging)
        {
            if (stripPos.getDistanceFrom (downPos) < 6)
                return;

            dragging = true;
            animator.cancelAnimation (&comp, false);
            comp.toFront (false);
            comp.setAlpha (0.96f);
            startTimerHz (60);
        }

        const int x = juce::jlimit (0, juce::jmax (0, itemsRight - comp.getWidth()), stripPos.x - grabOffsetX);
        comp.setTopLeftPosition (x, targets[(size_t) dragIndex].getY());

        // Swap with a neighbour once the dragged item's centre reaches the neighbour's centre. (At the
        // ends the item is clamped, so its centre can only ever become equal to the end slot's centre.)
        const int centre = x + comp.getWidth() / 2;

        while (dragIndex + 1 < (int) items.size() && centre >= targets[(size_t) dragIndex + 1].getCentreX())
        {
            std::swap (items[(size_t) dragIndex], items[(size_t) dragIndex + 1]);
            ++dragIndex;
            layoutItems (stripHeight, availableWidth, true);
        }
        while (dragIndex > 0 && centre <= targets[(size_t) dragIndex - 1].getCentreX())
        {
            std::swap (items[(size_t) dragIndex], items[(size_t) dragIndex - 1]);
            --dragIndex;
            layoutItems (stripHeight, availableWidth, true);
        }

        repaint();
    }

    void endDrag()
    {
        if (! armed)
            return;

        const bool wasDragging = dragging;
        auto* comp = items[(size_t) dragIndex].comp;

        armed = dragging = false;
        stopTimer();

        if (wasDragging)
        {
            comp->setAlpha (1.0f);
            animator.animateComponent (comp, targets[(size_t) dragIndex], 1.0f, 140, false, 1.0, 1.0);

            if (getItemOrder() != orderAtStart && onOrderChanged)
                onOrderChanged (getItemOrder());
        }

        dragIndex = -1;
        repaint();
    }

    //==========================================================================
    void mouseDown (const juce::MouseEvent& e) override
    {
        pressedItem = -1;

        if (auto* comp = findItemComponent (e.originalComponent))
        {
            if (e.mods.isPopupMenu())
            {
                if (onItemMenu)
                    onItemMenu (comp->getBlock());
                return;
            }

            pressedItem = comp->getBlock();
            startDrag (*comp, e.getEventRelativeTo (this).getPosition());
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override { dragTo (e.getEventRelativeTo (this).getPosition()); }

    void mouseUp (const juce::MouseEvent& e) override
    {
        const bool wasDragging = dragging;
        endDrag();

        if (! wasDragging && pressedItem >= 0 && e.mouseWasClicked() && onItemClicked)
            onItemClicked (pressedItem);

        pressedItem = -1;
    }

    void paint (juce::Graphics& g) override
    {
        if (dragging && juce::isPositiveAndBelow (dragIndex, (int) items.size()))
        {
            // where the item will land
            auto slot = targets[(size_t) dragIndex].toFloat();
            juce::Path outline, dashed;
            outline.addRoundedRectangle (slot.reduced (0.5f), 8.0f);
            const float dashes[] = { 4.0f, 4.0f };
            juce::PathStrokeType (1.2f).createDashedStroke (dashed, outline, dashes, 2);
            g.setColour (Theme::textLo);
            g.fillPath (dashed);

            // lift: shadow under the item being carried
            juce::DropShadow (juce::Colours::black.withAlpha (0.55f), 16, { 0, 6 })
                .drawForRectangle (g, items[(size_t) dragIndex].comp->getBounds());
        }
    }

    juce::OwnedArray<BlockTile> pedals;

private:
    void applySelection()
    {
        for (auto& item : items)
        {
            item.comp->setSelected (item.id == selectedBlock);
            item.comp->setPinned (item.id == pinnedBlock);
        }
    }

    void timerCallback() override
    {
        auto mouse = juce::Desktop::getInstance().getMainMouseSource();
        if (! dragging || ! mouse.isDragging())
            return;

        auto* viewport = findParentComponentOfClass<juce::Viewport>();
        if (viewport == nullptr)
            return;

        // scroll the strip when an item is held near either edge
        const auto screenPos = mouse.getScreenPosition();
        const auto inViewport = viewport->getLocalPoint (nullptr, screenPos).roundToInt();

        const int edge = 56, visible = viewport->getMaximumVisibleWidth();
        int dx = 0;
        if (inViewport.x < edge)                dx = -(2 + (edge - inViewport.x) / 4);
        else if (inViewport.x > visible - edge) dx = 2 + (inViewport.x - (visible - edge)) / 4;

        if (dx != 0)
        {
            viewport->setViewPosition (juce::jmax (0, viewport->getViewPositionX() + dx), 0);
            dragTo (getLocalPoint (nullptr, screenPos).roundToInt());
        }
    }

    BlockTile* findItemComponent (juce::Component* c) const
    {
        for (; c != nullptr && c != this; c = c->getParentComponent())
            for (const auto& item : items)
                if (item.comp == c)
                    return item.comp;
        return nullptr;
    }

    void moveTo (juce::Component& comp, juce::Rectangle<int> bounds, bool animate)
    {
        if (comp.getBounds() == bounds)
            return;

        if (animate && comp.isVisible() && comp.getWidth() > 0)
        {
            animator.animateComponent (&comp, bounds, 1.0f, 140, false, 1.0, 1.0);
        }
        else
        {
            animator.cancelAnimation (&comp, false);
            comp.setBounds (bounds);
        }
    }

    TiniAudioProcessor& processor;
    juce::AudioProcessorValueTreeState& apvts;
    BlockTile ampTile, cabTile;
    juce::ComponentAnimator animator;

    std::vector<Item> items;
    std::vector<juce::Rectangle<int>> targets;
    int stripHeight = 0, availableWidth = 0, itemsRight = 0, selectedBlock = PedalCatalog::ampItem, pinnedBlock = -1, pressedItem = -1;

    bool armed = false, dragging = false;
    int dragIndex = -1, grabOffsetX = 0;
    juce::Point<int> downPos;
    std::vector<int> orderAtStart;
};

//==============================================================================
/** Round "+" at the end of the chain strip: opens the pedal picker (lit while it is open). */
class AddButton : public juce::Button
{
public:
    static constexpr int size = 36;

    AddButton() : juce::Button ("add")
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setTooltip ("Add pedal");
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        auto r = getLocalBounds().toFloat().withSizeKeepingCentre ((float) size, (float) size);
        const bool usable = isEnabled();

        const bool open = getToggleState();

        juce::Path disc;
        disc.addEllipse (r);
        const bool lit = usable && (open || highlighted || down);
        if (lit)
        {
            juce::DropShadow (Theme::accent.withAlpha (0.5f), 12, { 0, 2 }).drawForPath (g, disc);
            g.setGradientFill (Theme::fillGradient (down ? Theme::accent.darker (0.2f) : Theme::accent, r));
        }
        else
        {
            g.setColour (Theme::surfaceHi);
        }
        g.fillPath (disc);

        g.setColour (! usable ? Theme::disabled : lit ? juce::Colours::white : Theme::accent);
        g.fillRoundedRectangle (r.withSizeKeepingCentre (14.0f, 2.0f), 1.0f);
        g.fillRoundedRectangle (r.withSizeKeepingCentre (2.0f, 14.0f), 1.0f);
    }
};

//==============================================================================
/** One card of the pedal picker: a built-in pedal that can be added. */
class PedalRow : public juce::Button
{
public:
    static constexpr int height = 48;

    /** `type` is the pedal type; `copiesUsed` how many copies are in the chain already.
        The row is only disabled once every copy is in use. */
    PedalRow (int pedalType, int copiesUsed)
        : juce::Button (juce::String ("row_") + PedalCatalog::all()[(size_t) pedalType].name),
          type (pedalType), info (PedalCatalog::all()[(size_t) pedalType]),
          tint (Theme::categoryColour (info.category)),
          used (copiesUsed), inChain (copiesUsed >= PedalCatalog::copiesOfType (pedalType))
    {
        setEnabled (! inChain);
        setMouseCursor (inChain ? juce::MouseCursor::NormalCursor : juce::MouseCursor::PointingHandCursor);

        for (const auto& k : info.knobs)
            knobNames += (knobNames.isEmpty() ? juce::String() : juce::String (juce::CharPointer_UTF8 (" \xc2\xb7 "))) + Theme::titleCase (k.label);
    }

    const PedalCatalog::Pedal& getInfo() const { return info; }
    int getType() const { return type; }
    int getCopiesUsed() const { return used; }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        auto r = getLocalBounds().toFloat();
        const float alpha = inChain ? 0.45f : 1.0f;

        if (isEnabled() && (highlighted || down))
        {
            g.setColour (juce::Colours::white.withAlpha (down ? 0.10f : 0.06f));
            g.fillRoundedRectangle (r, 8.0f);
        }

        // an iOS settings-style icon: a rounded square in the category colour
        const auto icon = juce::Rectangle<float> (30.0f, 30.0f).withCentre ({ r.getX() + 21.0f, r.getCentreY() });
        Icons::drawBadge (g, Icons::pedal (info.name), icon, tint, alpha);

        const float textX = r.getX() + 48.0f;
        const float textW = r.getWidth() - textX - 90.0f;

        g.setColour (Theme::textHi.withAlpha (alpha));
        g.setFont (Theme::ui (14.0f, true));
        g.drawText (Theme::titleCase (info.name), juce::Rectangle<float> (textX, r.getCentreY() - 17.0f, textW, 18.0f),
                    juce::Justification::centredLeft, true);

        g.setColour (Theme::textLo.withAlpha (juce::jmin (1.0f, alpha + 0.2f)));
        g.setFont (Theme::ui (12.0f));
        g.drawText (knobNames, juce::Rectangle<float> (textX, r.getCentreY() + 1.0f, textW, 15.0f),
                    juce::Justification::centredLeft, true);

        // right side: how many copies are in the chain
        const auto right = juce::Rectangle<float> (r.getRight() - 92.0f, r.getY(), 80.0f, r.getHeight());
        g.setColour (Theme::textLo);
        g.setFont (Theme::ui (12.0f));

        if (inChain)
            g.drawText ("All in use", right, juce::Justification::centredRight, false);
        else if (used > 0)
            g.drawText (juce::String (used) + " in chain", right, juce::Justification::centredRight, false);
    }

private:
    int type;
    const PedalCatalog::Pedal& info;
    juce::Colour tint;
    int used;
    bool inChain;   // every copy is in the chain
    juce::String knobNames;
};

//==============================================================================
/** The top of the Rig: the chain of pedals, the amp and the cab, and the "+" button.
    Clicking a block selects it (onSelect), the page below shows it. */
class ChainBar : public juce::Component
{
public:
    explicit ChainBar (TiniAudioProcessor& p)
        : processor (p), apvts (p.apvts), strip (p)
    {
        viewport.setViewedComponent (&strip, false);
        viewport.setScrollBarsShown (false, true);
        viewport.setScrollBarThickness (6);
        addAndMakeVisible (viewport);

        addAndMakeVisible (addButton);

        strip.onOrderChanged = [this] (const std::vector<int>& visible) { applyVisibleOrder (visible); };
        strip.onItemClicked  = [this] (int block) { select (block); };
        addButton.onClick    = [this] { if (onAddRequested) onAddRequested(); };
        strip.onItemMenu     = [this] (int block) { showMenu (block); };
        strip.getCabTile().onMenu = [this] { showMenu (cabBlock); };
        strip.getAmpTile().onMenu = [this] { showMenu (PedalCatalog::ampItem); };

        rebuild();
        select (PedalCatalog::ampItem);
    }

    /** Called when the selected block changes. */
    std::function<void (int)> onSelect;

    /** Called when the "+" button was clicked: the owner shows or hides the pedal picker. */
    std::function<void()> onAddRequested;

    /** Lights the "+" button while the picker is open. */
    void setAddOpen (bool open) { addButton.setToggleState (open, juce::dontSendNotification); }

    int getSelected() const { return selected; }

    /** Called when a block was pinned (its page stays open beside the selected one) or unpinned (-1). */
    std::function<void (int)> onPinned;
    int getPinned() const { return pinned; }

    void select (int block)
    {
        if (block == pinned && selected != block)
            block = selected;   // its page is open already: both stay (and what covers them closes)
        else if (block != selected)
            previous = selected;

        selected = block;
        strip.setSelected (block);
        scrollToSelected();

        if (onSelect)
            onSelect (block);
    }

    //==========================================================================
    // The menu of a block

    bool canPerform (int block, BlockAction action) const
    {
        const bool isPedal = PedalCatalog::isPedal (block);
        const auto order = strip.getItemOrder();

        switch (action)
        {
            case BlockAction::toggle:
            case BlockAction::remove:     return isPedal;
            case BlockAction::duplicate:  return isPedal && ChainStrip::firstFreeCopy (apvts, PedalCatalog::typeOf (block)) >= 0;
            case BlockAction::moveLeft:   return ! order.empty() && order.front() != block;
            case BlockAction::moveRight:  return ! order.empty() && order.back() != block;
            case BlockAction::resetKnobs:
            case BlockAction::pin:        return true;
        }
        return false;
    }

    void perform (int block, BlockAction action)
    {
        if (! canPerform (block, action))
            return;

        switch (action)
        {
            case BlockAction::toggle:
                setValue (PedalCatalog::onId (block), apvts.getRawParameterValue (PedalCatalog::onId (block))->load() > 0.5f ? 0.0f : 1.0f);
                break;

            case BlockAction::duplicate:
                duplicate (block);
                break;

            case BlockAction::moveLeft:
            case BlockAction::moveRight:
            {
                auto order = strip.getItemOrder();
                const auto it = std::find (order.begin(), order.end(), block);
                std::iter_swap (it, action == BlockAction::moveLeft ? it - 1 : it + 1);
                applyVisibleOrder (order);
                rebuild();
                scrollToSelected();
                break;
            }

            case BlockAction::resetKnobs:
                for (const auto& id : block == PedalCatalog::ampItem ? juce::StringArray { "DRIVE", "LOW", "MID", "HIGH", "MASTER", "NAM_IN" }
                                    : block == cabBlock              ? juce::StringArray { "CAB_LOWCUT", "CAB_HIGHCUT" }
                                                                     : PedalCatalog::soundIds (block))
                    if (auto* param = apvts.getParameter (id))
                        setValue (id, param->convertFrom0to1 (param->getDefaultValue()));
                break;

            case BlockAction::pin:
                setPinned (block == pinned ? -1 : block);
                break;

            case BlockAction::remove:
                setValue (PedalCatalog::addedId (block), 0.0f);
                if (PedalCatalog::typeOf (block) == PedalCatalog::captureType)   // it lets go of its model
                    processor.unloadPedalModel (PedalCatalog::copyOf (block));
                refresh();
                break;
        }
    }

    /** Selects the block and opens its menu under its tile. */
    void showMenu (int block)
    {
        select (block);

        auto* tile = tileOf (block);
        if (tile == nullptr)
            return;

        juce::PopupMenu menu;
        auto add = [&] (BlockAction action, const juce::String& text) { menu.addItem ((int) action, text, canPerform (block, action)); };

        if (PedalCatalog::isPedal (block))
        {
            add (BlockAction::toggle, tile->isActive() ? "Bypass" : "Turn on");
            add (BlockAction::duplicate, "Duplicate");
            menu.addSeparator();
        }
        add (BlockAction::pin, block == pinned ? "Unpin page" : "Pin page");
        add (BlockAction::moveLeft, "Move left");
        add (BlockAction::moveRight, "Move right");
        add (BlockAction::resetKnobs, block == cabBlock ? "Reset filters" : "Reset knobs");
        if (canPerform (block, BlockAction::remove))
        {
            menu.addSeparator();
            add (BlockAction::remove, "Remove");
        }
        Theme::styleMenu (menu, *this);

        menu.showMenuAsync (Theme::menuBelow (*tile), [safe = juce::Component::SafePointer<ChainBar> (this), block] (int choice)
        {
            if (safe != nullptr && choice > 0)
                safe->perform (block, (BlockAction) choice);
        });
    }

    BlockTile* tileOf (int block)
    {
        if (block == cabBlock)
            return &strip.getCabTile();
        if (block == PedalCatalog::ampItem)
            return &strip.getAmpTile();
        for (auto* tile : strip.pedals)
            if (tile->getBlock() == block)
                return tile;
        return nullptr;
    }

    /** Called from the UI timer: reflects automation and state changes. */
    void refresh()
    {
        if (! strip.isDragging() && (currentMask() != shownMask || processor.getChainOrder() != shownOrder))
            rebuild();

        for (auto* p : strip.pedals)
            p->refresh();

        updateDetails();
    }

    void resized() override
    {
        auto b = getLocalBounds();
        const int h = b.getHeight();

        // on the signal line: the centre of the tiles, which leave 8 px for the scroll bar
        addButton.setBounds (juce::Rectangle<int> (b.removeFromRight (AddButton::size).getX(), (h - 8 - AddButton::size) / 2,
                                                   AddButton::size, AddButton::size));
        b.removeFromRight (16);

        viewport.setBounds (b);
        strip.layoutItems (juce::jmax (BlockTile::height, h - 8), b.getWidth());
        scrollToSelected();
    }

    void paint (juce::Graphics& g) override
    {
        // the signal line runs behind everything, from the first block to the "+"
        const float y = (float) getHeight() * 0.5f - 4.0f;
        g.setGradientFill (juce::ColourGradient (Theme::purple.withAlpha (0.5f), (float) viewport.getX(), y,
                                                 Theme::cabColour.withAlpha (0.5f), (float) addButton.getX(), y, false));
        g.fillRect ((float) viewport.getX(), y - 1.0f, (float) (addButton.getX() - viewport.getX()), 2.0f);
    }

    ChainStrip& getStrip() { return strip; }
    BlockTile& getCabTile() { return strip.getCabTile(); }
    AddButton& getAddButton() { return addButton; }

    /** Puts the first unused copy of a built-in pedal type into the chain and opens its page. */
    void addPedal (int type)
    {
        const int item = ChainStrip::firstFreeCopy (apvts, type);
        if (item < 0)
            return;

        setValue (PedalCatalog::onId (item), 1.0f);
        setValue (PedalCatalog::addedId (item), 1.0f);
        showNewItem (item);
    }

    /** Puts a NAM pedal with `model` into the chain and opens its page. Returns false if every NAM pedal
        slot is already in the chain or the file is missing. */
    bool addNamPedal (const juce::File& model)
    {
        const int item = ChainStrip::firstFreeCopy (apvts, PedalCatalog::captureType);
        if (item < 0 || ! model.existsAsFile())
            return false;

        processor.loadPedalModel (PedalCatalog::copyOf (item), model);
        setValue (PedalCatalog::onId (item), 1.0f);
        setValue (PedalCatalog::addedId (item), 1.0f);
        showNewItem (item);
        return true;
    }

private:
    bool isPartOfChain (int block) const { return ! PedalCatalog::isPedal (block) || ChainStrip::isInChain (apvts, block); }

    void setPinned (int block)
    {
        const int old = pinned;
        pinned = block;
        strip.setPinned (block);
        if (onPinned)
            onPinned (block);

        // the open page was pinned: the one that was open before comes beside it
        if (block >= 0 && block == selected)
        {
            const int beside = old >= 0 ? old : previous;
            select (beside != block && isPartOfChain (beside) ? beside
                    : block == PedalCatalog::ampItem          ? cabBlock
                                                              : PedalCatalog::ampItem);
        }
    }

    juce::uint64 currentMask() const
    {
        juce::uint64 mask = 0;
        for (int item = 0; item < PedalCatalog::numItems; ++item)
            if (PedalCatalog::isPedal (item) && ChainStrip::isInChain (apvts, item))
                mask |= (juce::uint64) 1 << item;
        return mask;
    }

    void rebuild()
    {
        shownMask = currentMask();
        shownOrder = processor.getChainOrder();
        strip.rebuild();

        for (auto* p : strip.pedals)
            p->onMenu = [this, item = p->getItem()] { showMenu (item); };

        strip.layoutItems (juce::jmax (BlockTile::height, getHeight() - 8), viewport.getWidth());
        strip.setSelected (selected);

        // a pedal that left the chain takes its page along; the selected one falls back to the amp
        const bool selectedLeft = ! isPartOfChain (selected);
        if (pinned >= 0 && (! isPartOfChain (pinned) || (selectedLeft && pinned == PedalCatalog::ampItem)))
            setPinned (-1);
        if (selectedLeft)
            select (PedalCatalog::ampItem);

        addButton.setEnabled (anyPedalLeft());
        updateDetails();
        repaint();
    }

    bool anyPedalLeft() const
    {
        for (int type = 0; type < PedalCatalog::count; ++type)
            if (ChainStrip::firstFreeCopy (apvts, type) >= 0)
                return true;
        return false;
    }

    /** The amp tile shows "Drive 50" for the built-in amp and the model name for a NAM model, the cab
        tile the loaded IR. */
    void updateDetails()
    {
        juce::String amp;
        if (processor.apvts.getRawParameterValue ("AMP_TYPE")->load() > 0.5f)
        {
            amp = processor.nam.getStatus().state == NamEngine::Status::State::ready ? processor.nam.getModelInfo().name
                                                                                    : juce::String ("No model");
        }
        else
        {
            amp = "Drive " + Theme::number (processor.apvts.getRawParameterValue ("DRIVE")->load(), 0);
        }

        strip.getAmpTile().setDetail (amp);

        // a NAM pedal carries the name of its model; under it, what the model is
        for (auto* tile : strip.pedals)
        {
            if (PedalCatalog::typeOf (tile->getItem()) != PedalCatalog::captureType)
                continue;

            const int copy = PedalCatalog::copyOf (tile->getItem());
            using State = NamEngine::Status::State;

            tile->setTitle (namPedalName (processor, copy));

            switch (processor.pedalNam[(size_t) copy].getStatus().state)
            {
                case State::ready:
                {
                    const auto line = namPedalInfo (processor, copy).shortLine();
                    tile->setCustomDetail (line.isNotEmpty() ? line : "Input " + juce::String (apvts.getRawParameterValue (PedalCatalog::knobId (tile->getItem(), 0))->load(), 1) + " dB");
                    break;
                }
                case State::loading: tile->setCustomDetail ("Loading..."); break;
                case State::failed:  tile->setCustomDetail ("Could not load"); break;
                case State::empty:   tile->setCustomDetail ("No model"); break;
            }
        }

        strip.getCabTile().setDetail (processor.loadedIrFile.existsAsFile() ? processor.loadedIrFile.getFileNameWithoutExtension()
                                                                 : juce::String ("Built-in"));
    }

    void setValue (const juce::String& id, float value)
    {
        if (auto* param = apvts.getParameter (id))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost (param->convertTo0to1 (value));
            param->endChangeGesture();
        }
    }

    /** Puts a second copy with the same settings (and model) right after the pedal. */
    void duplicate (int item)
    {
        const int copy = ChainStrip::firstFreeCopy (apvts, PedalCatalog::typeOf (item));

        auto from = PedalCatalog::soundIds (item), to = PedalCatalog::soundIds (copy);
        from.add (PedalCatalog::onId (item));
        to.add (PedalCatalog::onId (copy));
        for (int i = 0; i < from.size(); ++i)
            setValue (to[i], apvts.getRawParameterValue (from[i])->load());

        if (PedalCatalog::typeOf (item) == PedalCatalog::captureType)
        {
            const auto model = processor.pedalNam[(size_t) PedalCatalog::copyOf (item)].getFile();
            if (model.existsAsFile())
                processor.loadPedalModel (PedalCatalog::copyOf (copy), model);
            else
                processor.unloadPedalModel (PedalCatalog::copyOf (copy));
        }

        const auto old = processor.getChainOrder();
        std::vector<int> order (old.begin(), old.end());
        order.erase (std::find (order.begin(), order.end(), copy));
        order.insert (std::find (order.begin(), order.end(), item) + 1, copy);
        PedalCatalog::ChainOrder updated {};
        std::copy (order.begin(), order.end(), updated.begin());
        processor.setChainOrder (updated);

        setValue (PedalCatalog::addedId (copy), 1.0f);
        showNewItem (copy);
    }

    void showNewItem (int item)
    {
        rebuild();
        select (item);
    }

    /** The open block is always on screen, with a bit of its neighbour so the chain reads on. */
    void scrollToSelected()
    {
        const auto slot = strip.getSlot (selected);
        if (slot.isEmpty() || strip.isDragging())
            return;

        constexpr int peek = 40;
        const int left = viewport.getViewPositionX(), visible = viewport.getWidth();
        if (slot.getX() < left)
            viewport.setViewPosition (juce::jmax (0, slot.getX() - peek), 0);
        else if (slot.getRight() > left + visible)
            viewport.setViewPosition (juce::jmin (strip.getWidth() - visible, slot.getRight() + peek - visible), 0);
    }

    /** The strip only knows the items that are on screen. Pedals that are not in the chain keep
        their slot in the processor's order; the visible items are poured into the slots that the
        visible items used to occupy. */
    void applyVisibleOrder (const std::vector<int>& visible)
    {
        auto full = processor.getChainOrder();
        auto isVisible = [&] (int id) { return std::find (visible.begin(), visible.end(), id) != visible.end(); };

        size_t next = 0;
        for (auto& slot : full)
            if (isVisible (slot))
                slot = visible[next++];

        processor.setChainOrder (full);
        shownOrder = processor.getChainOrder();
    }

    TiniAudioProcessor& processor;
    juce::AudioProcessorValueTreeState& apvts;
    ChainStrip strip;
    juce::Viewport viewport;
    AddButton addButton;
    int selected = PedalCatalog::ampItem, previous = PedalCatalog::ampItem, pinned = -1;
    juce::uint64 shownMask = 0;
    PedalCatalog::ChainOrder shownOrder {};
};
