#pragma once

#include "../PluginProcessor.h"
#include "NeuralLookAndFeel.h"
#include "Panels.h"
#include "Footer.h"
#include "BlockPages.h"
#include "PresetBar.h"
#include "HeaderButtons.h"
#include "SettingsPage.h"
#include "TunerView.h"
#include "PedalPicker.h"
#include "LibraryPage.h"
#include "SetupPage.h"
#include "CommandPalette.h"
#include "../DropoutWatch.h"
#include "../StandaloneHooks.h"

/** The whole UI. It is never smaller than the design space (Theme::designWidth x designHeight); in a bigger window
    the editor gives it more room and scales it up a little (see TiniAudioProcessorEditor).

    Two pages, chosen with the tabs in the header. Rig: the chain strip and the page of the block that is
    selected in the strip. Library: the files in Documents/tini in four sections. The header (name, tabs,
    presets, settings) and the footer with the in / out meters and the audio device stay on both. Settings
    and the tuner open over the page that is showing.

    Models (.nam) and impulse responses dropped anywhere on the window are copied into the library
    (Documents/tini) and loaded: a model into the amp (a pedal capture becomes a NAM pedal in the chain),
    an impulse response into the cab.

    In the standalone the header is also the title bar: dragging it moves the window, a double click
    fits it to the screen, and minimise / fit / close buttons sit at its right end (StandaloneHooks).

    Keyboard shortcuts work in the standalone only, a DAW needs these keys itself: see handleShortcut(). */
class MainView : public juce::Component, public juce::FileDragAndDropTarget,
                 private juce::KeyListener, private juce::Timer
{
public:
    explicit MainView (TiniAudioProcessor& p)
        : processor (p), presetBar (p), chain (p), blocks (p), library (p), footer (p)
    {
        setLookAndFeel (&laf);

        addAndMakeVisible (presetBar);
        addAndMakeVisible (chain);
        addAndMakeVisible (blocks);
        addChildComponent (library);
        addAndMakeVisible (footer);

        rigTab.onClick     = [this] { if (rigTab.getToggleState()) showPage (Page::rig); };
        libraryTab.onClick = [this] { if (libraryTab.getToggleState()) showPage (Page::library); };
        rigTab.setToggleState (true, juce::dontSendNotification);
        addAndMakeVisible (rigTab);
        addAndMakeVisible (libraryTab);

        library.onLoadToAmp = [this] (const juce::File& file) { loadToAmp (file); };
        library.onLoadToCab = [this] (const juce::File& file) { loadToCab (file); };
        library.onAddToChain = [this] (const juce::File& file)
        {
            showPage (Page::rig);
            chain.addNamPedal (file);
        };

        gearButton.onClick = [this] { toggleSettings(); };
        addAndMakeVisible (gearButton);

        undoButton.onClick = [this] { processor.history.undo(); };
        redoButton.onClick = [this] { processor.history.redo(); };
        addAndMakeVisible (undoButton);
        addAndMakeVisible (redoButton);

        searchButton.onClick = [this] { togglePalette(); };
        addAndMakeVisible (searchButton);

        updateButton.onClick = [this] { askToUpdate(); };
        addChildComponent (updateButton);

        slotA.onClick = [this] { if (slotA.getToggleState()) processor.history.switchTo (0); };
        slotB.onClick = [this] { if (slotB.getToggleState()) processor.history.switchTo (1); };
        for (auto* b : { &slotA, &slotB })
        {
            b->setTooltip ("Compare two versions of your sound");
            addAndMakeVisible (b);
        }

        muteBanner.onUnmute = [this] { processor.setOutputMuted (false); };
        addChildComponent (muteBanner);
        dropoutButton.onClick = [this]
        {
            if (blocks.getOverlayKind() != BlockEditor::Overlay::settings)
                toggleSettings();
        };
        addChildComponent (dropoutButton);
        startedMuted = standalone && processor.isOutputMuted();

        setShortcutTooltip (undoButton, "Undo", "Ctrl+Z");
        setShortcutTooltip (redoButton, "Redo", "Ctrl+Y");
        setShortcutTooltip (searchButton, "Search everything", "Ctrl+K");
        setShortcutTooltip (footer.getTunerButton(), "Tuner", "T");
        setShortcutTooltip (presetBar.getSaveButton(), "Save as a preset", "Ctrl+S");
        setShortcutTooltip (presetBar.getPrevButton(), "Previous preset", "Page Up");
        setShortcutTooltip (presetBar.getNextButton(), "Next preset", "Page Down");

        if (standalone)
        {
            minimiseButton.onClick = [] { if (auto& f = StandaloneHooks::controller().minimise) f(); };
            maximiseButton.onClick = [] { if (auto& f = StandaloneHooks::controller().toggleMaximise) f(); };
            closeButton.onClick    = [] { if (auto& f = StandaloneHooks::controller().close) f(); };

            for (auto* b : { &minimiseButton, &maximiseButton, &closeButton })
                addAndMakeVisible (b);
        }

        footer.onTunerClicked = [this] { toggleTuner(); };
        blocks.onOverlayChanged = [this]
        {
            const bool settingsOpen = blocks.getOverlayKind() == BlockEditor::Overlay::settings;

            // however the setup was left, it does not come back by itself
            if (setupOpen && blocks.getOverlayKind() != BlockEditor::Overlay::setup)
                processor.setSetupDone (true);
            setupOpen = blocks.getOverlayKind() == BlockEditor::Overlay::setup;

            gearButton.setToggleState (settingsOpen, juce::dontSendNotification);
            footer.setTunerOpen (blocks.getOverlayKind() == BlockEditor::Overlay::tuner);
            chain.setAddOpen (blocks.getOverlayKind() == BlockEditor::Overlay::addPedal);

            updatePages();
            resized();
        };

        chain.onSelect = [this] (int block) { blocks.show (block); };
        chain.onPinned = [this] (int block) { blocks.setPinned (block); };
        blocks.onPinClicked = [this] (int block) { chain.perform (block, BlockAction::pin); };
        chain.onAddRequested = [this] { togglePedalPicker(); };
        blocks.show (chain.getSelected());

        startTimerHz (60);
    }

    ~MainView() override
    {
        stopTimer();
        if (keySource != nullptr)
            keySource->removeKeyListener (this);
        setLookAndFeel (nullptr);
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        if (dropHighlight)
        {
            g.setColour (Theme::accent.withAlpha (0.8f));
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (3.0f), 10.0f, 2.0f);
        }
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (Theme::bg);
        paintHeader (g, getLocalBounds().toFloat().removeFromTop ((float) headerH));
    }

    void resized() override
    {
        // right end of the header: window buttons (standalone only), then the gear
        auto right = juce::Rectangle<int> (getWidth(), headerH).reduced (0, (headerH - WindowButton::height) / 2);
        if (minimiseButton.isVisible())
        {
            right.removeFromRight (6);
            closeButton.setBounds    (right.removeFromRight (WindowButton::width));
            maximiseButton.setBounds (right.removeFromRight (WindowButton::width));
            minimiseButton.setBounds (right.removeFromRight (WindowButton::width));
            right.removeFromRight (10);
        }
        else
        {
            right.removeFromRight (margin - 6);
        }
        gearButton.setBounds (right.removeFromRight (GearButton::size).withSizeKeepingCentre (GearButton::size, GearButton::size));

        presetBar.setBounds (juce::Rectangle<int> (PresetBar::width, PresetBar::height)
                                 .withCentre ({ getWidth() / 2, headerH / 2 }));

        // the tabs sit right after the name
        {
            auto tabs = juce::Rectangle<int> (margin + 72, 0, getWidth(), headerH);
            rigTab.setBounds (tabs.removeFromLeft (rigTab.getIdealWidth()));
            libraryTab.setBounds (tabs.removeFromLeft (libraryTab.getIdealWidth()));
            tabs.removeFromLeft (16);
            undoButton.setBounds (tabs.removeFromLeft (IconButton::size).withSizeKeepingCentre (IconButton::size, IconButton::size));
            tabs.removeFromLeft (4);
            redoButton.setBounds (tabs.removeFromLeft (IconButton::size).withSizeKeepingCentre (IconButton::size, IconButton::size));
            tabs.removeFromLeft (12);
            searchButton.setBounds (tabs.removeFromLeft (IconButton::size).withSizeKeepingCentre (IconButton::size, IconButton::size));
            tabs.removeFromLeft (6);
            updateButton.setBounds (tabs.removeFromLeft (UpdateButton::width).withSizeKeepingCentre (UpdateButton::width, UpdateButton::height));
        }

        // A / B right of the place of the Save button
        {
            auto ab = juce::Rectangle<int> (presetBar.getX() + PresetBar::saveRight + 20, 0, getWidth(), headerH);
            slotA.setBounds (ab.removeFromLeft (slotA.getIdealWidth()));
            slotB.setBounds (ab.removeFromLeft (slotB.getIdealWidth()));
        }

        auto b = getLocalBounds();
        b.removeFromTop (headerH);

        footer.setBounds (b.removeFromBottom (footerH).reduced (margin, 0));
        const auto chainArea = b.removeFromTop (chainH).reduced (margin, 0);
        chain.setBounds (chainArea);

        auto blockArea = b.reduced (margin, 0).withTrimmedBottom (8).withTrimmedTop (4);
        // Settings, and the tuner opened from the Library, also take the chain strip's place (there is no strip then)
        const auto overlay = blocks.getOverlayKind();
        if (overlay == BlockEditor::Overlay::settings || overlay == BlockEditor::Overlay::setup
            || (page == Page::library && overlay != BlockEditor::Overlay::none && overlay != BlockEditor::Overlay::addPedal))
            blockArea.setTop (chainArea.getY());
        blocks.setBounds (blockArea);

        // in the footer: the mute note next to the mute button, the dropout warning left of the tuner
        {
            const auto mute = footer.getMuteButton().getBounds() + footer.getPosition();
            muteBanner.setBounds (juce::Rectangle<int> (MuteBanner::width, MuteBanner::height)
                                      .withCentre ({ mute.getX() - 10 - MuteBanner::width / 2, mute.getCentreY() }));
            const int left = footer.getX() + footer.inMeter.getRight(), right = footer.getX() + footer.getTunerButton().getX();
            dropoutButton.setBounds (juce::Rectangle<int> (DropoutButton::width, DropoutButton::height)
                                         .withCentre ({ (left + right) / 2, mute.getCentreY() }));
        }

        // the Library takes the place of the chain strip and the block page
        library.setBounds (blockArea.withTop (chainArea.getY()));

        if (palette != nullptr)
            palette->setBounds (getLocalBounds());
    }

    //==========================================================================
    enum class Page { rig, library };

    Page getPage() const { return page; }

    /** Opens a page. Anything open over the page (Settings, the tuner, the pedal picker) closes. */
    void showPage (Page newPage)
    {
        page = newPage;
        rigTab.setToggleState (newPage == Page::rig, juce::dontSendNotification);
        libraryTab.setToggleState (newPage == Page::library, juce::dontSendNotification);
        blocks.closeOverlay();   // (updates the pages through onOverlayChanged when something was open)
        updatePages();
        resized();
    }

    //==========================================================================
    /** Space mutes, T opens the tuner, Ctrl+Z / Ctrl+Y undo and redo, Ctrl+S saves, Ctrl+K searches, Page Up / Down
        step through the presets. Returns false for any other key, and while text is being typed. */
    bool handleShortcut (const juce::KeyPress& key)
    {
        if (dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent()) != nullptr)
            return false;

        // mute comes first: it has to work whatever is open
        if (key == juce::KeyPress (juce::KeyPress::spaceKey))
        {
            processor.setOutputMuted (! processor.isOutputMuted());
            return true;
        }

        if (juce::Component::getCurrentlyModalComponent() != nullptr)
            return false;

        const auto ctrl = juce::ModifierKeys::commandModifier;
        if (key == juce::KeyPress ('t'))                              toggleTuner();
        else if (key == juce::KeyPress ('z', ctrl, 0))                processor.history.undo();
        else if (key == juce::KeyPress ('y', ctrl, 0)
                 || key == juce::KeyPress ('z', ctrl | juce::ModifierKeys::shiftModifier, 0)) processor.history.redo();
        else if (key == juce::KeyPress ('s', ctrl, 0))                { if (presetBar.getSaveButton().isVisible()) presetBar.showSaveDialog(); }
        else if (key == juce::KeyPress ('k', ctrl, 0))                togglePalette();
        else if (key == juce::KeyPress (juce::KeyPress::pageUpKey))   presetBar.step (-1);
        else if (key == juce::KeyPress (juce::KeyPress::pageDownKey)) presetBar.step (+1);
        else return false;

        return true;
    }

    /** Listens on the window, so the keys work wherever the last click was. */
    void parentHierarchyChanged() override
    {
        auto* top = getTopLevelComponent();
        if (! standalone || top == keySource.getComponent())
            return;

        if (keySource != nullptr)
            keySource->removeKeyListener (this);
        keySource = top;
        top->addKeyListener (this);
    }

    //==========================================================================
    // The header drags the window (standalone). Mouse events that no child took end up here.
    void mouseDown (const juce::MouseEvent& e) override
    {
        dragging = StandaloneHooks::controller().available() && e.getPosition().y < headerH;

        if (dragging)
            if (auto* window = getTopLevelComponent())
                dragger.startDraggingComponent (window, e.getEventRelativeTo (window));
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragging)
            if (auto* window = getTopLevelComponent())
                dragger.dragComponent (window, e.getEventRelativeTo (window), nullptr);
    }

    void mouseUp (const juce::MouseEvent&) override { dragging = false; }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (StandaloneHooks::controller().available() && e.getPosition().y < headerH)
            if (auto& toggle = StandaloneHooks::controller().toggleMaximise)
                toggle();
    }

    //==========================================================================
    // Files dragged from the file manager. A list inside the window that takes the same kind of file
    // (the model / IR browser) gets the drop first and only adds it to the library.
    bool isInterestedInFileDrag (const juce::StringArray& paths) override
    {
        return FileLibrary::anythingToAdd (paths);
    }

    void fileDragEnter (const juce::StringArray&, int, int) override { setDropHighlight (true); }
    void fileDragExit (const juce::StringArray&) override            { setDropHighlight (false); }

    void filesDropped (const juce::StringArray& paths, int, int) override
    {
        setDropHighlight (false);

        juce::Array<juce::File> files;
        for (const auto& path : paths)
            files.add (juce::File (path));

        importAndShow (files);
    }

    /** Files dropped on the window go into the library, sorted by what they are, and the Library opens on
        them (highlighted). Nothing is loaded or added to the chain by itself: that is a choice for the Library. */
    void importAndShow (const juce::Array<juce::File>& files)
    {
        showPage (Page::library);
        library.addSortedChecked (files);
    }

    /** Opens the Settings page over the chain strip and the block page, or closes it again. */
    void toggleSettings()
    {
        if (blocks.getOverlayKind() == BlockEditor::Overlay::settings)
        {
            blocks.closeOverlay();
        }
        else
        {
            auto page = std::make_unique<SettingsPage> (processor);

            // the Done button lives inside the page: close it after the click has returned
            page->onClose = [safe = juce::Component::SafePointer<MainView> (this)]
            {
                juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->blocks.closeOverlay(); });
            };
            page->onRunSetup = [safe = juce::Component::SafePointer<MainView> (this)]
            {
                juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->showSetup(); });
            };
            blocks.showOverlay (std::move (page), BlockEditor::Overlay::settings);
        }
    }

    /** Opens the three setup steps (by itself on the first start of the standalone, or from Settings). */
    void showSetup()
    {
        auto setup = std::make_unique<SetupPage> (processor, [this] { return footer.inMeter.getPeakDb(); });
        setup->onClose = [safe = juce::Component::SafePointer<MainView> (this)]
        {
            juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->showPage (Page::rig); });
        };
        blocks.showOverlay (std::move (setup), BlockEditor::Overlay::setup);
    }

    /** Opens the pedal picker in place of the block page (the "+" button), or closes it again. */
    void togglePedalPicker()
    {
        if (blocks.getOverlayKind() == BlockEditor::Overlay::addPedal)
        {
            blocks.closeOverlay();
            return;
        }

        auto picker = std::make_unique<PedalPicker> (processor);
        picker->onPickBuiltIn = [safe = juce::Component::SafePointer<MainView> (this)] (int type)
        {
            if (safe != nullptr)
                safe->chain.addPedal (type);   // selects the new pedal, which closes the picker
        };
        picker->onPickFile = [safe = juce::Component::SafePointer<MainView> (this)] (const juce::File& file)
        {
            if (safe != nullptr)
                safe->chain.addNamPedal (file);
        };
        blocks.showOverlay (std::move (picker), BlockEditor::Overlay::addPedal);
    }

    /** Opens the tuner in place of the block page (the footer button), or closes it again. */
    void toggleTuner()
    {
        if (blocks.getOverlayKind() == BlockEditor::Overlay::tuner)
            blocks.closeOverlay();
        else
            blocks.showOverlay (std::make_unique<TunerView> (processor), BlockEditor::Overlay::tuner);
    }

    /** Opens the search over everything (Ctrl+K, the magnifier), or closes it again. */
    void togglePalette()
    {
        if (palette != nullptr)
        {
            palette.reset();
            return;
        }

        palette = std::make_unique<CommandPalette> (findableThings());
        palette->onClose = [this] (std::function<void()> run)
        {
            palette.reset();
            if (run)
                run();
        };
        addAndMakeVisible (*palette);
        palette->setBounds (getLocalBounds());
        palette->getSearchBox().grabKeyboardFocus();
    }

    /** Says what the update will do and starts it. */
    void askToUpdate()
    {
        const auto status = processor.updates->getStatus();
        if (! updateButton.isClickable())
            return;

        juce::String message = standalone ? "The app closes, installs the update and opens again. Your sound is kept. Windows asks for your permission."
                                          : "Your DAW stays open. The new version loads the next time you start it. Windows asks for your permission.";
        if (status.error.isNotEmpty())
            message = status.error + " You can try again.";

        auto dialog = std::make_unique<FormDialog> ("Update to " + status.version, message, "Update");
        dialog->onSubmit = [updates = processor.updates] (FormDialog&) mutable { updates->install(); return juce::Result::ok(); };
        FormDialog::show (std::move (dialog), this);
    }

    UpdateButton& getUpdateButton() { return updateButton; }

    CommandPalette* getPalette() { return palette.get(); }
    IconButton& getSearchButton() { return searchButton; }

    LibraryPage& getLibrary() { return library; }
    TabButton& getRigTab() { return rigTab; }
    TabButton& getLibraryTab() { return libraryTab; }

    /** Loads a model into the amp and switches the amp to NAM (the Library page's "Load to amp"). */
    void loadToAmp (const juce::File& file)
    {
        blocks.getAmpPage().modelSlot.loadFile (file);
    }

    /** Loads an impulse response into the cab. */
    void loadToCab (const juce::File& file)
    {
        blocks.getCabPage().irSlot.loadFile (file);
    }

    IconButton& getUndoButton() { return undoButton; }
    IconButton& getRedoButton() { return redoButton; }
    TabButton& getSlotButton (int slot) { return slot == 0 ? slotA : slotB; }
    MuteBanner& getMuteBanner() { return muteBanner; }
    DropoutButton& getDropoutButton() { return dropoutButton; }

    GearButton& getGearButton() { return gearButton; }
    WindowButton& getMinimiseButton() { return minimiseButton; }
    WindowButton& getMaximiseButton() { return maximiseButton; }
    WindowButton& getCloseButton() { return closeButton; }

    ChainBar& getChain() { return chain; }
    Footer& getFooter() { return footer; }
    BlockEditor& getBlocks() { return blocks; }

private:
    static constexpr int headerH = 56;
    static constexpr int chainH  = 160;
    static constexpr int footerH = Footer::height;
    static constexpr int margin  = 24;

    //==========================================================================
    void paintHeader (juce::Graphics& g, juce::Rectangle<float> r)
    {
        // product name in a gradient through the system colours
        const auto name = juce::String (juce::CharPointer_UTF8 ("t\xc4\xb1n\xc4\xb1"));   // "tını"
        const auto font = Theme::ui (23.0f, true, -0.02f);
        const auto nameArea = juce::Rectangle<float> ((float) margin + 2.0f, r.getY(), font.getStringWidthFloat (name) + 2.0f, r.getHeight());
        juce::ColourGradient grad (Theme::ampColour, nameArea.getX(), 0.0f, Theme::purple, nameArea.getRight(), 0.0f, false);
        grad.addColour (0.5, Theme::pink);
        g.setGradientFill (grad);
        g.setFont (font);
        g.drawText (name, nameArea, juce::Justification::centredLeft, false);

        // track of the page tabs (each tab paints its own pill on it)
        g.setColour (juce::Colour (0xff1c1c1e));
        for (const auto& tabs : { rigTab.getBounds().getUnion (libraryTab.getBounds()), slotA.getBounds().getUnion (slotB.getBounds()) })
            g.fillRoundedRectangle (tabs.toFloat().withSizeKeepingCentre ((float) tabs.getWidth(), 32.0f), 16.0f);
    }

    //==========================================================================
    void timerCallback() override
    {
        presetBar.refresh();
        footer.refresh();

        if (--updateTicks < 0)
        {
            updateTicks = 60 * 60;   // once a minute: is the last look a day old?
            processor.updates->checkIfDue();
        }
        updateButton.setStatus (processor.updates->getStatus());

        if (++historyTicks >= 6)   // ten times a second is plenty for undo
        {
            historyTicks = 0;
            processor.history.poll (juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown());
        }
        undoButton.setEnabled (processor.history.canUndo());
        redoButton.setEnabled (processor.history.canRedo());
        (processor.history.getActiveSlot() == 0 ? slotA : slotB).setToggleState (true, juce::dontSendNotification);

        startedMuted = startedMuted && processor.isOutputMuted();
        muteBanner.setVisible (startedMuted && blocks.getOverlayKind() != BlockEditor::Overlay::setup);

        if (standalone)
            watchAudioDevice();

        if (library.isVisible())
            library.refresh();

        if (page == Page::rig || blocks.getOverlayKind() != BlockEditor::Overlay::none)
        {
            chain.refresh();
            blocks.refresh();
        }

        if (maximiseButton.isVisible())
            if (auto& fitted = StandaloneHooks::controller().isMaximised)
                maximiseButton.setFitted (fitted());
    }

    /** Standalone: opens the setup on the first start and looks for dropouts twice a second. (The device manager is
        not there yet while the window is being built, so this is the timer's job.) */
    void watchAudioDevice()
    {
        auto& getManager = StandaloneHooks::controller().deviceManager;
        auto* manager = getManager ? getManager() : nullptr;
        if (manager == nullptr)
            return;

        if (! setupChecked)
        {
            setupChecked = true;
            if (! processor.isSetupDone())
                showSetup();
        }

        if (++deviceTicks < 30)
            return;
        deviceTicks = 0;

        // opening a device or changing the buffer makes a few dropouts of its own
        const auto setup = manager->getAudioDeviceSetup();
        const auto device = setup.outputDeviceName + "|" + juce::String (setup.bufferSize) + "|" + juce::String (setup.sampleRate);
        if (device != watchedDevice)
        {
            watchedDevice = device;
            settleTicks = 6;
        }
        if (settleTicks > 0)
        {
            --settleTicks;
            dropouts.reset();
        }
        else
        {
            dropouts.update (manager->getXRunCount(), juce::Time::getMillisecondCounterHiRes());
        }
        dropoutButton.setVisible (dropouts.isWarning());
    }

    //==========================================================================
    using juce::Component::keyPressed;
    using juce::Component::keyStateChanged;

    bool keyPressed (const juce::KeyPress& key, juce::Component*) override
    {
        // a held Space repeats: it must not flip the mute back and forth
        if (key.isKeyCode (juce::KeyPress::spaceKey))
        {
            if (spaceHeld)
                return true;
            spaceHeld = handleShortcut (key);
            return spaceHeld;
        }
        return handleShortcut (key);
    }

    bool keyStateChanged (bool, juce::Component*) override
    {
        spaceHeld = spaceHeld && juce::KeyPress::isKeyCurrentlyDown (juce::KeyPress::spaceKey);
        return false;
    }

    /** What the search finds: open blocks, do things, load presets, add pedals, load library files. */
    std::vector<CommandPalette::Item> findableThings()
    {
        std::vector<CommandPalette::Item> items;
        const auto grey = juce::Colour (0xff636366);
        const juce::String sep (juce::CharPointer_UTF8 (" \xc2\xb7 "));

        for (int block : chain.getStrip().getItemOrder())
        {
            const auto* tile = chain.tileOf (block);
            if (tile == nullptr)
                continue;
            items.push_back ({ tile->getTitle(), "Open block",
                               block == PedalCatalog::ampItem ? Icons::amp() : block == cabBlock ? Icons::cab() : Icons::pedal (PedalCatalog::pedalOf (block).name),
                               blockColour (block), [this, block] { showPage (Page::rig); chain.select (block); } });
        }

        auto action = [&] (const juce::String& title, const juce::String& key, Icons::Glyph icon, std::function<void()> run)
        {
            items.push_back ({ title, standalone && key.isNotEmpty() ? key : juce::String ("Action"), std::move (icon), grey, std::move (run) });
        };
        const bool muted = processor.isOutputMuted();
        action (muted ? "Unmute" : "Mute", "Space", Icons::speaker (! muted), [this] { processor.setOutputMuted (! processor.isOutputMuted()); });
        action ("Tuner", "T", Icons::pedal ("CHORUS"), [this] { if (blocks.getOverlayKind() != BlockEditor::Overlay::tuner) toggleTuner(); });
        action ("Add pedal", {}, Icons::plus(), [this] { showPage (Page::rig); togglePedalPicker(); });
        if (presetBar.getSaveButton().isVisible())
            action ("Save preset", "Ctrl+S", Icons::folder(), [this] { presetBar.showSaveDialog(); });
        if (processor.history.canUndo())
            action ("Undo", "Ctrl+Z", Icons::undo (false), [this] { processor.history.undo(); });
        if (processor.history.canRedo())
            action ("Redo", "Ctrl+Y", Icons::undo (true), [this] { processor.history.redo(); });
        action ("Settings", {}, Icons::gear(), [this] { if (blocks.getOverlayKind() != BlockEditor::Overlay::settings) toggleSettings(); });
        action ("Library", {}, Icons::other(), [this] { showPage (Page::library); });

        for (int index : processor.presets.listOrder())
        {
            const auto name = processor.presets.get (index).name;
            items.push_back ({ name, "Preset", Icons::pedal ("NAM PEDAL"), Theme::accent, [this, name]
            {
                if (const int i = processor.presets.indexOf (name); i >= 0)
                    presetBar.select (i);
            } });
        }

        for (int type = 0; type < PedalCatalog::count; ++type)
        {
            const auto& pedal = PedalCatalog::all()[(size_t) type];
            if (! pedal.fromLibrary && ChainStrip::firstFreeCopy (processor.apvts, type) >= 0)
                items.push_back ({ Theme::titleCase (pedal.name), "Add pedal", Icons::pedal (pedal.name), Theme::categoryColour (pedal.category),
                                   [this, type] { showPage (Page::rig); chain.addPedal (type); } });
        }

        auto files = [&] (FileLibrary::Kind kind, const juce::String& what, const Icons::Glyph& icon, juce::Colour colour,
                          std::function<void (const juce::File&)> use)
        {
            const auto root = FileLibrary::libraryFolder (kind);
            for (const auto& file : FileLibrary::listTree (root, FileLibrary::wildcardFor (kind)))
            {
                const auto pack = file.getParentDirectory();
                items.push_back ({ file.getFileNameWithoutExtension(), pack == root ? what : what + sep + pack.getFileName(), icon, colour,
                                   [this, use, file] { showPage (Page::rig); use (file); }, true });
            }
        };
        files (FileLibrary::Kind::amps, "Amp model", Icons::amp(), Theme::ampColour,
               [this] (const juce::File& file) { loadToAmp (file); chain.select (PedalCatalog::ampItem); });
        files (FileLibrary::Kind::pedals, "Add NAM pedal", Icons::pedal ("NAM PEDAL"), Theme::green,
               [this] (const juce::File& file) { chain.addNamPedal (file); });
        files (FileLibrary::Kind::cabs, "Cabinet", Icons::cab(), Theme::cabColour,
               [this] (const juce::File& file) { loadToCab (file); chain.select (cabBlock); });
        return items;
    }

    void setShortcutTooltip (juce::Button& button, const juce::String& text, const juce::String& key)
    {
        button.setTooltip (standalone ? text + " (" + key + ")" : text);
    }

    //==========================================================================
    TiniAudioProcessor& processor;
    NeuralLookAndFeel laf;
    const bool standalone = StandaloneHooks::controller().available();

    PresetBar presetBar;
    ChainBar chain;
    BlockEditor blocks;
    LibraryPage library;
    Footer footer;

    Page page = Page::rig;
    TabButton rigTab { "Rig", 7000 }, libraryTab { "Library", 7000 };

    IconButton undoButton { "undo", Icons::undo (false), {} }, redoButton { "redo", Icons::undo (true), {} },
               searchButton { "search", Icons::search(), {} };
    TabButton slotA { "A", 7001 }, slotB { "B", 7001 };
    UpdateButton updateButton;
    int historyTicks = 0, updateTicks = 60 * 3;   // the first look comes a little after the start

    MuteBanner muteBanner;
    bool startedMuted = false, spaceHeld = false;
    DropoutButton dropoutButton;
    DropoutWatch dropouts;
    juce::String watchedDevice;
    int deviceTicks = 0, settleTicks = 0;
    bool setupChecked = false, setupOpen = false;
    juce::Component::SafePointer<juce::Component> keySource;

    std::unique_ptr<CommandPalette> palette;

    GearButton gearButton;
    WindowButton minimiseButton { WindowButton::Kind::minimise },
                 maximiseButton { WindowButton::Kind::maximise },
                 closeButton    { WindowButton::Kind::close };
    juce::TooltipWindow tooltips { this, 600 };
    juce::ComponentDragger dragger;
    bool dragging = false;
    bool dropHighlight = false;

    /** Which page shows: the Library covers the chain strip and the block page, unless something is open
        over them (Settings and the tuner use the block area; Settings also takes the chain strip's place). */
    void updatePages()
    {
        const bool overlayOpen = blocks.getOverlayKind() != BlockEditor::Overlay::none
                              && blocks.getOverlayKind() != BlockEditor::Overlay::addPedal;
        const bool settingsOpen = blocks.getOverlayKind() == BlockEditor::Overlay::settings
                               || blocks.getOverlayKind() == BlockEditor::Overlay::setup;
        const bool libraryShown = page == Page::library && ! overlayOpen;

        library.setVisible (libraryShown);
        blocks.setVisible (! libraryShown);
        chain.setVisible (page == Page::rig && ! settingsOpen);
    }

    void setDropHighlight (bool on)
    {
        if (dropHighlight != on)
        {
            dropHighlight = on;
            repaint();
        }
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainView)
};
