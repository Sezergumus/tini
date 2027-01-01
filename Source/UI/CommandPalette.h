#pragma once

#include "Theme.h"
#include "Icons.h"

//==============================================================================
/** Ctrl+K: one field that finds everything by name (presets, blocks, pedals, library files, actions). It lies over
    the whole window; the owner hands in what can be found and removes it in onClose. */
class CommandPalette : public juce::Component, private juce::ListBoxModel, private juce::KeyListener
{
public:
    struct Item
    {
        juce::String title, kind;
        Icons::Glyph icon;
        juce::Colour colour;
        std::function<void()> run;
        bool onlyWhenTyped = false;   // library files: there can be thousands
    };

    explicit CommandPalette (std::vector<Item> everything) : items (std::move (everything))
    {
        search.setOpaque (false);
        search.setTextToShowWhenEmpty ("Search presets, pedals, models and actions", Theme::textLo);
        search.setFont (Theme::ui (16.0f));
        search.setIndents (12, 11);
        search.onTextChange = [this] { filter(); };
        search.onReturnKey = [this] { choose (list.getSelectedRow()); };
        search.onEscapeKey = [this] { close(); };
        search.addKeyListener (this);
        addAndMakeVisible (search);

        list.setModel (this);
        list.setRowHeight (rowHeight);
        list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        list.setWantsKeyboardFocus (false);
        list.setMouseMoveSelectsRows (true);
        addAndMakeVisible (list);

        filter();
    }

    ~CommandPalette() override { search.removeKeyListener (this); }

    /** The palette is done: remove it. `run` (may be empty) is what was chosen, to call after that. */
    std::function<void (std::function<void()> run)> onClose;

    juce::TextEditor& getSearchBox() { return search; }
    int getNumMatches() const { return (int) matches.size(); }
    const Item& getMatch (int row) const { return items[(size_t) matches[(size_t) row]]; }
    int getSelectedRow() const { return list.getSelectedRow(); }

    /** Runs a line, as Enter or a click does. */
    void choose (int row)
    {
        if (juce::isPositiveAndBelow (row, getNumMatches()))
            finish (getMatch (row).run);
    }

    void close() { finish ({}); }

    bool keyPressed (const juce::KeyPress& key, juce::Component*) override
    {
        if (key == juce::KeyPress ('k', juce::ModifierKeys::commandModifier, 0))
        {
            close();
            return true;
        }

        const int delta = key.isKeyCode (juce::KeyPress::downKey)     ? 1
                        : key.isKeyCode (juce::KeyPress::upKey)       ? -1
                        : key.isKeyCode (juce::KeyPress::pageDownKey) ? visibleRows
                        : key.isKeyCode (juce::KeyPress::pageUpKey)   ? -visibleRows
                                                                      : 0;
        if (delta == 0 || matches.empty())
            return delta != 0;
        list.selectRow (juce::jlimit (0, getNumMatches() - 1, list.getSelectedRow() + delta));
        return true;
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::black.withAlpha (0.55f));

        const auto r = card.toFloat();
        juce::Path shape;
        shape.addRoundedRectangle (r, 18.0f);
        juce::DropShadow (juce::Colours::black.withAlpha (0.6f), 30, { 0, 10 }).drawForPath (g, shape);
        Theme::drawPanel (g, r, 18.0f);

        if (matches.empty())
        {
            g.setColour (Theme::textLo);
            g.setFont (Theme::ui (14.0f));
            g.drawText ("Nothing with that name", list.getBounds().withHeight (rowHeight), juce::Justification::centred, false);
        }
    }

    void resized() override
    {
        card = juce::Rectangle<int> (juce::jmin (600, getWidth() - 48), padding * 2 + searchHeight + 8 + juce::jlimit (1, visibleRows, getNumMatches()) * rowHeight)
                   .withPosition (0, 72)
                   .withX ((getWidth() - juce::jmin (600, getWidth() - 48)) / 2);
        auto b = card.reduced (padding);
        search.setBounds (b.removeFromTop (searchHeight));
        b.removeFromTop (8);
        list.setBounds (b);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! card.contains (e.getPosition()))
            close();
    }

private:
    static constexpr int rowHeight = 40, visibleRows = 10, searchHeight = 42, padding = 12;

    using juce::Component::keyPressed;

    void finish (std::function<void()> run)
    {
        // the palette is deleted in the handler: nothing may be touched after it, so it is called later
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<CommandPalette> (this), run]
        {
            if (safe == nullptr)
                return;
            auto handler = safe->onClose;
            if (handler)
                handler (run);
        });
    }

    /** How well `item` fits: 0 is best, -1 not at all. Every word has to be in the title or the kind. */
    static int rank (const Item& item, const juce::StringArray& words)
    {
        for (const auto& word : words)
            if (! item.title.containsIgnoreCase (word) && ! item.kind.containsIgnoreCase (word))
                return -1;
        const auto& first = words[0];
        return item.title.startsWithIgnoreCase (first)           ? 0
             : item.title.containsIgnoreCase (" " + first)       ? 1
             : item.title.containsIgnoreCase (first)             ? 2
                                                                 : 3;
    }

    void filter()
    {
        const auto words = juce::StringArray::fromTokens (search.getText().trim(), " ", "");

        std::vector<std::pair<int, int>> ranked;
        for (int i = 0; i < (int) items.size(); ++i)
        {
            const auto& item = items[(size_t) i];
            const int fit = words.isEmpty() ? (item.onlyWhenTyped ? -1 : 0) : rank (item, words);
            if (fit >= 0)
                ranked.push_back ({ fit, i });
        }
        std::sort (ranked.begin(), ranked.end());   // equal fits keep the order they were handed in

        matches.clear();
        for (const auto& [fit, index] : ranked)
            matches.push_back (index);

        resized();   // the card is as high as its lines
        list.updateContent();
        list.selectRow (0);
        list.repaint();
        repaint();
    }

    //==========================================================================
    int getNumRows() override { return (int) matches.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, getNumMatches()))
            return;

        const auto& item = getMatch (row);
        auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height);
        if (selected)
        {
            g.setColour (juce::Colours::white.withAlpha (0.10f));
            g.fillRoundedRectangle (r.reduced (0.0f, 1.0f), 10.0f);
        }

        r.reduce (10.0f, 0.0f);
        Icons::drawBadge (g, item.icon, r.removeFromLeft (26.0f).withSizeKeepingCentre (26.0f, 26.0f), item.colour);
        r.removeFromLeft (12.0f);

        g.setFont (Theme::ui (12.0f));
        g.setColour (Theme::textLo);
        g.drawText (item.kind, r.removeFromRight (190.0f), juce::Justification::centredRight, true);
        r.removeFromRight (12.0f);

        g.setFont (Theme::ui (14.0f, true));
        g.setColour (Theme::textHi);
        g.drawText (item.title, r, juce::Justification::centredLeft, true);
    }

    void listBoxItemClicked (int row, const juce::MouseEvent&) override { choose (row); }

    std::vector<Item> items;
    std::vector<int> matches;
    juce::TextEditor search;
    juce::ListBox list;
    juce::Rectangle<int> card;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CommandPalette)
};
