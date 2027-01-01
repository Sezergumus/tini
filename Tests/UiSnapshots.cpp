// Renders the editor to PNG files without opening a window, so the UI can be checked
// (and reviewed in pull requests) on a machine without touching the desktop.
//
//   TiniTests --snapshots <output-dir>
#include "../Source/PluginProcessor.h"
#include "../Source/UI/MainView.h"

namespace
{
    void setParam (TiniAudioProcessor& p, const juce::String& id, float plainValue)
    {
        auto* param = p.apvts.getParameter (id);
        param->setValueNotifyingHost (param->convertTo0to1 (plainValue));
    }

    void feedSine (TiniAudioProcessor& p)
    {
        juce::MidiBuffer midi;
        for (int block = 0; block < 4; ++block)
        {
            juce::AudioBuffer<float> buf (2, 512);
            for (int i = 0; i < 512; ++i)
            {
                const float v = 0.25f * std::sin (juce::MathConstants<float>::twoPi * 196.0f * (float) (block * 512 + i) / 48000.0f);
                buf.setSample (0, i, v);
                buf.setSample (1, i, v);
            }
            p.processBlock (buf, midi);
        }
    }

    void save (juce::AudioProcessorEditor& editor, const juce::File& file)
    {
        auto image = editor.createComponentSnapshot (editor.getLocalBounds(), true, 1.0f);
        file.deleteFile();
        juce::FileOutputStream out (file);
        juce::PNGImageFormat().writeImageToStream (image, out);
        std::printf ("wrote %s\n", file.getFullPathName().toRawUTF8());
    }

    juce::Component* findIf (juce::Component& parent, const std::function<bool (juce::Component&)>& test)
    {
        for (auto* child : parent.getChildren())
        {
            if (test (*child))
                return child;
            if (auto* found = findIf (*child, test))
                return found;
        }
        return nullptr;
    }

    template <typename T>
    T* findFirst (juce::Component& parent)
    {
        return dynamic_cast<T*> (findIf (parent, [] (juce::Component& c) { return dynamic_cast<T*> (&c) != nullptr; }));
    }

    void report (bool ok, const juce::String& what)
    {
        std::printf ("[%s] %s\n", ok ? " OK " : "FAIL", what.toRawUTF8());
    }

    juce::String orderToString (const PedalCatalog::ChainOrder& order)
    {
        juce::StringArray parts;
        for (int id : order)
            parts.add (PedalCatalog::isAmp (id) ? juce::String ("AMP") : PedalCatalog::isCab (id) ? juce::String ("CAB") : PedalCatalog::displayName (id));
        return parts.joinIntoString (" > ");
    }
}

/** The block menu, the gate / delay / cab graphs, the guide of an empty NAM slot and the first-run setup. Has a
    processor and an empty library of its own. */
static void checkGraphsAndGuides (const juce::File& dir)
{
    FileLibrary::rootOverride() = dir.getChildFile ("empty_library_tmp");
    FileLibrary::rootOverride().deleteRecursively();

    TiniAudioProcessor p;
    p.presets.setUserFolder (dir.getChildFile ("no_presets_tmp"));
    p.setRateAndBufferSizeDetails (48000.0, 512);
    p.prepareToPlay (48000.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
    auto* view = findFirst<MainView> (*editor);
    auto wait = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };
    auto get = [&] (const juce::String& id) { return p.apvts.getRawParameterValue (id)->load(); };
    auto shot = [&] (const char* name) { save (*editor, dir.getChildFile (name)); };

    wait (200);
    auto& bar = view->getChain();
    auto& blocks = view->getBlocks();
    auto& presetBar = *findFirst<PresetBar> (*editor);
    constexpr int gate = 0, comp = 1, od = 3, delay = 5;

    report (! presetBar.getSaveButton().isVisible(), "a fresh start offers nothing to save");

    // block menu
    bar.select (od);
    bar.perform (od, BlockAction::toggle);
    wait (100);
    report (get ("OD_ON") < 0.5f, "Bypass in the menu turns the pedal off");
    report (presetBar.getSaveButton().isVisible(), "...and now there is something to save");
    shot ("new_bypassed_selected.png");
    bar.perform (od, BlockAction::toggle);

    setParam (p, "OD_GAIN", 8.0f);
    bar.perform (od, BlockAction::duplicate);
    const int od2 = PedalCatalog::makeItem (od, 1);
    auto order = bar.getStrip().getItemOrder();
    report (order == std::vector<int> ({ comp, od, od2, PedalCatalog::ampItem, cabBlock }) && bar.getSelected() == od2
                && std::abs (get ("OD_GAIN_2") - 8.0f) < 0.01f, "Duplicate puts a copy with the same settings right after the pedal");
    bar.perform (od2, BlockAction::moveRight);
    bar.perform (od2, BlockAction::moveRight);
    order = bar.getStrip().getItemOrder();
    report (order.back() == od2 && ! bar.canPerform (od2, BlockAction::moveRight), "Move right swaps with the next block and stops at the end");
    bar.perform (od2, BlockAction::resetKnobs);
    report (std::abs (get ("OD_GAIN_2") - 3.0f) < 0.01f && std::abs (get ("OD_GAIN") - 8.0f) < 0.01f, "Reset knobs only touches its own copy");
    bar.perform (od2, BlockAction::remove);
    bar.perform (od, BlockAction::remove);
    bar.perform (comp, BlockAction::remove);
    report (bar.getStrip().getItemOrder() == std::vector<int> ({ PedalCatalog::ampItem, cabBlock }) && bar.getSelected() == PedalCatalog::ampItem,
            "every pedal can be removed, the first compressor and overdrive too");
    shot ("new_chain_empty.png");
    report (! bar.canPerform (PedalCatalog::ampItem, BlockAction::remove) && ! bar.canPerform (cabBlock, BlockAction::remove),
            "the amp and the cab cannot be removed");
    bar.perform (cabBlock, BlockAction::moveLeft);
    report (bar.getStrip().getItemOrder() == std::vector<int> ({ cabBlock, PedalCatalog::ampItem }), "the cab moves on its own, even in front of the amp");
    bar.perform (cabBlock, BlockAction::moveRight);
    bar.showMenu (PedalCatalog::ampItem);
    report (juce::PopupMenu::dismissAllActiveMenus(), "the menu of a block opens");   // (at once: without the focus it closes by itself)
    wait (100);
    // gate: bursts of a note over a little noise
    bar.addPedal (gate);
    setParam (p, "GATE_THRESH", -45.0f);
    juce::Random random (1);
    juce::MidiBuffer midi;
    for (int i = 0; i < 260; ++i)
    {
        juce::AudioBuffer<float> buf (2, 512);
        const float note = 0.4f * std::exp (-(float) (i % 60) * 0.14f);
        for (int s = 0; s < 512; ++s)
        {
            const float v = note * std::sin ((float) s * 0.05f) + 0.0008f * (random.nextFloat() * 2.0f - 1.0f);
            buf.setSample (0, s, v);
            buf.setSample (1, s, v);
        }
        p.processBlock (buf, midi);
        wait (10);
    }
    auto* page = blocks.getPedalPage();
    auto* gateView = page != nullptr ? page->getGateView() : nullptr;
    report (gateView != nullptr, "the gate page shows the signal");
    shot ("new_gate.png");
    if (gateView != nullptr)
    {
        const auto source = juce::Desktop::getInstance().getMainMouseSource();
        const auto now = juce::Time::getCurrentTime();
        const juce::Point<float> to (100.0f, gateView->yOf (-30.0f));
        const juce::MouseEvent e (source, to, juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, gateView, gateView, now, to, now, 1, true);
        gateView->mouseDown (e);
        gateView->mouseUp (e);
        wait (50);
        report (std::abs (get ("GATE_THRESH") + 30.0f) < 1.5f && std::abs (gateView->getThreshold() + 30.0f) < 1.5f, "dragging the line sets the threshold");
    }

    // delay: tap, notes, the Time knob
    bar.addPedal (delay);
    wait (100);
    page = blocks.getPedalPage();
    shot ("new_delay_free.png");
    for (double ms : { 1000.0, 1500.0, 2000.0, 2500.0 })
        page->tap (ms);
    report (std::abs (p.getTempo() - 120.0f) < 0.5f && page->currentNote() == 1 && std::abs (p.getDelayTimeMs (delay) - 500.0f) < 1.0f,
            "tapping sets the tempo and puts the delay on quarter notes");
    page->getNoteButton (2)->triggerClick();
    wait (100);
    report (std::abs (p.getDelayTimeMs (delay) - 375.0f) < 1.0f && std::abs (page->getKnob (0)->slider.getValue() - 375.0) < 1.0,
            "a dotted eighth at 120 BPM is 375 ms, and the Time knob shows it");
    shot ("new_delay_note.png");
    page->setNote (0);
    wait (50);
    report (std::abs (get ("DELAY_TIME") - 375.0f) < 1.0f && std::abs (p.getDelayTimeMs (delay) - 375.0f) < 1.0f, "going back to Free keeps the time");
    page->setNote (1);
    wait (50);
    page->getKnob (0)->slider.onDragStart();
    page->getKnob (0)->slider.setValue (700.0, juce::sendNotificationSync);
    page->getKnob (0)->slider.onDragEnd();
    wait (50);
    report (page->currentNote() == 0 && std::abs (p.getDelayTimeMs (delay) - 700.0f) < 1.0f, "turning the Time knob takes the delay off the tempo");

    // compressor: what it takes away; reverb: how long it rings
    constexpr int reverb = 6;
    bar.addPedal (comp);
    setParam (p, "COMP_ON", 1.0f);
    setParam (p, "COMP_SUST", 60.0f);
    for (int i = 0; i < 260; ++i)
    {
        juce::AudioBuffer<float> buf (2, 512);
        for (int s = 0; s < 512; ++s)
            for (int ch = 0; ch < 2; ++ch)
                buf.setSample (ch, s, 0.5f * std::exp (-(float) (i % 60) * 0.07f) * std::sin ((float) s * 0.05f));
        p.processBlock (buf, midi);
        wait (10);
    }
    page = blocks.getPedalPage();
    auto* compView = page != nullptr ? page->getCompView() : nullptr;
    report (compView != nullptr && compView->getReduction() > 1.0f, "the compressor page shows how much it takes away");
    shot ("new_comp.png");
    if (compView != nullptr)
    {
        const auto source = juce::Desktop::getInstance().getMainMouseSource();
        const auto now = juce::Time::getCurrentTime();
        const juce::Point<float> to (100.0f, compView->yOf (-30.0f));
        const juce::MouseEvent e (source, to, juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, compView, compView, now, to, now, 1, true);
        compView->mouseDown (e);
        compView->mouseUp (e);
        wait (50);
        report (std::abs (get ("COMP_SUST") - 75.0f) < 1.5f, "dragging the line to -30 dB sets Sustain to 75");
    }
    bar.addPedal (reverb);
    wait (100);
    page = blocks.getPedalPage();
    auto* tail = page != nullptr ? page->getTailView() : nullptr;
    report (tail != nullptr && tail->getHighs() < tail->getTail() && tail->getTail() > 1.0f && tail->getTail() < 1.5f, "the reverb page shows its tail, the highs shorter");
    shot ("new_reverb.png");
    setParam (p, "REVERB_SIZE", 100.0f);
    setParam (p, "REVERB_MIX", 60.0f);
    wait (100);
    shot ("new_reverb_long.png");

    // two pages side by side: a pinned one stays while others open
    {
        bar.select (comp);
        bar.perform (comp, BlockAction::pin);
        wait (100);
        report (bar.getPinned() == comp && blocks.openBlocks() == std::vector<int> ({ comp, reverb }), "pinning a page brings the last one beside it, in the order of the chain");
        report (bar.tileOf (comp)->isPinned() && blocks.pageOf (comp)->isVisible() && blocks.pageOf (comp)->getRight() < blocks.pageOf (reverb)->getX(), "...the tile is marked and the pages do not overlap");
        shot ("new_two_pedals.png");
        bar.select (delay);
        wait (100);
        shot ("new_two_delay.png");
        bar.select (comp);
        report (bar.getSelected() == delay && blocks.openBlocks().size() == 2, "a click on the pinned block keeps both");
        bar.select (PedalCatalog::ampItem);
        blocks.getPin (1).onClick();   // the amp comes after the compressor
        wait (100);
        report (bar.getPinned() == PedalCatalog::ampItem && bar.getSelected() == comp, "the pin of the other page swaps the roles");
        bar.select (cabBlock);
        wait (100);
        report (blocks.openBlocks() == std::vector<int> ({ PedalCatalog::ampItem, cabBlock }), "the amp and the cab fit side by side");
        shot ("new_two_amp_cab.png");
        bar.perform (cabBlock, BlockAction::moveLeft);
        wait (100);
        report (blocks.getCabPage().getX() < blocks.getAmpPage().getX(), "...and change places with their blocks");
        bar.perform (cabBlock, BlockAction::moveRight);
        bar.select (gate);
        bar.perform (gate, BlockAction::pin);
        bar.perform (gate, BlockAction::remove);
        wait (100);
        report (bar.getPinned() == -1 && blocks.openBlocks().size() == 1, "a pinned pedal that leaves the chain closes its page");
        bar.addPedal (gate);

        // a bigger window: some of it makes things larger, some makes room
        editor->setSize (1920, 1040);
        bar.select (PedalCatalog::ampItem);
        bar.perform (PedalCatalog::ampItem, BlockAction::pin);
        bar.select (delay);
        wait (150);
        report (view->getWidth() > 1300 && view->getHeight() >= 700 && view->getTransform().getScaleFactor() > 1.25f, "a full screen gives the pages more room");
        shot ("new_window_full.png");
        bar.perform (PedalCatalog::ampItem, BlockAction::pin);
        editor->setSize (1120, 900);
        wait (100);
        report (view->getHeight() == 900, "a tall window is used to its height");
        shot ("new_window_tall.png");
        editor->setSize (1120, 700);
        wait (100);
    }

    // Ctrl+K: everything by name
    {
        view->togglePalette();
        wait (100);
        auto* palette = view->getPalette();
        report (palette != nullptr && palette->getNumMatches() > 15, "the search opens with blocks, actions and presets");
        shot ("new_palette.png");
        auto type = [&] (const char* text) { palette->getSearchBox().setText (text); wait (40); };   // (the change is reported a moment later)
        type ("rev");
        report (palette->getNumMatches() >= 2 && palette->getMatch (0).title == "Reverb" && palette->getMatch (0).kind == "Open block", "a block in the chain comes before adding another");
        shot ("new_palette_typed.png");
        palette->keyPressed (juce::KeyPress (juce::KeyPress::downKey), nullptr);
        report (palette->getSelectedRow() == 1, "the arrow keys move through the list");
        type ("no such thing");
        report (palette->getNumMatches() == 0, "nothing fits nonsense");
        shot ("new_palette_none.png");
        type ("noise open");
        palette->choose (palette->getSelectedRow());
        wait (100);
        report (view->getPalette() == nullptr && bar.getSelected() == gate, "Enter opens the block and closes the search");
        view->togglePalette();
        view->getPalette()->close();
        wait (50);
        report (view->getPalette() == nullptr, "Esc closes it");
    }
    bar.perform (reverb, BlockAction::remove);
    bar.perform (comp, BlockAction::remove);

    // knobs: fine dragging, the menu, the mark of the preset's value
    {
        p.loadPreset (p.presets.indexOf ("Warm Crunch"));
        bar.select (PedalCatalog::ampItem);
        wait (150);
        auto& drive = blocks.getAmpPage().getDriveKnob();
        auto& slider = drive.slider;
        const auto source = juce::Desktop::getInstance().getMainMouseSource();
        const auto now = juce::Time::getCurrentTime();
        auto dragUp = [&] (float pixels, bool shift)
        {
            const juce::ModifierKeys mods (juce::ModifierKeys::leftButtonModifier | (shift ? juce::ModifierKeys::shiftModifier : 0));
            const juce::Point<float> from (40.0f, 40.0f);
            auto event = [&] (float up) { const auto at = from.translated (0.0f, -up); return juce::MouseEvent (source, at, mods, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &slider, &slider, now, from, now, 1, up > 0.0f); };
            const double before = slider.getValue();
            slider.mouseDown (event (0.0f));
            for (float up = 5.0f; up <= pixels; up += 5.0f)
                slider.mouseDrag (event (up));
            slider.mouseUp (event (pixels));
            return slider.getValue() - before;
        };
        report (std::abs ((float) drive.slider.getProperties()["saved"] - (float) slider.valueToProportionOfLength (42.0)) < 0.001f, "the knob knows the value of its preset");
        const double coarse = dragUp (60.0f, false);
        drive.perform (KnobAction::backToSaved);
        report (std::abs (get ("DRIVE") - 42.0f) < 0.01f, "Back to saved value");
        const double fine = dragUp (60.0f, true);
        report (coarse > 5.0 && std::abs (fine * 10.0 - coarse) < coarse * 0.1, "Shift turns a knob ten times finer (" + juce::String (coarse, 2) + " / " + juce::String (fine, 2) + ")");
        drive.perform (KnobAction::resetToDefault);
        report (std::abs (get ("DRIVE") - 50.0f) < 0.01f, "Reset to default");
        drive.perform (KnobAction::copy);
        setParam (p, "DRIVE", 80.0f);
        wait (50);
        drive.perform (KnobAction::paste);
        report (std::abs (get ("DRIVE") - 50.0f) < 0.01f, "Copy and paste a value");
        setParam (p, "DRIVE", 75.0f);
        setParam (p, "MID", 2.0f);
        wait (100);
        for (int i = 0; i < 12; ++i)
        {
            feedSine (p);   // 196 Hz
            wait (20);
        }
        shot ("new_amp_knobs.png");
        auto& tone = blocks.getAmpPage().getToneCurve();
        {
            int loudest = 0;
            for (int i = 1; i < SpectrumLine::numPoints; ++i)
                if (tone.getSpectrum().at (i) > tone.getSpectrum().at (loudest))
                    loudest = i;
            report (std::abs (SpectrumLine::pointHz (loudest) / 196.0f - 1.0f) < 0.08f, "the spectrum peaks at the note that plays (" + juce::String (SpectrumLine::pointHz (loudest), 0) + " Hz)");

            const auto from = tone.handleCentre (1);
            const auto to = from.withY ((float) tone.getHeight() * 0.25f);   // half way to the top: +9 dB
            auto event = [&] (juce::Point<float> at) { return juce::MouseEvent (source, at, juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &tone, &tone, now, from, now, 1, true); };
            tone.mouseDown (event (from));
            tone.mouseDrag (event (to));
            tone.mouseUp (event (to));
            wait (50);
            report (std::abs (get ("MID") - 8.0f) < 0.05f, "dragging the middle point sets Mid (" + juce::String (get ("MID"), 2) + ")");
            report (std::abs (tone.levelAt (1000.0f) - 9.0f) < 0.6f, "...and the curve goes through it");
            shot ("new_tone_drag.png");
        }
        bar.select (cabBlock);
        report (! p.ampSpectrum.isActive(), "the spectrum rests while the Amp page is closed");
        bar.select (PedalCatalog::ampItem);
        slider.onMenu();
        report (juce::PopupMenu::dismissAllActiveMenus(), "a right click opens the knob's menu");
        wait (100);
    }

    // cab curve
    bar.select (cabBlock);
    setParam (p, "CAB_LOWCUT", 90.0f);
    setParam (p, "CAB_HIGHCUT", 7500.0f);
    wait (100);
    auto& curve = blocks.getCabPage().getCurve();
    shot ("new_cab.png");
    {
        const auto source = juce::Desktop::getInstance().getMainMouseSource();
        const auto now = juce::Time::getCurrentTime();
        const auto from = curve.handleCentre (1);
        const auto to = from.withX ((float) curve.getWidth() * CabResponse::unitOf (5000.0f));
        auto event = [&] (juce::Point<float> at) { return juce::MouseEvent (source, at, juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &curve, &curve, now, from, now, 1, true); };
        curve.mouseDown (event (from));
        curve.mouseDrag (event (to));
        curve.mouseUp (event (to));
        wait (50);
        report (std::abs (get ("CAB_HIGHCUT") - 5000.0f) < 60.0f, "dragging the right point sets the high cut (" + juce::String (get ("CAB_HIGHCUT")) + ")");
        report (std::abs (get ("CAB_LOWCUT") - 90.0f) < 1.0f, "...and leaves the low cut alone");
    }

    // empty NAM slot, broken file, then a good one
    auto& amp = blocks.getAmpPage();
    bar.select (PedalCatalog::ampItem);
    amp.namButton.triggerClick();
    wait (150);
    report (amp.guide.isVisible() && ! amp.modelSlot.isVisible() && ! amp.browser.isVisible() && ! amp.getInputKnob().isVisible(),
            "NAM without a model shows what to do instead of knobs, and no empty list");
    shot ("new_nam_empty.png");

    const auto models = juce::File (__FILE__).getParentDirectory().getChildFile ("models");
    const auto broken = dir.getChildFile ("Broken Amp.nam");
    broken.replaceWithText ("{ \"half a file");
    amp.guide.filesDropped ({ broken.getFullPathName() }, 0, 0);
    wait (600);
    report (amp.guide.isVisible() && amp.guide.isShowingError() && ! amp.guide.getBody().contains ("parse"), "a broken file is explained in plain words");
    shot ("new_nam_broken.png");
    amp.guide.getSideButton().triggerClick();
    wait (100);
    shot ("new_nam_broken_details.png");
    broken.deleteFile();

    amp.guide.filesDropped ({ models.getChildFile ("test_wavenet.nam").getFullPathName() }, 0, 0);
    wait (1000);
    report (! amp.guide.isVisible() && amp.modelSlot.isVisible() && amp.getInputKnob().isVisible() && p.nam.hasModel(), "a good file brings the knobs back");
    shot ("new_nam_loaded.png");
    p.unloadNamModel();
    wait (150);
    report (amp.guide.isVisible() && amp.browser.isVisible(), "with files in the library the list stays next to the guide");
    shot ("new_nam_empty_with_list.png");

    // first-run setup
    p.setOutputMuted (true);
    view->showSetup();
    wait (100);
    auto* setup = dynamic_cast<SetupPage*> (blocks.getOverlay());
    report (setup != nullptr && ! bar.isVisible(), "the setup covers the chain");
    if (setup != nullptr)
    {
        setup->getNextButton().triggerClick();
        wait (100);
        feedSine (p);
        wait (150);
        report (setup->getStep() == SetupPage::level, "step two is the level");
        shot ("new_setup_level.png");
        setup->getNextButton().triggerClick();
        wait (100);
        shot ("new_setup_sound.png");
        setup->getNextButton().triggerClick();
        wait (200);
        report (! p.isOutputMuted() && p.isSetupDone() && blocks.getOverlayKind() == BlockEditor::Overlay::none, "the last step turns the sound on and ends the setup");
    }
    report (SetupPage::judge (-60.0f).startsWith ("No signal") && SetupPage::judge (-30.0f).startsWith ("Too quiet")
                && SetupPage::judge (-10.0f).startsWith ("Good") && SetupPage::judge (-1.0f).startsWith ("Too loud"), "the level is judged in words");

    view->getDropoutButton().setVisible (true);
    view->getMuteBanner().setVisible (true);
    {
        auto& drop = view->getDropoutButton();
        auto& footer = view->getFooter();
        report (drop.getX() > footer.getX() + footer.inMeter.getRight() && drop.getRight() < footer.getX() + footer.getTunerButton().getX(),
                "the dropout warning fits between the In meter and the tuner button");
        report (view->getMuteBanner().getX() > footer.getX() + footer.getTunerButton().getRight(), "...and the mute note right of it");
    }

    editor.reset();
    FileLibrary::rootOverride().deleteRecursively();
}

void renderUiSnapshots (const juce::File& dir, const juce::String& part)
{
    dir.createDirectory();
    FileLibrary::useTrash() = false;
    if (part.isEmpty() || part == "graphs")
        checkGraphsAndGuides (dir);
    if (part == "graphs")
        return;

    // the library lives in a temporary folder, never in the user's real Documents/tini
    FileLibrary::rootOverride() = dir.getChildFile ("tini_library_tmp");
    FileLibrary::rootOverride().deleteRecursively();
    FileLibrary::useTrash() = false;

    // one part of the rest alone ("chain", "sound", "library", "pages"), so they can run side by side
    auto wanted = [&part] (const char* name) { return part.isEmpty() || part == "rig" || part == name; };

    TiniAudioProcessor p;
    const auto presetFolder = dir.getChildFile ("presets_tmp");   // never touch the user's real presets
    presetFolder.deleteRecursively();
    p.presets.setUserFolder (presetFolder);
    p.setRateAndBufferSizeDetails (48000.0, 512);
    p.prepareToPlay (48000.0, 512);

    std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());

    // The editor refreshes itself from a timer, so give the message loop time to run.
    auto settle = [&]
    {
        feedSine (p);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (250);
    };

    settle();
    save (*editor, dir.getChildFile ("ui_default.png"));

    for (auto id : { "GATE", "BOOST", "CHORUS", "DELAY", "REVERB" })
        setParam (p, juce::String (id) + "_ADDED", 1.0f);
    setParam (p, "DELAY_ON", 0.0f);
    settle();
    save (*editor, dir.getChildFile ("ui_all_pedals.png"));

    for (auto id : { "GATE", "BOOST", "CHORUS" })
        setParam (p, juce::String (id) + "_ADDED", 0.0f);
    settle();
    save (*editor, dir.getChildFile ("ui_post_amp_only.png"));

    // Interaction: "Remove" in a block's menu must take it out of the chain.
    for (auto id : { "GATE", "BOOST" })
        setParam (p, juce::String (id) + "_ADDED", 1.0f);
    settle();

    auto* firstBar = findFirst<ChainBar> (*editor);
    report (firstBar != nullptr && firstBar->canPerform (0, BlockAction::remove), "an added pedal can be removed");

    if (! wanted ("chain"))
    {
    }
    else if (firstBar != nullptr)
    {
        const bool gateBefore = p.apvts.getRawParameterValue ("GATE_ADDED")->load() > 0.5f;
        firstBar->perform (0, BlockAction::remove);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (250);

        const bool gateAfter = p.apvts.getRawParameterValue ("GATE_ADDED")->load() > 0.5f;
        std::printf ("[%s] Remove takes the pedal out of the chain (gate: %d -> %d)\n",
                     (gateBefore && ! gateAfter) ? " OK " : "FAIL", (int) gateBefore, (int) gateAfter);
        save (*editor, dir.getChildFile ("ui_after_remove.png"));
    }


    //==========================================================================
    // Pedal picker: open it, look at it, pick a card.
    auto settleLoop = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };

    for (auto id : { "GATE", "BOOST", "CHORUS", "DELAY", "REVERB" })
        setParam (p, juce::String (id) + "_ADDED", 0.0f);
    settle();

    auto* addButton = findFirst<AddButton> (*editor);
    auto* view0 = findFirst<MainView> (*editor);
    report (addButton != nullptr, "the chain bar has a + button");

    if (! wanted ("chain"))
    {
    }
    else if (addButton != nullptr)
    {
        addButton->triggerClick();
        settleLoop (300);
        save (*editor, dir.getChildFile ("ui_add_menu.png"));
        report (findFirst<PedalPicker> (*editor) != nullptr, "the + button opens the pedal picker in the block area");
        report (findFirst<juce::CallOutBox> (*editor) == nullptr, "...not a popover");
        report (addButton->getToggleState(), "...and the + button stays lit while it is open");

        addButton->triggerClick();
        settleLoop (300);
        report (findFirst<PedalPicker> (*editor) == nullptr && ! addButton->getToggleState(), "a second click on + closes the picker");

        // open it again with two pedals already in the chain
        setParam (p, "GATE_ADDED", 1.0f);
        setParam (p, "BOOST_ADDED", 1.0f);
        settle();

        addButton->triggerClick();
        settleLoop (300);
        save (*editor, dir.getChildFile ("ui_add_menu_partial.png"));

        auto* menu = findFirst<PedalPicker> (*editor);
        auto* gateRow = menu != nullptr ? menu->findRow ("GATE_ADDED") : nullptr;
        auto* delayRow = menu != nullptr ? menu->findRow ("DELAY_ADDED") : nullptr;
        report (gateRow != nullptr && gateRow->isEnabled() && gateRow->getCopiesUsed() == 1,
                "a pedal that is already in the chain can still be picked (it counts one copy in use)");
        report (delayRow != nullptr && delayRow->isEnabled() && delayRow->getCopiesUsed() == 0, "a pedal that is available can be picked");

        if (delayRow != nullptr)
        {
            delayRow->triggerClick();
            settleLoop (400);
            report (p.apvts.getRawParameterValue ("DELAY_ADDED")->load() > 0.5f, "picking DELAY in the picker adds it to the chain");
            report (findFirst<PedalPicker> (*editor) == nullptr, "the picker closes after picking");
            report (view0 != nullptr && view0->getBlocks().getShownBlock() == PedalCatalog::makeItem (5, 0), "...and the new pedal's page opens");
        }

        // a second gate: picking GATE again adds copy 2 with its own parameters
        addButton->triggerClick();
        settleLoop (300);
        if (auto* again = findFirst<PedalPicker> (*editor))
            if (auto* row = again->findRow ("GATE_ADDED"))
                row->triggerClick();
        settleLoop (400);

        report (p.apvts.getRawParameterValue ("GATE_ADDED_2")->load() > 0.5f, "picking GATE twice adds a second gate");

        int gateViews = 0;
        if (auto* panel = findFirst<ChainBar> (*editor))
            for (auto* v : panel->getStrip().pedals)
                gateViews += PedalCatalog::typeOf (v->getItem()) == 0 ? 1 : 0;
        report (gateViews == 2, "both gates are shown in the chain");
        save (*editor, dir.getChildFile ("ui_two_gates.png"));

        setParam (p, "GATE_ADDED_2", 0.0f);
        settle();
    }

    //==========================================================================
    // Drag to reorder.
    for (auto id : { "GATE", "BOOST", "CHORUS", "DELAY", "REVERB" })
        setParam (p, juce::String (id) + "_ADDED", 1.0f);
    p.setChainOrder (PedalCatalog::defaultOrder());
    settle();
    settleLoop (300);

    if (! wanted ("chain"))
    {
    }
    else if (auto* panel = findFirst<ChainBar> (*editor); panel != nullptr)
    {
        auto& strip = panel->getStrip();

        auto pedalOf = [&] (int id) -> BlockTile*
        {
            for (auto* v : strip.pedals)
                if (v->getItem() == id)
                    return v;
            return nullptr;
        };
        auto* ampNode = &strip.getAmpTile();

        // the NAM pedal is not in the chain at first: it is parked right before the amp
        constexpr int gate = 0, comp = 1, boost = 2, od = 3, chorus = 4, delay = 5, reverb = 6, capture = 7, amp = PedalCatalog::ampItem, cab = cabBlock;
        auto order = [&] { return p.getChainOrder(); };
        auto sameAs = [&] (std::initializer_list<int> expected)
        {
            return std::equal (expected.begin(), expected.end(), order().begin());
        };
        auto drag = [&] (juce::Component& c, int toX, int step = 20)
        {
            const auto start = c.getBounds().getCentre();
            strip.startDrag (c, start);
            for (int x = start.x; x != toX; x += (toX > x ? juce::jmin (step, toX - x) : -juce::jmin (step, x - toX)))
                strip.dragTo ({ x, start.y });
            strip.dragTo ({ toX, start.y });
        };

        report (ampNode != nullptr, "the amp is an item of the chain");
        report (sameAs ({ gate, comp, boost, od, capture, amp, cab, chorus, delay, reverb }), "the chain starts in the default order");

        // a click without moving must not reorder anything
        if (auto* b = pedalOf (boost))
        {
            strip.startDrag (*b, b->getBounds().getCentre());
            strip.dragTo (b->getBounds().getCentre() + juce::Point<int> (2, 0));
            strip.endDrag();
            report (sameAs ({ gate, comp, boost, od, capture, amp, cab, chorus, delay, reverb }), "a click on the grip does not reorder");
        }

        // carry the boost pedal over the overdrive and the amp, and set it down after the amp
        if (auto* b = pedalOf (boost))
        {
            drag (*b, pedalOf (od)->getBounds().getCentreX() + 10);
            settleLoop (250);
            save (*editor, dir.getChildFile ("ui_dragging.png"));

            const auto here = b->getBounds().getCentre();
            for (int x = here.x; x <= strip.getCabTile().getBounds().getCentreX() + 10; x += 20)
                strip.dragTo ({ x, here.y });
            strip.endDrag();
            settleLoop (300);

            report (sameAs ({ gate, comp, od, amp, capture, cab, boost, chorus, delay, reverb }),
                    "dragging the boost across the amp moves it after the amp: " + orderToString (order()));
            report (pedalOf (boost)->getX() > ampNode->getX() && pedalOf (boost)->getX() < pedalOf (chorus)->getX(),
                    "the pedals settle into their new places on screen");
            save (*editor, dir.getChildFile ("ui_after_drag.png"));
        }

        // the amp moves like a pedal
        if (ampNode != nullptr)
        {
            drag (*ampNode, pedalOf (gate)->getBounds().getCentreX() - 40, 30);
            strip.endDrag();
            settleLoop (300);
            report (sameAs ({ amp, gate, comp, od, capture, cab, boost, chorus, delay, reverb }),
                    "the amp can be dragged to the front: " + orderToString (order()));
        }

        // pedals that are not in the chain keep their place in the order
        setParam (p, "COMP_ON", 1.0f);
        setParam (p, "GATE_ADDED", 0.0f);
        settle();
        settleLoop (200);
        const auto beforeHidden = order();

        if (auto* c = pedalOf (comp))
        {
            drag (*c, pedalOf (od)->getBounds().getCentreX() + 10);
            strip.endDrag();
            settleLoop (250);

            const auto afterHidden = order();
            report (PedalCatalog::isValidOrder (afterHidden), "reordering with a pedal removed keeps a valid order: " + orderToString (afterHidden));
            report (afterHidden[1] == gate && beforeHidden[1] == gate, "the removed gate keeps its slot");
            report (std::find (afterHidden.begin(), afterHidden.end(), comp) > std::find (afterHidden.begin(), afterHidden.end(), od),
                    "the compressor now sits after the overdrive");
        }
    }

    //==========================================================================
    // Blocks: clicking a tile opens its page.
    auto* chainBar = findFirst<ChainBar> (*editor);
    auto* blocks = findFirst<BlockEditor> (*editor);
    report (chainBar != nullptr && blocks != nullptr, "the editor has a chain bar and a block editor");

    if (! wanted ("chain"))
    {
    }
    else if (chainBar != nullptr && blocks != nullptr)
    {
        // a click is a mouse down and up on the tile without moving
        auto click = [&] (juce::Component& tile)
        {
            const auto source = juce::Desktop::getInstance().getMainMouseSource();
            const auto now = juce::Time::getCurrentTime();
            const juce::Point<float> pos (6.0f, 6.0f);
            juce::MouseEvent down (source, pos, juce::ModifierKeys(), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &tile, &tile, now, pos, now, 1, false);
            auto& strip = chainBar->getStrip();
            strip.mouseDown (down.getEventRelativeTo (&strip));
            strip.mouseUp (down.getEventRelativeTo (&strip));
            settleLoop (50);
        };

        for (auto id : { "GATE", "BOOST", "CHORUS", "DELAY", "REVERB" })
            setParam (p, juce::String (id) + "_ADDED", 1.0f);
        setParam (p, "GATE_ADDED_2", 0.0f);
        p.setChainOrder (PedalCatalog::defaultOrder());
        settle();
        settleLoop (300);

        report (blocks->getShownBlock() == PedalCatalog::ampItem && chainBar->getSelected() == PedalCatalog::ampItem,
                "the amp page is open at first");
        save (*editor, dir.getChildFile ("ui_page_amp.png"));

        BlockTile* delayTile = nullptr;
        BlockTile* gateTile = nullptr;
        for (auto* t : chainBar->getStrip().pedals)
        {
            if (t->getItem() == 5) delayTile = t;
            if (t->getItem() == 0) gateTile = t;
        }

        if (delayTile != nullptr)
        {
            click (*delayTile);
            report (blocks->getShownBlock() == 5 && blocks->getPedalPage() != nullptr && chainBar->getSelected() == 5,
                    "clicking a pedal tile opens that pedal's page");
            report (! blocks->getAmpPage().isVisible(), "...and hides the amp page");
            save (*editor, dir.getChildFile ("ui_page_pedal_delay.png"));
        }
        else
            report (false, "the delay pedal has a tile");

        click (chainBar->getCabTile());
        report (blocks->getShownBlock() == cabBlock && blocks->getCabPage().isVisible() && blocks->getPedalPage() == nullptr,
                "clicking the cab tile opens the cab page");
        save (*editor, dir.getChildFile ("ui_page_cab.png"));

        auto order = chainBar->getStrip().getItemOrder();
        report (std::find (order.begin(), order.end(), cabBlock) != order.end(), "the cab is an item of the chain like the others");

        // the open pedal is removed: back to the amp
        if (delayTile != nullptr)
            click (*delayTile);
        report (blocks->getShownBlock() == 5, "the delay page is open again");
        setParam (p, "DELAY_ADDED", 0.0f);
        settle();
        settleLoop (300);
        report (blocks->getShownBlock() == PedalCatalog::ampItem && chainBar->getSelected() == PedalCatalog::ampItem,
                "removing the open pedal falls back to the amp page");

        // the chain was rebuilt: the tiles are new ones
        gateTile = nullptr;
        for (auto* t : chainBar->getStrip().pedals)
            if (t->getItem() == 0)
                gateTile = t;

        // a pedal's bypass switch is bound to its parameter
        if (gateTile != nullptr)
        {
            click (*gateTile);
            if (auto* page = blocks->getPedalPage())
            {
                const bool before = p.apvts.getRawParameterValue ("GATE_ON")->load() > 0.5f;
                page->getBypass().triggerClick();
                settleLoop (50);
                report ((p.apvts.getRawParameterValue ("GATE_ON")->load() > 0.5f) != before, "the bypass switch on a pedal page toggles the pedal");
                page->getBypass().triggerClick();
                settleLoop (50);
            }
            else
            {
                report (false, "the gate has a page");
            }
        }

        click (chainBar->getStrip().getAmpTile());
        report (blocks->getShownBlock() == PedalCatalog::ampItem, "clicking the amp tile opens the amp page");

        // the dot of a tile is the bypass switch, and the tile shows its main value
        if (gateTile != nullptr)
        {
            const bool before = p.apvts.getRawParameterValue ("GATE_ON")->load() > 0.5f;
            gateTile->getDot().triggerClick();
            settleLoop (50);
            report ((p.apvts.getRawParameterValue ("GATE_ON")->load() > 0.5f) != before, "clicking the dot on a tile toggles the pedal");
            report (gateTile->isActive() != before, "...and the tile follows it");
            gateTile->getDot().triggerClick();
            settleLoop (50);

            report (gateTile->getDetail().startsWith ("Thresh") && gateTile->getDetail().endsWith ("dB"),
                    "a pedal tile shows its first knob: " + gateTile->getDetail());
            setParam (p, "GATE_THRESH", -33.0f);
            settleLoop (100);
            report (gateTile->getDetail().contains ("-33"), "...and follows the knob: " + gateTile->getDetail());
        }

        report (chainBar->getStrip().getAmpTile().getDetail().startsWith ("Drive"),
                "the amp tile shows Drive for the built-in amp: " + chainBar->getStrip().getAmpTile().getDetail());
        report (chainBar->getCabTile().getDetail().isNotEmpty(), "the cab tile shows its IR line: " + chainBar->getCabTile().getDetail());
        report (chainBar->getHeight() == 160 && BlockTile::width == 132 && BlockTile::height == 104, "the chain strip uses big tiles");

        // footer: the meters and the Tuner live here
        if (auto* footer = findFirst<Footer> (*editor))
        {
            report (footer->getHeight() == Footer::height && footer->getBottom() <= Theme::designHeight, "the footer sits at the bottom");
            report (footer->inMeter.getX() < footer->getTunerButton().getX() && footer->outMeter.getX() > footer->getTunerButton().getX(),
                    "In is on the left, Out on the right, Tuner in the middle");

            // the meters fill the strip evenly, the buttons sit level with the meter lines
            const int centre = footer->getHeight() / 2;
            report (std::abs (footer->inMeter.getBounds().getCentreY() - centre) <= 1
                        && std::abs (footer->outMeter.getBounds().getCentreY() - centre) <= 1, "the meters are centred on the same line");
            const auto tuner = footer->getTunerButton().getBounds();
            report (std::abs (tuner.getCentreX() - footer->getWidth() / 2) <= 1
                    && std::abs (tuner.getCentreY() - footer->outMeter.getY() - footer->outMeter.getLinesCentreY()) <= 1
                    && std::abs (tuner.getCentreY() - footer->getMuteButton().getBounds().getCentreY()) <= 1,
                    "the Tuner button is in the middle, level with the meter lines and the mute button");

            // gain lines: drag sets the parameter, double click resets it
            auto& in = footer->inMeter;
            report (! in.getGainLineBounds().isEmpty(), "the In meter has a gain line");
            const auto line = in.getGainLineBounds();
            juce::MouseEvent down (juce::Desktop::getInstance().getMainMouseSource(),
                                   line.getPosition().translated (line.getWidth() * 0.75f, line.getHeight() * 0.5f),
                                   juce::ModifierKeys::leftButtonModifier, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                   &in, &in, juce::Time::getCurrentTime(), {}, juce::Time::getCurrentTime(), 1, false);
            in.mouseDown (down);
            in.mouseUp (down);
            report (std::abs (p.apvts.getRawParameterValue ("IN_GAIN")->load() - 12.0f) < 0.2f,
                    "clicking the gain line at 75 % sets +12 dB (" + juce::String (p.apvts.getRawParameterValue ("IN_GAIN")->load(), 1) + ")");
            in.mouseDoubleClick (down);
            report (std::abs (p.apvts.getRawParameterValue ("IN_GAIN")->load()) < 0.01f, "a double click puts the input gain back to 0 dB");

            footer->outMeter.setGainDb (-6.0f);
            settle();
            save (*editor, dir.getChildFile ("ui_footer_gain.png"));
            footer->outMeter.setGainDb (0.0f);
        }
        else
        {
            report (false, "the editor has a footer");
        }

        for (auto id : { "GATE", "BOOST", "CHORUS", "DELAY", "REVERB" })
            setParam (p, juce::String (id) + "_ADDED", 0.0f);
        settle();
    }

    //==========================================================================
    // NAM amp slot: type switch and model slot.
    if (! wanted ("sound"))
    {
    }
    else if (blocks != nullptr)
    {
        auto& amp = blocks->getAmpPage();
        const auto model = juce::File (__FILE__).getParentDirectory().getChildFile ("models").getChildFile ("test_wavenet.nam");
        auto ampType = [&] { return p.apvts.getRawParameterValue ("AMP_TYPE")->load(); };

        blocks->show (PedalCatalog::ampItem);
        p.unloadNamModel();
        setParam (p, "AMP_TYPE", 0.0f);
        settle();

        report (amp.builtInButton.getToggleState() && ! amp.namButton.getToggleState(), "the built-in amp is selected at first");
        report (amp.getDriveKnob().isVisible() && ! amp.getInputKnob().isVisible() && ! amp.modelSlot.isVisible(),
                "built-in mode shows Drive and no model slot");
        save (*editor, dir.getChildFile ("ui_amp_builtin.png"));

        amp.namButton.triggerClick();
        settleLoop (100);
        report (ampType() > 0.5f && amp.namButton.getToggleState() && ! amp.builtInButton.getToggleState(),
                "the NAM button switches the amp to NAM");
        report (! amp.getDriveKnob().isVisible() && ! amp.getInputKnob().isVisible() && amp.guide.isVisible(),
                "NAM mode without a model shows the guide instead of the knobs");
        save (*editor, dir.getChildFile ("ui_amp_nam_empty.png"));

        p.loadNamModel (model);
        for (int i = 0; i < 300 && p.nam.getStatus().state == NamEngine::Status::State::loading; ++i)
            settleLoop (10);
        settle();
        report (p.nam.getStatus().state == NamEngine::Status::State::ready && p.nam.hasModel(), "a model loads while the UI is running");
        save (*editor, dir.getChildFile ("ui_amp_nam_loaded.png"));

        const float levelBefore = p.apvts.getRawParameterValue ("NAM_NORM")->load();
        amp.levelSwitch.triggerClick();
        settleLoop (50);
        report ((p.apvts.getRawParameterValue ("NAM_NORM")->load() > 0.5f) != (levelBefore > 0.5f),
                "Level match toggles the normalisation (" + juce::String (levelBefore) + " -> "
                    + juce::String (p.apvts.getRawParameterValue ("NAM_NORM")->load()) + ")");
        amp.levelSwitch.triggerClick();
        settleLoop (50);

        amp.modelSlot.clear();
        settle();
        report (p.nam.getStatus().state == NamEngine::Status::State::empty && ! p.nam.hasModel(), "Clear removes the model");

        auto bad = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ui_broken.nam");
        bad.replaceWithText ("not a model");
        p.loadNamModel (bad);
        for (int i = 0; i < 300 && p.nam.getStatus().state == NamEngine::Status::State::loading; ++i)
            settleLoop (10);
        settle();
        report (p.nam.getStatus().state == NamEngine::Status::State::failed, "a broken file shows as failed");
        save (*editor, dir.getChildFile ("ui_amp_nam_error.png"));
        bad.deleteFile();

        p.unloadNamModel();
        amp.builtInButton.triggerClick();
        settle();
        report (ampType() < 0.5f && amp.builtInButton.getToggleState(), "the Built-in button switches back");
    }
    else
    {
        report (false, "the block editor exists");
    }

    //==========================================================================
    // Presets: header bar, stepping, edited marker, save dialog.
    p.loadPreset (p.presets.indexOf ("Default"));
    settle();
    settleLoop (300);

    if (! wanted ("sound"))
    {
    }
    else if (auto* bar = findFirst<PresetBar> (*editor); bar != nullptr)
    {
        auto& nameBtn = bar->getNameButton();
        auto shownName = [&] { return nameBtn.getDisplayedName(); };
        auto pedalCount = [&]
        {
            int n = 0;
            if (auto* panel = findFirst<ChainBar> (*editor))
                n = panel->getStrip().pedals.size();
            return n;
        };

        report (shownName() == "Default", "the preset bar shows the current preset: " + shownName());
        report (! bar->getSaveButton().isVisible(), "an unchanged preset shows no Save button");

        p.loadPreset (p.presets.indexOf ("Classic Lead"));
        settle();
        settleLoop (300);
        report (shownName() == "Classic Lead", "the bar follows a preset loaded elsewhere");
        report (pedalCount() == 6, "loading a preset rebuilds the chain on screen (" + juce::String (pedalCount()) + " pedals)");
        save (*editor, dir.getChildFile ("ui_preset_classic_lead.png"));

        bar->getNextButton().triggerClick();
        settleLoop (300);
        report (shownName() == "High Gain Rhythm", "the next arrow loads the next preset: " + shownName());
        report (std::abs (p.apvts.getRawParameterValue ("DRIVE")->load() - 85.0f) < 0.01f, "...and applies its settings");
        report (pedalCount() == 3, "...and rebuilds the chain (" + juce::String (pedalCount()) + " pedals)");
        save (*editor, dir.getChildFile ("ui_preset_high_gain.png"));

        bar->getPrevButton().triggerClick();
        settleLoop (200);
        report (shownName() == "Classic Lead", "the previous arrow goes back: " + shownName());

        bar->select (0);
        bar->getPrevButton().triggerClick();
        settleLoop (200);
        report (shownName() == p.presets.get (p.presets.listOrder().back()).name, "previous wraps around to the last preset: " + shownName());
        bar->getNextButton().triggerClick();
        settleLoop (200);
        report (shownName() == "Default", "next wraps around to the first preset");

        // tweak something: the preset shows as edited
        bar->select (p.presets.indexOf ("Warm Crunch"));
        settleLoop (200);
        report (! nameBtn.isEdited(), "a freshly loaded preset is not marked as edited");
        setParam (p, "DRIVE", 70.0f);
        settle();
        settleLoop (200);
        report (nameBtn.isEdited(), "turning a knob marks the preset as edited");
        report (bar->getSaveButton().isVisible(), "...and the Save button appears right of the name");
        report (bar->getSaveButton().getX() > bar->getNameButton().getRight(), "...to the right of the name");
        save (*editor, dir.getChildFile ("ui_preset_edited.png"));

        // save dialog
        bar->getSaveButton().triggerClick();
        settleLoop (300);
        auto* dialog = findFirst<SavePresetPanel> (*editor);
        report (dialog != nullptr, "SAVE opens the save dialog");

        if (dialog != nullptr)
        {
            report (dialog->isSaveEnabled(), "the suggested name 'My Warm Crunch' can be saved");
            save (*editor, dir.getChildFile ("ui_save_dialog.png"));

            dialog->setName ("Warm Crunch");
            report (! dialog->isSaveEnabled(), "a factory preset's name cannot be used: " + dialog->getHint());
            dialog->setName ("");
            report (! dialog->isSaveEnabled(), "an empty name cannot be saved");
            dialog->setName ("a/b");
            report (! dialog->isSaveEnabled(), "a name with path characters cannot be saved: " + dialog->getHint());
            save (*editor, dir.getChildFile ("ui_save_dialog_invalid.png"));

            dialog->setName ("UI Test Tone");
            report (dialog->isSaveEnabled(), "a new name can be saved");
            report (dialog->save(), "saving from the dialog succeeds");
            settleLoop (300);

            report (findFirst<SavePresetPanel> (*editor) == nullptr, "the dialog closes after saving");
            report (p.presets.indexOf ("UI Test Tone") >= p.presets.getNumFactory(), "the preset was added to the list");
            report (shownName() == "UI Test Tone" && ! nameBtn.isEdited(), "the bar shows the saved preset: " + shownName());
            report (bar->getSaveButton().isVisible() && bar->getSaveButton().getButtonText() == "Saved", "the Save button confirms with Saved");
            save (*editor, dir.getChildFile ("ui_after_save.png"));
        }

        // the saved preset is reachable with the arrows and brings the tweak back
        bar->select (0);
        settleLoop (200);
        bar->getPrevButton().triggerClick();
        settleLoop (300);
        report (shownName() == "UI Test Tone", "the saved preset comes before the factory presets: " + shownName());
        report (std::abs (p.apvts.getRawParameterValue ("DRIVE")->load() - 70.0f) < 0.01f, "...and restores the saved settings");
        settleLoop (2000);
        report (! bar->getSaveButton().isVisible(), "the Save button goes away again once nothing is changed");

        // opening the dialog on a user preset suggests its own name, and saving replaces it
        setParam (p, "DRIVE", 72.0f);
        settle();
        settleLoop (200);
        report (bar->getSaveButton().isVisible(), "changing the user preset brings the Save button back");
        bar->getSaveButton().triggerClick();
        settleLoop (300);
        if (auto* again = findFirst<SavePresetPanel> (*editor))
        {
            report (again->isSaveEnabled() && again->getHint().containsIgnoreCase ("replaces"),
                    "re-saving a user preset offers to replace it: " + again->getHint());
            save (*editor, dir.getChildFile ("ui_save_dialog_replace.png"));
            again->save();
            settleLoop (300);
        }
        report (p.presets.size() == p.presets.getNumFactory() + 1, "replacing does not create a duplicate");

        // a second user preset, so the list has more than one
        p.saveCurrentAsPreset ("Another Tone");
        p.loadPreset (p.presets.indexOf ("UI Test Tone"));
        settleLoop (200);

        //======================================================================
        // The preset list
        nameBtn.triggerClick();
        settleLoop (300);
        auto* list = findFirst<PresetListPanel> (*editor);
        report (list != nullptr, "clicking the preset name opens the list");

        if (list != nullptr)
        {
            report (list->getNumRows() == p.presets.size(), "the list has one line per preset (" + juce::String (list->getNumRows()) + ")");
            save (*editor, dir.getChildFile ("ui_preset_list.png"));

            if (auto* factoryRow = list->findRow ("Default"))
            {
                factoryRow->beginRename();
                factoryRow->beginDelete();
                report (factoryRow->getMode() == PresetRow::Mode::normal, "factory presets offer neither rename nor delete");
            }

            // rename: a taken name is refused with a hint, a free one is applied
            auto* row = list->findRow ("UI Test Tone");
            report (row != nullptr && ! row->isFactory(), "your own preset has a line in the list");

            if (row != nullptr)
            {
                row->beginRename();
                row->setRenameText ("Another Tone");
                report (list->getHint().isNotEmpty(), "typing a taken name shows a hint: " + list->getHint());
                report (row->commitRename().failed() && row->getMode() == PresetRow::Mode::renaming, "a taken name is refused and editing continues");
                save (*editor, dir.getChildFile ("ui_preset_list_rename_error.png"));

                row->setRenameText ("Renamed Tone");
                report (list->getHint().isEmpty(), "a free name clears the hint");
                save (*editor, dir.getChildFile ("ui_preset_list_renaming.png"));
                report (row->commitRename().wasOk(), "a free name is accepted");
                settleLoop (300);

                report (p.presets.indexOf ("Renamed Tone") >= 0 && p.presets.indexOf ("UI Test Tone") < 0, "the preset has its new name");
                report (shownName() == "Renamed Tone", "the bar shows the new name of the current preset: " + shownName());
                report (list->findRow ("Renamed Tone") != nullptr && list->findRow ("UI Test Tone") == nullptr, "the list was rebuilt");
            }

            // stars and search
            {
                report (list->getShownNames()[0] == "Another Tone", "your own presets come before the factory ones");
                if (auto* lead = list->findRow ("Classic Lead"))
                    lead->onStar();
                settleLoop (200);
                report (list->getShownNames()[0] == "Classic Lead" && list->findRow ("Classic Lead")->isStarred(), "a starred preset moves to the top");
                save (*editor, dir.getChildFile ("ui_preset_list_starred.png"));
                list->setSearch ("tone ren");
                report (list->getShownNames() == juce::StringArray { "Renamed Tone" }, "the search finds a name by its words");
                save (*editor, dir.getChildFile ("ui_preset_list_search.png"));
                list->setSearch ("zzz");
                report (list->getNumRows() == 0, "...and says so when nothing matches");
                save (*editor, dir.getChildFile ("ui_preset_list_no_match.png"));
                list->setSearch ({});
                list->findRow ("Classic Lead")->onStar();
                settleLoop (200);
            }

            // delete: asks first, KEEP backs out, DELETE removes
            row = list->findRow ("Renamed Tone");
            if (row != nullptr)
            {
                row->beginDelete();
                report (row->getMode() == PresetRow::Mode::confirmingDelete, "the bin asks for confirmation");
                save (*editor, dir.getChildFile ("ui_preset_list_confirm_delete.png"));

                row->cancel();
                report (p.presets.indexOf ("Renamed Tone") >= 0, "KEEP leaves the preset alone");

                row->beginDelete();
                row->confirmDelete();
                settleLoop (300);

                report (p.presets.indexOf ("Renamed Tone") < 0, "DELETE removes the preset");
                report (list->findRow ("Renamed Tone") == nullptr && list->getNumRows() == p.presets.size(), "the list no longer shows it");
                report (shownName() == "Untitled" && bar->getSaveButton().isVisible(), "deleting the current preset leaves the bar untitled: " + shownName());
                save (*editor, dir.getChildFile ("ui_preset_list_after_delete.png"));
            }

            // picking a line loads it and closes the list
            if (auto* pick = list->findRow ("Funk Clean"))
            {
                pick->onPick();
                settleLoop (300);
                report (shownName() == "Funk Clean", "clicking a line loads that preset: " + shownName());
                report (findFirst<PresetListPanel> (*editor) == nullptr, "the list closes after picking");
            }
        }
    }
    else
    {
        report (false, "the editor has a preset bar");
    }

    //==========================================================================
    // Model / IR browser: the list of the loaded file's folder, the arrows and the Browse switch.
    if (! wanted ("sound"))
    {
    }
    else if (blocks != nullptr)
    {
        const auto libDir = dir.getChildFile ("library_tmp");
        libDir.deleteRecursively();
        libDir.createDirectory();

        const auto testModels = juce::File (__FILE__).getParentDirectory().getChildFile ("models");
        const auto alpha = libDir.getChildFile ("Alpha Clean.nam");
        const auto beta  = libDir.getChildFile ("Beta Crunch.nam");
        testModels.getChildFile ("test_wavenet.nam").copyFileTo (alpha);
        testModels.getChildFile ("test_a2.nam").copyFileTo (beta);
        libDir.getChildFile ("notes.txt").replaceWithText ("not a model");

        auto waitForModel = [&]
        {
            for (int i = 0; i < 300 && p.nam.getStatus().state == NamEngine::Status::State::loading; ++i)
                settleLoop (10);
            settle();
        };

        auto& amp = blocks->getAmpPage();
        blocks->show (PedalCatalog::ampItem);
        p.unloadNamModel();
        setParam (p, "AMP_TYPE", 1.0f);
        p.loadNamModel (alpha);
        waitForModel();
        settleLoop (200);

        report (amp.browser.isVisible(), "the model list is open in NAM mode");
        report (amp.browser.getFolder() == libDir, "it shows the folder of the loaded model");
        report (amp.browser.getNumFiles() == 2, "it lists the .nam files and nothing else (" + juce::String (amp.browser.getNumFiles()) + ")");
        report (amp.browser.getNumFiles() == 2 && amp.browser.getFile (0) == alpha && amp.browser.getFile (1) == beta, "...sorted by name");
        save (*editor, dir.getChildFile ("ui_amp_nam_browser.png"));

        // beside the cab the page is narrow: the list steps aside
        if (auto* view2 = findFirst<MainView> (*editor))
        {
            view2->getChain().perform (PedalCatalog::ampItem, BlockAction::pin);
            settle();
            report (! amp.browser.isVisible() && ! amp.modelSlot.isBrowseOpen(), "a narrow page leaves out the list");
            save (*editor, dir.getChildFile ("ui_amp_nam_narrow.png"));
            view2->getChain().perform (PedalCatalog::ampItem, BlockAction::pin);
            view2->getChain().select (PedalCatalog::ampItem);
            settle();
            report (amp.browser.isVisible(), "...and it comes back with the room");

            // the search finds the files of the library
            const auto beta2 = FileLibrary::libraryFolder (FileLibrary::Kind::amps).getChildFile ("Beta Search.nam");
            FileLibrary::ensureFolders();
            beta.copyFileTo (beta2);
            view2->togglePalette();
            auto* palette = view2->getPalette();
            palette->getSearchBox().setText ("beta sea");
            settle();
            report (palette->getNumMatches() >= 1 && palette->getMatch (0).title.startsWith ("Beta"), "Ctrl+K finds a model of the library");
            palette->choose (0);
            settle();
            report (view2->getPalette() == nullptr && p.nam.getFile() == beta2, "...and loads it");
            beta2.deleteFile();
            p.loadNamModel (alpha);
            settle();
        }

        // picking a line loads that model
        if (amp.browser.getNumFiles() == 2)
        {
            amp.browser.onPick (beta);
            waitForModel();
            report (p.nam.getFile() == beta && p.nam.hasModel(), "picking a line loads that model");

            // the arrows go to the next / previous model in the folder, wrapping around
            amp.modelSlot.nextButton.triggerClick();
            waitForModel();
            report (p.nam.getFile() == alpha, "the next arrow wraps to the first model");
            amp.modelSlot.prevButton.triggerClick();
            waitForModel();
            report (p.nam.getFile() == beta, "the previous arrow wraps to the last model");
        }

        // the Browse switch hides the list and gives the width back to the knobs
        const int widthWithList = amp.getDriveKnob().getWidth() + amp.getInputKnob().getWidth();
        amp.browser.hideButton.triggerClick();
        settleLoop (100);
        report (! amp.browser.isVisible(), "Browse switches the list off");
        report (amp.getInputKnob().getWidth() + amp.getDriveKnob().getWidth() > widthWithList,
                "...and the knobs get the room");
        save (*editor, dir.getChildFile ("ui_amp_nam_browser_closed.png"));
        amp.modelSlot.browseButton.triggerClick();
        settleLoop (100);
        report (amp.browser.isVisible(), "...and on again");
        report (! amp.modelSlot.browseButton.isVisible(), "...and the strip's Browse button is only there while the list is hidden");

        // Level match sits under the Input knob
        report (amp.levelSwitch.isVisible() && amp.levelSwitch.getY() >= amp.getInputKnob().getBottom()
                    && std::abs (amp.levelSwitch.getBounds().getCentreX() - amp.getInputKnob().getBounds().getCentreX()) < 80,
                "the Level match switch is under the Input knob");

        // the pack menu: all models, one pack, or the folder of a file outside the library
        {
            const auto amps = FileLibrary::libraryFolder (FileLibrary::Kind::amps);
            const auto packA = amps.getChildFile ("Pack A"), packB = amps.getChildFile ("Pack B");
            packA.createDirectory();
            packB.createDirectory();
            testModels.getChildFile ("test_wavenet.nam").copyFileTo (packA.getChildFile ("TS9 Drive 0.nam"));
            testModels.getChildFile ("test_a2.nam").copyFileTo (packA.getChildFile ("TS9 Drive 5.nam"));
            testModels.getChildFile ("test_wavenet.nam").copyFileTo (packB.getChildFile ("Plexi Crunch.nam"));
            const int inLibrary = FileLibrary::listTree (amps, "*.nam").size();

            report (amp.browser.packFolders().contains (packA) && amp.browser.packFolders().contains (packB),
                    "the pack menu offers the packs of the library");

            amp.browser.showAll();
            settle();
            report (amp.browser.isShowingAll() && amp.browser.getNumFiles() == inLibrary && amp.browser.getViewName() == "All amp models",
                    "All amp models lists every model of the library (" + juce::String (amp.browser.getNumFiles()) + " of "
                        + juce::String (inLibrary) + ")");

            amp.browser.onPick (packA.getChildFile ("TS9 Drive 0.nam"));
            waitForModel();
            settleLoop (100);
            report (p.nam.getFile() == packA.getChildFile ("TS9 Drive 0.nam") && amp.browser.isShowingAll(),
                    "picking a model from All keeps the list on All");
            save (*editor, dir.getChildFile ("ui_amp_nam_browser_all.png"));

            amp.modelSlot.nextButton.triggerClick();
            waitForModel();
            report (p.nam.getFile() == packA.getChildFile ("TS9 Drive 5.nam"), "the arrows step through what the list shows");

            amp.browser.openSearch();
            amp.browser.searchBox.setText ("plexi");
            settle();
            report (amp.browser.isSearching() && amp.browser.getNumFiles() == 1
                        && amp.browser.getFile (0) == packB.getChildFile ("Plexi Crunch.nam"),
                    "the search filters the list (" + juce::String (amp.browser.getNumFiles()) + ")");
            save (*editor, dir.getChildFile ("ui_amp_nam_browser_search.png"));
            amp.browser.closeSearch();
            settle();
            report (! amp.browser.isSearching() && amp.browser.getNumFiles() == inLibrary, "closing the search shows everything again");

            amp.browser.showFolder (packB);
            settle();
            report (! amp.browser.isShowingAll() && amp.browser.getNumFiles() == 1 && amp.browser.getViewName() == "Pack B",
                    "choosing a pack shows only that pack");

            p.loadNamModel (alpha);
            waitForModel();
            settleLoop (100);
            report (amp.browser.getFolder() == libDir, "a model loaded from elsewhere takes the list to its folder");

            packA.deleteRecursively();
            packB.deleteRecursively();
        }

        // built-in mode has no list
        setParam (p, "AMP_TYPE", 0.0f);
        settle();
        report (! amp.browser.isVisible(), "the built-in amp has no model list");
        p.unloadNamModel();

        // impulse responses
        auto writeIr = [&] (const juce::File& file, float gain)
        {
            juce::WavAudioFormat wav;
            file.deleteFile();
            std::unique_ptr<juce::FileOutputStream> out (file.createOutputStream());
            if (out == nullptr)
                return;
            std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (out.get(), 48000.0, 1, 16, {}, 0));
            if (writer == nullptr)
                return;
            out.release();

            juce::AudioBuffer<float> ir (1, 256);
            ir.clear();
            ir.setSample (0, 0, gain);
            ir.setSample (0, 40, gain * 0.4f);
            writer->writeFromAudioSampleBuffer (ir, 0, ir.getNumSamples());
        };

        const auto irDir = dir.getChildFile ("library_tmp").getChildFile ("IRs");
        irDir.createDirectory();
        const auto irA = irDir.getChildFile ("Cab 4x12.wav");
        const auto irB = irDir.getChildFile ("Cab 1x12.wav");
        writeIr (irA, 0.8f);
        writeIr (irB, 0.6f);

        p.loadImpulseResponse (irA);
        blocks->show (cabBlock);
        settleLoop (300);
        auto& cab = blocks->getCabPage();

        report (cab.browser.isVisible() && cab.browser.getFolder() == irDir, "the cab page lists the folder of the loaded IR");
        report (cab.browser.getNumFiles() == 2, "...with both impulse responses (" + juce::String (cab.browser.getNumFiles()) + ")");
        report (cab.browser.getNumFiles() == 2 && cab.browser.getFile (0) == irB, "...sorted by name");
        save (*editor, dir.getChildFile ("ui_cab_browser.png"));

        cab.browser.onPick (irB);
        settleLoop (200);
        report (p.loadedIrFile == irB, "picking an impulse response loads it");

        cab.irSlot.nextButton.triggerClick();
        settleLoop (200);
        report (p.loadedIrFile == irA, "the next arrow goes on to the next IR");
        cab.irSlot.prevButton.triggerClick();
        settleLoop (200);
        report (p.loadedIrFile == irB, "the previous arrow goes back");

        cab.browser.hideButton.triggerClick();
        settleLoop (100);
        report (! cab.browser.isVisible(), "Browse hides the IR list");
        save (*editor, dir.getChildFile ("ui_cab_browser_closed.png"));
        cab.irSlot.browseButton.triggerClick();
        settleLoop (100);
        report (cab.browser.isVisible(), "...and shows it again");

        blocks->show (PedalCatalog::ampItem);
        settle();
        libDir.deleteRecursively();
    }

    //==========================================================================
    // Library: Documents/tini/{Amps,Pedals,Cabs,Other} is watched live, files can be added, renamed and deleted
    // from the list, and files dropped on the window are copied in and loaded.
    if (! wanted ("library"))
    {
    }
    else if (auto* view = findFirst<MainView> (*editor); view != nullptr)
    {
        auto& blocks3 = view->getBlocks();
        const auto testModels = juce::File (__FILE__).getParentDirectory().getChildFile ("models");
        const auto outside = dir.getChildFile ("outside_tmp");   // where "downloads" come from
        outside.deleteRecursively();
        outside.createDirectory();

        auto waitForModel = [&]
        {
            for (int i = 0; i < 300 && p.nam.getStatus().state == NamEngine::Status::State::loading; ++i)
                settleLoop (10);
            settle();
        };

        FileLibrary::rootOverride().deleteRecursively();
        report (! FileLibrary::libraryFolder (FileLibrary::Kind::amps).exists(), "the test library starts empty");

        // a list that shows the library folder follows it while it is visible
        {
            FileBrowserList list (FileLibrary::Kind::amps);
            list.setBounds (0, 0, 300, 400);
            list.setVisible (true);
            settleLoop (50);

            const auto amps = FileLibrary::libraryFolder (FileLibrary::Kind::amps);
            report (amps.isDirectory() && FileLibrary::libraryFolder (FileLibrary::Kind::pedals).isDirectory()
                        && FileLibrary::libraryFolder (FileLibrary::Kind::cabs).isDirectory(),
                    "showing a list creates the Amps, Pedals, Cabs and Other folders");
            report (list.getFolder() == amps && list.getNumFiles() == 0, "an empty library shows an empty list");

            testModels.getChildFile ("test_wavenet.nam").copyFileTo (amps.getChildFile ("One.nam"));
            list.refreshIfChanged();
            report (list.getNumFiles() == 1, "a file copied in with the file manager shows up");

            testModels.getChildFile ("test_a2.nam").copyFileTo (amps.getChildFile ("Two.nam"));
            amps.getChildFile ("readme.txt").replaceWithText ("x");
            settleLoop (1300);   // the list polls the folder about once a second
            report (list.getNumFiles() == 2, "...and the list notices by itself (" + juce::String (list.getNumFiles()) + ")");

            amps.getChildFile ("One.nam").deleteFile();
            list.refreshIfChanged();
            report (list.getNumFiles() == 1 && list.getFile (0).getFileName() == "Two.nam", "a file removed with the file manager disappears");

            // Add files: copies from anywhere
            testModels.getChildFile ("test_wavenet.nam").copyFileTo (outside.getChildFile ("Fresh.nam"));
            outside.getChildFile ("cover.png").replaceWithText ("x");
            const int added = list.addFiles ({ outside.getChildFile ("Fresh.nam"), outside.getChildFile ("cover.png") });
            report (added == 1 && amps.getChildFile ("Fresh.nam").existsAsFile() && list.getNumFiles() == 2,
                    "Add files copies models in and skips other files");
            report (outside.getChildFile ("Fresh.nam").existsAsFile(), "...the original stays where it was");

            // dropping on the list does the same
            testModels.getChildFile ("test_a2.nam").copyFileTo (outside.getChildFile ("Dropped.nam"));
            report (list.isInterestedInFileDrag ({ outside.getChildFile ("Dropped.nam").getFullPathName() }), "the list accepts .nam files");
            report (! list.isInterestedInFileDrag ({ outside.getChildFile ("cover.png").getFullPathName() }), "...and nothing else");
            list.filesDropped ({ outside.getChildFile ("Dropped.nam").getFullPathName() }, 0, 0);
            report (list.getNumFiles() == 3, "a file dropped on the list is added to it");

            // rename keeps the extension and refuses a name in use
            juce::File renamedTo;
            bool renamedCalled = false;
            list.onRenamed = [&] (const juce::File&, const juce::File& n) { renamedCalled = true; renamedTo = n; };
            auto renameResult = list.renameFile (amps.getChildFile ("Fresh.nam"), "Clean: Fender?");
            report (renameResult.wasOk() && renamedCalled && renamedTo.getFileExtension() == ".nam" && renamedTo.existsAsFile()
                        && ! amps.getChildFile ("Fresh.nam").exists(),
                    "Rename moves the file and keeps the extension (" + renamedTo.getFileName() + ")");
            report (list.renameFile (renamedTo, "Two").failed(), "Rename refuses a name that is in use");
            report (list.renameFile (renamedTo, "   ").failed(), "Rename refuses an empty name");

            // delete
            bool deletedCalled = false;
            list.onDeleted = [&] (const juce::File&) { deletedCalled = true; };
            report (list.deleteFile (renamedTo) && deletedCalled && ! renamedTo.exists() && list.getNumFiles() == 2,
                    "Delete removes the file and updates the list");

            // a list stays on the folder of the loaded file, until files are added to the library
            list.setCurrentFile (outside.getChildFile ("Fresh.nam"));
            report (list.getFolder() == outside, "a loaded file outside the library shows its own folder");
            testModels.getChildFile ("test_wavenet.nam").copyFileTo (outside.getChildFile ("Late.nam"));
            list.addFiles ({ outside.getChildFile ("Late.nam") });
            report (list.getFolder() == amps, "...but adding files shows the library, where they went");
        }

        // legacy folder: "Models" is renamed to "Amps" once, saved paths follow
        {
            FileLibrary::rootOverride().deleteRecursively();
            const auto legacy = FileLibrary::root().getChildFile ("Models");
            legacy.createDirectory();
            testModels.getChildFile ("test_wavenet.nam").copyFileTo (legacy.getChildFile ("Old.nam"));
            const auto oldPath = legacy.getChildFile ("Old.nam");

            FileLibrary::ensureFolders();
            report (! legacy.exists() && FileLibrary::libraryFolder (FileLibrary::Kind::amps).getChildFile ("Old.nam").existsAsFile(),
                    "an older Models folder becomes Amps");
            report (FileLibrary::resolveSaved (oldPath) == FileLibrary::libraryFolder (FileLibrary::Kind::amps).getChildFile ("Old.nam"),
                    "...and a path saved by the old version still finds its model");

            // the session of an older version loads its model from the new place
            juce::MemoryBlock state;
            p.getStateInformation (state);
            auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
            if (xml != nullptr)
            {
                xml->setAttribute ("namPath", oldPath.getFullPathName());
                juce::MemoryBlock patched;
                juce::AudioProcessor::copyXmlToBinary (*xml, patched);
                p.setStateInformation (patched.getData(), (int) patched.getSize());
                waitForModel();
                report (p.nam.getFile().getFileName() == "Old.nam" && p.nam.hasModel(), "a saved session finds the model in Amps");
            }
            p.unloadNamModel();
        }

        // import rules
        {
            FileLibrary::rootOverride().deleteRecursively();
            const auto src = outside.getChildFile ("Dup.nam");
            testModels.getChildFile ("test_wavenet.nam").copyFileTo (src);

            const auto first = FileLibrary::importFile (src, FileLibrary::Kind::amps);
            report (first.existsAsFile() && first.getParentDirectory() == FileLibrary::libraryFolder (FileLibrary::Kind::amps),
                    "import copies into the library");
            report (FileLibrary::importFile (src, FileLibrary::Kind::amps) == first, "importing the same file again reuses the copy");
            report (FileLibrary::importFile (first, FileLibrary::Kind::amps) == first, "a file already in the library is left alone");

            const auto other = outside.getChildFile ("Other");
            other.createDirectory();
            const auto different = other.getChildFile ("Dup.nam");
            testModels.getChildFile ("test_a2.nam").copyFileTo (different);
            const auto second = FileLibrary::importFile (different, FileLibrary::Kind::amps);
            report (second.existsAsFile() && second != first && second.getFileName().startsWith ("Dup"),
                    "a different file with the same name gets its own copy (" + second.getFileName() + ")");

            FileLibrary::Kind kind;
            report (FileLibrary::kindOfFile (juce::File ("x.NAM"), kind) && kind == FileLibrary::Kind::amps, ".nam belongs to the amp library");
            report (FileLibrary::kindOfFile (juce::File ("x.wav"), kind) && kind == FileLibrary::Kind::cabs, ".wav belongs to the IR library");
            report (! FileLibrary::kindOfFile (juce::File ("x.png"), kind), "other files belong nowhere");
        }

        // packs: a zip becomes a folder of its own, a move keeps it, tidy up groups loose captures
        {
            FileLibrary::rootOverride().deleteRecursively();
            using Kind = FileLibrary::Kind;

            const auto zipFile = outside.getChildFile ("My Pack (1).zip");
            {
                juce::ZipFile::Builder builder;
                builder.addFile (testModels.getChildFile ("test_wavenet.nam"), 9, "Inner/one.nam");
                builder.addFile (testModels.getChildFile ("test_a2.nam"), 9, "Inner/two.nam");
                juce::FileOutputStream out (zipFile);
                out.setPosition (0);
                out.truncate();
                builder.writeToStream (out, nullptr);
            }

            const FileLibrary::Batch batch ({ zipFile });
            report (batch.items.size() == 2 && batch.items[0].pack == "My Pack", "a zip is a pack named after it, without the (1)");

            const auto done = FileLibrary::importBatch (batch, nullptr);
            report (done.size() == 2 && FileLibrary::packOf (done[0].file, done[0].kind) == "My Pack"
                        && done[0].file.getParentDirectory().getFileName() == "My Pack", "its files land in a pack folder");
            report (FileLibrary::listTree (FileLibrary::libraryFolder (Kind::amps), "*.nam").size() == 2, "the library lists files inside packs");

            const auto moved = FileLibrary::moveToKind (done[0].file, Kind::other);
            report (moved.existsAsFile() && FileLibrary::packOf (moved, Kind::other) == "My Pack", "moving a model keeps its pack");
            FileLibrary::moveToKind (done[1].file, Kind::other);
            report (! FileLibrary::libraryFolder (Kind::amps).getChildFile ("My Pack").exists(), "an emptied pack folder is removed");

            // tidy up: three loose captures of one gear go into a pack, one in the wrong section moves
            FileLibrary::rootOverride().deleteRecursively();
            FileLibrary::ensureFolders();
            for (int i = 0; i < 3; ++i)
            {
                const auto f = FileLibrary::libraryFolder (Kind::amps).getChildFile ("Plexi " + juce::String (i) + ".nam");
                testModels.getChildFile ("test_wavenet.nam").copyFileTo (f);
                NamMetadata::Info info;
                info.make = "Marshall";
                info.model = "Plexi";
                info.gearType = "amp";
                NamMetadata::write (f, info);
            }
            const auto stray = FileLibrary::libraryFolder (Kind::amps).getChildFile ("Fuzz.nam");
            testModels.getChildFile ("test_a2.nam").copyFileTo (stray);
            {
                NamMetadata::Info info;
                info.make = "Dunlop";
                info.model = "Fuzz Face";
                info.gearType = "pedal";
                NamMetadata::write (stray, info);
            }

            const auto plan = FileLibrary::planTidy();
            int toSection = 0, toPack = 0;
            for (const auto& m : plan)
            {
                toSection += m.changesSection ? 1 : 0;
                toPack += m.pack == "Marshall Plexi" ? 1 : 0;
            }
            report (toSection == 1 && toPack == 3, "tidy up plans one section move and one pack of three (" + juce::String ((int) plan.size()) + ")");

            for (const auto& m : plan)
                FileLibrary::moveTo (m.file, m.kind, m.pack);

            report (FileLibrary::libraryFolder (Kind::pedals).getChildFile ("Fuzz.nam").existsAsFile()
                        && FileLibrary::libraryFolder (Kind::amps).getChildFile ("Marshall Plexi").getChildFile ("Plexi 0.nam").existsAsFile(),
                    "...and doing it puts the files there");
            report (FileLibrary::planTidy().empty(), "a tidy library has nothing left to tidy");

            // a pedal capture offered to Amps is flagged, so is a file that is there already
            {
                const auto pedalFile = outside.getChildFile ("Looks Like A Pedal.nam");
                testModels.getChildFile ("test_a2.nam").copyFileTo (pedalFile);
                NamMetadata::Info info;
                info.gearType = "pedal";
                NamMetadata::write (pedalFile, info);

                const FileLibrary::Batch one ({ pedalFile });
                const auto amps = FileLibrary::Kind::amps;
                auto r = FileLibrary::inspect (one, &amps);
                report (r.total == 1 && r.mismatched == 1 && r.looksLike == FileLibrary::Kind::pedals && r.duplicates == 0,
                        "a pedal offered to Amps is flagged as looking like a pedal");

                const auto pedals = FileLibrary::Kind::pedals;
                r = FileLibrary::inspect (one, &pedals);
                report (r.mismatched == 0, "...but not when it goes to Pedals");

                FileLibrary::importFile (pedalFile, pedals);
                r = FileLibrary::inspect (one, &pedals);
                report (r.duplicates == 1, "a file that is in the library already is flagged");

                const auto copies = FileLibrary::importBatch (one, &pedals, FileLibrary::Kind::amps, true);
                report (copies.size() == 1 && copies[0].file.getFileName() != "Looks Like A Pedal.nam", "adding it again makes a numbered copy");
            }
            FileLibrary::rootOverride().deleteRecursively();
        }

        // dropped on the window: copied in and loaded
        {
            FileLibrary::rootOverride().deleteRecursively();
            setParam (p, "AMP_TYPE", 0.0f);
            p.unloadNamModel();
            view->getChain().select (PedalCatalog::ampItem);

            const auto model = outside.getChildFile ("Dropped Amp.nam");
            testModels.getChildFile ("test_wavenet.nam").copyFileTo (model);

            auto ir = outside.getChildFile ("Dropped Cab.wav");
            {
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::FileOutputStream> out (ir.createOutputStream());
                std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (out.get(), 48000.0, 1, 16, {}, 0));
                if (writer != nullptr)
                {
                    out.release();
                    juce::AudioBuffer<float> spike (1, 64);
                    spike.clear();
                    spike.setSample (0, 0, 1.0f);
                    writer->writeFromAudioSampleBuffer (spike, 0, 64);
                }
            }

            report (view->isInterestedInFileDrag ({ model.getFullPathName() }) && view->isInterestedInFileDrag ({ ir.getFullPathName() })
                        && ! view->isInterestedInFileDrag ({ outside.getChildFile ("cover.png").getFullPathName() }),
                    "the window accepts models and impulse responses only");

            view->filesDropped ({ outside.getChildFile ("cover.png").getFullPathName(), model.getFullPathName(), ir.getFullPathName() }, 10, 10);
            settleLoop (300);

            const auto ampsFolder = FileLibrary::libraryFolder (FileLibrary::Kind::amps);
            const auto irsFolder = FileLibrary::libraryFolder (FileLibrary::Kind::cabs);
            report (ampsFolder.getChildFile ("Dropped Amp.nam").existsAsFile() && irsFolder.getChildFile ("Dropped Cab.wav").existsAsFile(),
                    "dropped files are copied into Amps and Cabs");
            report (! p.nam.hasModel() && p.loadedIrFile != irsFolder.getChildFile ("Dropped Cab.wav"), "...and nothing is loaded by itself");
            report (view->getPage() == MainView::Page::library, "the Library opens on what was dropped");

            auto& dropLib = view->getLibrary();
            report (dropLib.getSection() == FileLibrary::Kind::amps && dropLib.getList().getNumHighlighted() == 1
                        && dropLib.getList().getSelectedFile() == ampsFolder.getChildFile ("Dropped Amp.nam"),
                    "...with the new file highlighted and selected");

            view->showPage (MainView::Page::rig);
            p.unloadNamModel();
            setParam (p, "AMP_TYPE", 0.0f);
            view->getChain().select (PedalCatalog::ampItem);
            settle();
        }

        // NAM pedal: its page has a model slot and the list of the Pedals folder
        {
            FileLibrary::rootOverride().deleteRecursively();
            FileLibrary::ensureFolders();
            const auto pedalsFolder = FileLibrary::libraryFolder (FileLibrary::Kind::pedals);
            testModels.getChildFile ("test_wavenet.nam").copyFileTo (pedalsFolder.getChildFile ("Green Drive.nam"));
            testModels.getChildFile ("test_a2.nam").copyFileTo (pedalsFolder.getChildFile ("Fuzz Face.nam"));

            setParam (p, "CAP_ADDED", 1.0f);
            settle();

            view->getChain().select (PedalCatalog::captureType);
            settleLoop (200);
            auto* page = blocks3.getPedalPage();
            report (page != nullptr && page->getModelSlot() != nullptr && page->getBrowser() != nullptr, "the NAM pedal's page has a model slot and a list");
            report (page != nullptr && page->getTitle() == "NAM Pedal", "an empty NAM pedal is called NAM Pedal");
            report (page != nullptr && page->getBrowser()->isVisible() && page->getBrowser()->getKind() == FileLibrary::Kind::pedals
                        && page->getBrowser()->getFolder() == pedalsFolder && page->getBrowser()->getNumFiles() == 2,
                    "...the list shows the Pedals folder");
            save (*editor, dir.getChildFile ("ui_page_capture_empty.png"));

            if (page != nullptr && page->getModelSlot() != nullptr)
            {
                page->getBrowser()->onPick (pedalsFolder.getChildFile ("Green Drive.nam"));
                for (int i = 0; i < 300 && p.pedalNam[0].getStatus().state == NamEngine::Status::State::loading; ++i)
                    settleLoop (10);
                settleLoop (300);

                report (p.pedalNam[0].getFile() == pedalsFolder.getChildFile ("Green Drive.nam") && p.pedalNam[0].hasModel(),
                        "picking a line loads the capture into this pedal");
                report (! p.nam.hasModel(), "...and not into the amp");

                bool tileNamed = false;
                juce::String tileDetail;
                for (auto* tile : view->getChain().getStrip().pedals)
                    if (tile->getItem() == PedalCatalog::captureType)
                    {
                        tileNamed = tile->getTitle() == "Green Drive";
                        tileDetail = tile->getDetail();
                    }
                report (tileNamed, "the pedal's tile is named after its model");
                report (tileDetail == "Clean", "...and its second line is what the model says about itself (" + tileDetail + ")");
                report (page->getTitle() == "Green Drive" && page->getCategory().contains ("Microtubes"),
                        "the page carries the model's name and its gear (" + page->getTitle() + " / " + page->getCategory() + ")");
                save (*editor, dir.getChildFile ("ui_page_capture.png"));

                page->getModelSlot()->nextButton.triggerClick();
                settleLoop (100);   // a click is delivered by the message loop
                for (int i = 0; i < 300 && p.pedalNam[0].getStatus().state == NamEngine::Status::State::loading; ++i)
                    settleLoop (10);
                report (p.pedalNam[0].getFile() == pedalsFolder.getChildFile ("Green Drive.nam") ? false : p.pedalNam[0].getFile().existsAsFile(),
                        "the arrows step through the Pedals folder (" + p.pedalNam[0].getFile().getFileName() + ")");
            }

            setParam (p, "CAP_ADDED", 0.0f);
            p.unloadPedalModel (0);
            settle();
        }

        // NAM pedals from the picker: each one is a pedal named after its model, and there is no
        // small limit on how many can be in the chain
        {
            FileLibrary::rootOverride().deleteRecursively();
            FileLibrary::ensureFolders();
            const auto pedalsFolder = FileLibrary::libraryFolder (FileLibrary::Kind::pedals);
            testModels.getChildFile ("test_wavenet.nam").copyFileTo (pedalsFolder.getChildFile ("Green Drive.nam"));
            testModels.getChildFile ("test_a2.nam").copyFileTo (pedalsFolder.getChildFile ("Fuzz Face.nam"));

            auto& chainBar = view->getChain();
            chainBar.getAddButton().triggerClick();
            settleLoop (300);

            auto* picker = findFirst<PedalPicker> (*editor);
            report (picker != nullptr, "the + button opens the picker");

            if (picker != nullptr)
            {
                auto& library = picker->getLibrary();
                settleLoop (300);   // the metadata is read in the background
                report (library.getNumFiles() == 2 && library.getFile (0).getFileName() == "Fuzz Face.nam",
                        "the picker lists the Pedals folder (" + juce::String (library.getNumFiles()) + " files)");
                report (library.detailOf (pedalsFolder.getChildFile ("Green Drive.nam")).contains ("Microtubes"),
                        "...with what each model says about itself (" + library.detailOf (pedalsFolder.getChildFile ("Green Drive.nam")) + ")");
                save (*editor, dir.getChildFile ("ui_pedal_picker.png"));

                picker->getSearchBox().setText ("green", true);
                settleLoop (100);   // the editor reports its change from the message loop
                report (library.getNumFiles() == 1 && library.getFile (0).getFileName() == "Green Drive.nam", "the search field filters the list");
                picker->getSearchBox().setText ("", true);
                settleLoop (100);
                report (library.getNumFiles() == 2, "...and clearing it shows everything");

                // the picker has the filters of the Pedals section too
                {
                    using Facet = LibraryFilter::Facet;
                    report (picker->getFilterBar().getButtons().size() == 3 && ! picker->getFilterBar().getInUseButton().isVisible(),
                            "the picker has make, model and tone filters");

                    library.getFacetOptions (Facet::make);   // reads the metadata of every file
                    settleLoop (400);
                    const auto makes = library.getFacetOptions (Facet::make);
                    report (makes.size() == 2 && makes[0].count == 1 && makes[1].label == "Unknown",
                            "...with the makes of the Pedals folder (one has none: Unknown)");

                    library.toggleFilter (Facet::make, "somebody else");
                    report (library.getNumFiles() == 0, "a make nobody has leaves an empty list");
                    library.clearFilters();
                    report (library.getNumFiles() == 2, "...and Clear brings the pedals back");
                }

                picker->pickFile (pedalsFolder.getChildFile ("Green Drive.nam"));
                settleLoop (300);
                for (int i = 0; i < 300 && p.pedalNam[0].getStatus().state == NamEngine::Status::State::loading; ++i)
                    settleLoop (10);
                settleLoop (200);
            }

            report (findFirst<PedalPicker> (*editor) == nullptr, "picking a model closes the picker");
            report (p.apvts.getRawParameterValue ("CAP_ADDED")->load() > 0.5f && p.pedalNam[0].getFile().getFileName() == "Green Drive.nam"
                        && p.pedalNam[0].hasModel(),
                    "...adds a NAM pedal with that model");
            report (blocks3.getShownBlock() == PedalCatalog::makeItem (PedalCatalog::captureType, 0), "...and opens its page");

            juce::String tileTitle;
            for (auto* tile : chainBar.getStrip().pedals)
                if (tile->getItem() == PedalCatalog::captureType)
                    tileTitle = tile->getTitle();
            report (tileTitle == "Green Drive", "...named after the model (" + tileTitle + ")");

            // a second model is a second pedal, a copy of the same model too
            chainBar.addNamPedal (pedalsFolder.getChildFile ("Fuzz Face.nam"));
            chainBar.addNamPedal (pedalsFolder.getChildFile ("Green Drive.nam"));
            settleLoop (200);
            report (p.apvts.getRawParameterValue ("CAP_ADDED_2")->load() > 0.5f && p.apvts.getRawParameterValue ("CAP_ADDED_3")->load() > 0.5f
                        && p.pedalNam[1].getFile().getFileName() == "Fuzz Face.nam" && p.pedalNam[2].getFile().getFileName() == "Green Drive.nam",
                    "more NAM pedals take the next free copies, each with its own model");

            // past three copies: the chain keeps taking NAM pedals
            int added = 3;
            while (added < PedalCatalog::namCopies && chainBar.addNamPedal (pedalsFolder.getChildFile ("Green Drive.nam")))
                ++added;
            settleLoop (200);
            report (added == PedalCatalog::namCopies, "a fourth NAM pedal and beyond can be added (" + juce::String (added) + ")");

            int namTiles = 0;
            for (auto* tile : chainBar.getStrip().pedals)
                namTiles += PedalCatalog::typeOf (tile->getItem()) == PedalCatalog::captureType ? 1 : 0;
            report (namTiles == added, "...and every one is a tile in the chain (" + juce::String (namTiles) + ")");
            save (*editor, dir.getChildFile ("ui_many_nam_pedals.png"));

            report (! chainBar.addNamPedal (pedalsFolder.getChildFile ("Green Drive.nam")), "only when every NAM slot is used is another one refused");

            // removing a NAM pedal frees its slot and its model
            {
                BlockTile* second = nullptr;
                for (auto* tile : chainBar.getStrip().pedals)
                    if (PedalCatalog::copyOf (tile->getItem()) == 1 && PedalCatalog::typeOf (tile->getItem()) == PedalCatalog::captureType)
                        second = tile;

                report (second != nullptr, "the second NAM pedal has a tile");
                if (second != nullptr)
                {
                    chainBar.perform (second->getItem(), BlockAction::remove);
                    settleLoop (300);
                    report (p.apvts.getRawParameterValue ("CAP_ADDED_2")->load() < 0.5f && ! p.pedalNam[1].hasModel()
                                && p.pedalNam[1].getFile() == juce::File(),
                            "removing a NAM pedal unloads its model");
                }
            }

            // a pedal capture dropped on the window is filed under Pedals and shown in the Library, not added to the chain
            {
                auto text = pedalsFolder.getChildFile ("Green Drive.nam").loadFileAsString();
                text = text.replace ("\"gear_type\": \"amp\"", "\"gear_type\": \"pedal\"");
                const auto dropped = outside.getChildFile ("Dropped Pedal.nam");
                dropped.replaceWithText (text);

                const int before = chainBar.getStrip().pedals.size();
                view->filesDropped ({ dropped.getFullPathName() }, 10, 10);
                settleLoop (400);
                report (pedalsFolder.getChildFile ("Dropped Pedal.nam").existsAsFile(), "a dropped model whose gear type is pedal lands in Pedals");
                report (chainBar.getStrip().pedals.size() == before && view->getPage() == MainView::Page::library
                            && view->getLibrary().getSection() == FileLibrary::Kind::pedals
                            && view->getLibrary().getList().getSelectedFile().getFileName() == "Dropped Pedal.nam",
                        "...the chain stays as it is and the Library shows the new pedal capture");
                view->showPage (MainView::Page::rig);
                settle();
            }

            for (int copy = 0; copy < PedalCatalog::namCopies; ++copy)
            {
                setParam (p, PedalCatalog::addedId (PedalCatalog::makeItem (PedalCatalog::captureType, copy)), 0.0f);
                p.unloadPedalModel (copy);
            }
            view->getChain().select (PedalCatalog::ampItem);
            settle();
        }

        // The Library page: tabs in the header, four sections, actions for the selected file
        {
            FileLibrary::rootOverride().deleteRecursively();
            FileLibrary::ensureFolders();
            using Kind = FileLibrary::Kind;

            auto withGear = [&] (const juce::String& gear)
            {
                auto text = testModels.getChildFile ("test_wavenet.nam").loadFileAsString();
                return text.replace ("\"gear_type\": \"amp\"", "\"gear_type\": \"" + gear + "\"");
            };

            const auto ampsFolder = FileLibrary::libraryFolder (Kind::amps);
            const auto pedalsFolder = FileLibrary::libraryFolder (Kind::pedals);
            const auto cabsFolder = FileLibrary::libraryFolder (Kind::cabs);
            const auto otherFolder = FileLibrary::libraryFolder (Kind::other);

            ampsFolder.getChildFile ("Plexi.nam").replaceWithText (withGear ("amp"));
            pedalsFolder.getChildFile ("Green Drive.nam").replaceWithText (withGear ("pedal"));
            pedalsFolder.getChildFile ("Fuzz Face.nam").replaceWithText (withGear ("pedal"));
            otherFolder.getChildFile ("Rig in a box.nam").replaceWithText (withGear ("amp_cab"));

            {
                juce::WavAudioFormat wav;
                const auto ir = cabsFolder.getChildFile ("Cab 4x12.wav");
                std::unique_ptr<juce::FileOutputStream> out (ir.createOutputStream());
                if (out != nullptr)
                {
                    std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (out.get(), 48000.0, 1, 16, {}, 0));
                    if (writer != nullptr)
                    {
                        out.release();
                        juce::AudioBuffer<float> spike (1, 2400);
                        spike.clear();
                        spike.setSample (0, 0, 0.8f);
                        writer->writeFromAudioSampleBuffer (spike, 0, spike.getNumSamples());
                    }
                }
            }

            auto& chainBar = view->getChain();
            auto& libPage = view->getLibrary();

            report (view->getPage() == MainView::Page::rig && ! libPage.isVisible() && chainBar.isVisible(), "the Rig page shows at first");

            view->getLibraryTab().triggerClick();
            settleLoop (300);
            report (view->getPage() == MainView::Page::library && libPage.isVisible() && ! chainBar.isVisible() && ! blocks3.isVisible(),
                    "the Library tab shows the Library in place of the chain and the block page");
            report (view->getLibraryTab().getToggleState() && ! view->getRigTab().getToggleState(), "...and lights its tab");

            report (libPage.getSectionButton (Kind::amps).getCount() == 1 && libPage.getSectionButton (Kind::pedals).getCount() == 2
                        && libPage.getSectionButton (Kind::cabs).getCount() == 1 && libPage.getSectionButton (Kind::other).getCount() == 1,
                    "the sections show how many files they hold");

            auto& list = libPage.getList();
            libPage.showSection (Kind::amps);   // an earlier drop left the Library on Pedals

            // (nothing paints in these tests until a snapshot is taken: ask for the details now so they have been read by then)
            auto readDetails = [&]
            {
                for (int i = 0; i < list.getNumFiles(); ++i)
                    list.detailOf (list.getFile (i));
                settleLoop (400);
            };
            readDetails();
            report (libPage.getSection() == Kind::amps && list.getNumFiles() == 1 && list.getFile (0).getFileName() == "Plexi.nam",
                    "the Amps section lists the Amps folder");
            report (! libPage.getPrimaryButton().isEnabled(), "no file selected: the actions are off");

            // Load to amp
            list.selectFile (ampsFolder.getChildFile ("Plexi.nam"));
            settleLoop (100);
            report (libPage.getPrimaryButton().isEnabled() && libPage.getPrimaryButton().getButtonText() == "Load to amp"
                        && ! libPage.getSecondaryButton().isVisible(),
                    "selecting an amp model offers Load to amp");
            save (*editor, dir.getChildFile ("ui_library_amps.png"));

            libPage.getPrimaryButton().triggerClick();
            settleLoop (300);
            waitForModel();
            report (p.nam.getFile() == ampsFolder.getChildFile ("Plexi.nam") && p.nam.hasModel()
                        && p.apvts.getRawParameterValue ("AMP_TYPE")->load() > 0.5f,
                    "Load to amp loads the model and switches the amp to NAM");
            report (view->getPage() == MainView::Page::library, "...and the Library stays open");

            // Pedals: Add to chain
            libPage.getSectionButton (Kind::pedals).triggerClick();
            settleLoop (300);
            report (libPage.getSection() == Kind::pedals && list.getNumFiles() == 2 && list.getKind() == Kind::pedals,
                    "the Pedals section lists the Pedals folder");

            readDetails();
            list.selectFile (pedalsFolder.getChildFile ("Green Drive.nam"));
            settleLoop (100);
            report (libPage.getPrimaryButton().getButtonText() == "Add to chain", "selecting a pedal offers Add to chain");
            save (*editor, dir.getChildFile ("ui_library_pedals.png"));

            libPage.getPrimaryButton().triggerClick();
            settleLoop (500);
            report (view->getPage() == MainView::Page::rig && p.apvts.getRawParameterValue ("CAP_ADDED")->load() > 0.5f
                        && p.pedalNam[0].getFile() == pedalsFolder.getChildFile ("Green Drive.nam"),
                    "Add to chain puts a NAM pedal named after the model into the chain and shows the Rig");
            report (blocks3.getShownBlock() == PedalCatalog::makeItem (PedalCatalog::captureType, 0), "...on its page");

            // Cabs: Load to cab
            view->getLibraryTab().triggerClick();
            settleLoop (300);
            libPage.getSectionButton (Kind::cabs).triggerClick();
            settleLoop (300);
            report (list.getNumFiles() == 1, "the Cabs section lists the impulse responses");
            list.selectFile (cabsFolder.getChildFile ("Cab 4x12.wav"));
            settleLoop (100);
            report (libPage.getPrimaryButton().getButtonText() == "Load to cab", "selecting an IR offers Load to cab");
            libPage.getPrimaryButton().triggerClick();
            settleLoop (400);
            report (p.loadedIrFile == cabsFolder.getChildFile ("Cab 4x12.wav"), "Load to cab loads the impulse response");

            // Other: both actions
            libPage.getSectionButton (Kind::other).triggerClick();
            settleLoop (300);
            list.selectFile (otherFolder.getChildFile ("Rig in a box.nam"));
            settleLoop (100);
            report (libPage.getSecondaryButton().isVisible() && libPage.getSecondaryButton().isEnabled()
                        && libPage.getPrimaryButton().getButtonText() == "Load to amp",
                    "Other models offer Load to amp and Add to chain");

            // search
            libPage.getSectionButton (Kind::pedals).triggerClick();
            settleLoop (300);
            libPage.getSearchBox().setText ("fuzz", true);
            settleLoop (100);
            report (list.getNumFiles() == 1 && list.getFile (0).getFileName() == "Fuzz Face.nam", "the search field filters the open section");
            libPage.getSearchBox().setText ("", true);
            settleLoop (100);
            report (list.getNumFiles() == 2, "...and clearing it brings the files back");

            // rename follows into the pedal that uses the file; delete and drop work on the list
            {
                bool renamedOk = list.renameFile (pedalsFolder.getChildFile ("Green Drive.nam"), "Green Drive MkII").wasOk();
                settleLoop (500);
                report (renamedOk && pedalsFolder.getChildFile ("Green Drive MkII.nam").existsAsFile()
                            && p.pedalNam[0].getFile() == pedalsFolder.getChildFile ("Green Drive MkII.nam"),
                        "renaming a model that a NAM pedal uses keeps the pedal on it");

                // Edit: a dialog in the look of the app changes the name and what the file says about itself
                {
                    list.selectFile (pedalsFolder.getChildFile ("Fuzz Face.nam"));
                    settleLoop (100);
                    report (libPage.getRenameButton().getButtonText() == "Edit" && libPage.getRenameButton().isEnabled(),
                            "a model can be edited (the button reads Edit)");

                    libPage.getRenameButton().triggerClick();
                    settleLoop (100);
                    auto* dialog = findFirst<FormDialog> (*editor);
                    report (dialog != nullptr && dialog->isVisible() && dialog->getEditor ("make") != nullptr
                                && dialog->getChips ("type") != nullptr && dialog->getChips ("type")->getValue() == "pedal",
                            "Edit opens a dialog inside the app with the name, make, model, type and tone");

                    if (dialog != nullptr)
                    {
                        save (*editor, dir.getChildFile ("ui_edit_dialog.png"));

                        // a name in use is refused inside the dialog, which stays open
                        dialog->getEditor ("name")->setText ("Green Drive MkII", false);
                        dialog->getOkButton().triggerClick();
                        settleLoop (100);
                        report (findFirst<FormDialog> (*editor) == dialog && dialog->getError().isNotEmpty(),
                                "a name that is taken shows an error and keeps the dialog open");
                        save (*editor, dir.getChildFile ("ui_edit_dialog_error.png"));

                        dialog->getEditor ("name")->setText ("Fuzz Face MkII", false);
                        dialog->getEditor ("make")->setText ("Dunlop", false);
                        dialog->getEditor ("model")->setText ("Fuzz Face", false);
                        dialog->getChips ("tone")->pick (3);   // hi gain
                        dialog->getOkButton().triggerClick();
                        for (int tries = 0; tries < 40 && findFirst<FormDialog> (*editor) != nullptr; ++tries)
                            settleLoop (50);   // the folder is watched in the background: a busy machine takes longer
                        settleLoop (200);

                        const auto edited = NamMetadata::read (pedalsFolder.getChildFile ("Fuzz Face MkII.nam"));
                        report (findFirst<FormDialog> (*editor) == nullptr, "saving closes the dialog");
                        report (! pedalsFolder.getChildFile ("Fuzz Face.nam").exists() && edited.found && edited.make == "Dunlop"
                                    && edited.model == "Fuzz Face" && edited.toneType == "hi_gain" && edited.gearType == "pedal",
                                "...renames the file and writes make, model and tone into its metadata");
                        report (list.getNumFiles() == 2 && list.getFile (0).getFileName() == "Fuzz Face MkII.nam"
                                    && list.detailOf (list.getFile (0)).contains ("Dunlop"),
                                "...and the list shows the new name and details: " + list.detailOf (list.getFile (0)));
                    }

                    // Escape cancels, a confirmation dialog deletes only when confirmed
                    libPage.getDeleteButton().triggerClick();
                    settleLoop (100);
                    dialog = findFirst<FormDialog> (*editor);
                    report (dialog != nullptr, "Delete asks first, in a dialog of the app");
                    if (dialog != nullptr)
                    {
                        dialog->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
                        settleLoop (100);
                        report (findFirst<FormDialog> (*editor) == nullptr && list.getNumFiles() == 2, "Escape cancels and nothing is deleted");
                    }
                }

                const auto dropped = outside.getChildFile ("Fresh Fuzz.nam");
                dropped.replaceWithText (withGear ("pedal"));
                report (list.isInterestedInFileDrag ({ dropped.getFullPathName() }) && list.isInterestedInFileDrag ({ cabsFolder.getChildFile ("Cab 4x12.wav").getFullPathName() })
                            && ! list.isInterestedInFileDrag ({ outside.getChildFile ("cover.png").getFullPathName() }),
                        "the Library accepts models and impulse responses (it sorts them), nothing else");
                list.filesDropped ({ dropped.getFullPathName() }, 0, 0);
                settleLoop (100);
                report (list.getNumFiles() == 3 && libPage.getSectionButton (Kind::pedals).getCount() == 3, "a dropped file is added to the section and counted");

                // the same file again: the Library asks before it makes a second copy
                list.filesDropped ({ dropped.getFullPathName() }, 0, 0);
                settleLoop (100);
                auto* again = findFirst<FormDialog> (*editor);
                report (again != nullptr && list.getNumFiles() == 3, "dropping a file that is in the library already asks first");
                if (again != nullptr)
                {
                    again->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
                    settleLoop (100);
                    report (findFirst<FormDialog> (*editor) == nullptr && list.getNumFiles() == 3, "Cancel adds nothing");
                }

                list.filesDropped ({ dropped.getFullPathName() }, 0, 0);
                settleLoop (100);
                again = findFirst<FormDialog> (*editor);
                if (again != nullptr)
                {
                    again->getOkButton().triggerClick();
                    settleLoop (100);
                    report (list.getNumFiles() == 4, "Add anyway makes a numbered copy");

                    for (int i = list.getNumFiles(); --i >= 0;)
                        if (list.getFile (i).getFileName() != "Fresh Fuzz.nam" && list.getFile (i).getFileName().startsWith ("Fresh Fuzz"))
                            list.deleteFile (list.getFile (i));
                }

                // a whole pack can be deleted at once
                {
                    const int baseline = list.getNumFiles();
                    const auto src1 = outside.getChildFile ("Pack One.nam"), src2 = outside.getChildFile ("Pack Two.nam");
                    testModels.getChildFile ("test_wavenet.nam").copyFileTo (src1);
                    testModels.getChildFile ("test_a2.nam").copyFileTo (src2);
                    FileLibrary::importFile (src1, Kind::pedals, "Doomed Pack");
                    FileLibrary::importFile (src2, Kind::pedals, "Doomed Pack");
                    list.rescan();
                    report (list.getNumFiles() == baseline + 2, "a pack's files are listed (" + juce::String (list.getNumFiles()) + ")");

                    const auto old = FileLibrary::useTrash();
                    FileLibrary::useTrash() = false;
                    report (list.deletePack ("Doomed Pack") == 0 && list.getNumFiles() == baseline
                                && ! pedalsFolder.getChildFile ("Doomed Pack").exists(),
                            "deleting a pack removes its files and its folder");
                    FileLibrary::useTrash() = old;
                }

                // a pack can be renamed: its folder moves, the files keep their names, users of a file are told
                {
                    const int baseline = list.getNumFiles();
                    const auto src1 = outside.getChildFile ("Ren One.nam"), src2 = outside.getChildFile ("Ren Two.nam");
                    testModels.getChildFile ("test_wavenet.nam").copyFileTo (src1);
                    testModels.getChildFile ("test_a2.nam").copyFileTo (src2);
                    FileLibrary::importFile (src1, Kind::pedals, "Rename Me");
                    FileLibrary::importFile (src2, Kind::pedals, "Taken Name");
                    FileLibrary::importFile (src1, Kind::pedals, "Rename Me", true);
                    list.rescan();

                    const auto pageOnRenamed = list.onRenamed;
                    std::vector<std::pair<juce::File, juce::File>> renames;
                    list.onRenamed = [&renames] (const juce::File& a, const juce::File& b) { renames.emplace_back (a, b); };

                    report (list.renamePack ("Rename Me", "  ").failed(), "a pack needs a name");
                    report (list.renamePack ("Rename Me", "Taken Name").failed()
                                && pedalsFolder.getChildFile ("Rename Me").isDirectory(),
                            "a pack cannot take the name of another one");
                    const auto renamedResult = list.renamePack ("Rename Me", "Renamed Pack");
                    report (renamedResult.wasOk()
                                && pedalsFolder.getChildFile ("Renamed Pack").isDirectory()
                                && ! pedalsFolder.getChildFile ("Rename Me").exists()
                                && list.getNumFiles() == baseline + 3,
                            "renaming a pack moves its folder and keeps its files " + renamedResult.getErrorMessage()
                                + " (" + juce::String (list.getNumFiles() - baseline) + " files)");
                    report (renames.size() == 2 && renames[0].second.isAChildOf (pedalsFolder.getChildFile ("Renamed Pack"))
                                && renames[0].second.getFileName() == renames[0].first.getFileName(),
                            "...and tells the users of the files where they went");

                    list.onRenamed = pageOnRenamed;

                    const auto old = FileLibrary::useTrash();
                    FileLibrary::useTrash() = false;
                    list.deletePack ("Renamed Pack");
                    list.deletePack ("Taken Name");
                    FileLibrary::useTrash() = old;
                    report (list.getNumFiles() == baseline, "the renamed pack can be deleted again");
                }

                // Tidy up works in the background and shows it
                libPage.askTidy();
                report (libPage.isBusy(), "Tidy up shows that it is working");
                settleLoop (1500);
                auto* tidy = findFirst<FormDialog> (*editor);
                report (! libPage.isBusy() && tidy != nullptr, "...and then reports what it found");
                if (tidy != nullptr)
                {
                    tidy->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
                    settleLoop (100);
                }

                report (list.deleteFile (pedalsFolder.getChildFile ("Fresh Fuzz.nam")) && list.getNumFiles() == 2
                            && libPage.getSectionButton (Kind::pedals).getCount() == 2,
                        "deleting a file updates the list and the count");
            }

            // Filters: make, model, tone and type for models, rate, length and channels for impulse responses
            {
                using Facet = LibraryFilter::Facet;
                using Sort = LibraryFilter::Sort;

                auto withMeta = [&] (const juce::String& make, const juce::String& model, const juce::String& tone)
                {
                    auto text = testModels.getChildFile ("test_wavenet.nam").loadFileAsString();
                    return text.replace ("\"gear_make\": \"Darkglass Electronics\"", "\"gear_make\": \"" + make + "\"")
                               .replace ("\"gear_model\": \"Microtubes 900 v2\"", "\"gear_model\": \"" + model + "\"")
                               .replace ("\"tone_type\": \"clean\"", "\"tone_type\": \"" + tone + "\"");
                };

                ampsFolder.getChildFile ("Plexi Crunch.nam").replaceWithText (withMeta ("Marshall", "Plexi", "crunch"));
                ampsFolder.getChildFile ("Twin.nam").replaceWithText (withMeta ("Fender", "Twin Reverb", "clean"));
                ampsFolder.getChildFile ("Deluxe.nam").replaceWithText (withMeta ("Fender", "Deluxe Reverb", "crunch"));
                ampsFolder.getChildFile ("Mystery.nam").replaceWithText ("{\"version\": \"0.5.4\", \"weights\": [0]}");

                auto writeIr = [&] (const juce::String& name, double rate, int channels, int samples)
                {
                    juce::WavAudioFormat wav;
                    std::unique_ptr<juce::FileOutputStream> out (cabsFolder.getChildFile (name).createOutputStream());
                    if (out == nullptr)
                        return;

                    std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (out.get(), rate, (unsigned int) channels, 16, {}, 0));
                    if (writer == nullptr)
                        return;

                    out.release();
                    juce::AudioBuffer<float> spike (channels, samples);
                    spike.clear();
                    spike.setSample (0, 0, 0.8f);
                    writer->writeFromAudioSampleBuffer (spike, 0, samples);
                };
                writeIr ("Hall.wav", 44100.0, 2, 26460);   // 600 ms, stereo

                auto names = [&]
                {
                    juce::StringArray result;
                    for (int i = 0; i < list.getNumFiles(); ++i)
                        result.add (list.getFile (i).getFileNameWithoutExtension());
                    return result.joinIntoString (", ");
                };

                auto optionText = [&] (Facet facet)
                {
                    juce::StringArray result;
                    for (const auto& o : list.getFacetOptions (facet))
                        result.add (o.label + " " + juce::String (o.count));
                    return result.joinIntoString (", ");
                };

                libPage.getSectionButton (Kind::amps).triggerClick();
                settleLoop (400);
                optionText (Facet::make);   // asks for every file: the metadata is read in the background
                settleLoop (600);

                auto& bar = libPage.getFilterBar();
                report (list.getNumFiles() == 5 && bar.getButtons().size() == 4, "the Amps bar offers make, model, tone and type");
                report (optionText (Facet::make) == "Darkglass Electronics 1, Fender 2, Marshall 1, Unknown 1",
                        "make choices with their counts, Unknown last (" + optionText (Facet::make) + ")");
                report (optionText (Facet::tone) == "Clean 2, Crunch 2, Unknown 1", "tone choices are prettified (" + optionText (Facet::tone) + ")");
                report (optionText (Facet::type) == "Amp 4, Unknown 1", "type choices (" + optionText (Facet::type) + ")");

                // OR inside a facet
                list.toggleFilter (Facet::make, "fender");
                settleLoop (50);
                report (list.getNumFiles() == 2, "one make narrows the list (" + names() + ")");
                list.toggleFilter (Facet::make, "marshall");
                settleLoop (50);
                report (list.getNumFiles() == 3, "a second make adds its files: filters of one facet are OR-ed (" + names() + ")");
                report (bar.getButtons()[0]->getCaption().contains ("2") && bar.getClearButton().isVisible(),
                        "...the button counts them and Clear appears (" + bar.getButtons()[0]->getCaption() + ")");

                // AND between facets
                list.toggleFilter (Facet::tone, "crunch");
                settleLoop (50);
                report (list.getNumFiles() == 2 && names() == "Deluxe, Plexi Crunch",
                        "filters of different facets are AND-ed (" + names() + ")");
                report (optionText (Facet::model) == "Deluxe Reverb 1, Plexi 1",
                        "model choices narrow to what the other filters leave (" + optionText (Facet::model) + ")");
                report (optionText (Facet::tone) == "Clean 1, Crunch 2", "...and a facet counts without its own filter (" + optionText (Facet::tone) + ")");

                // with the search
                libPage.getSearchBox().setText ("marshall", true);
                settleLoop (100);
                report (list.getNumFiles() == 1 && list.getFile (0).getFileName() == "Plexi Crunch.nam", "the search and the filters are AND-ed");
                save (*editor, dir.getChildFile ("ui_library_filters.png"));
                libPage.getSearchBox().setText ("", true);
                settleLoop (100);

                // models of a make that is no longer wanted are dropped
                list.clearFilters();
                list.toggleFilter (Facet::make, "fender");
                list.toggleFilter (Facet::model, "twin reverb");
                report (list.getNumFiles() == 1 && list.getFile (0).getFileName() == "Twin.nam", "a model narrows within its make");
                list.setFilter (Facet::make, { "marshall" });
                report (list.getFilter().count (Facet::model) == 0 && list.getNumFiles() == 1,
                        "changing the make drops a model that does not fit it (" + names() + ")");

                // the options panel
                {
                    list.clearFilters();
                    FilterOptionsPanel panel (list, Facet::make);
                    report (panel.getNumOptions() == 4 && panel.getOption (1).label == "Fender", "the panel lists the choices");
                    panel.toggleRow (1);
                    report (list.getFilter().has (Facet::make, "fender") && list.getNumFiles() == 2, "ticking a choice filters at once");
                    panel.toggleRow (1);
                    report (list.getNumFiles() == 5, "...and un-ticking brings the files back");
                }

                // order
                list.clearFilters();
                list.setSort (Sort::make);
                report (list.getNumFiles() == 5 && list.getFile (0).getFileName() == "Plexi.nam" && list.getFile (4).getFileName() == "Mystery.nam",
                        "sorted by make, files without one last (" + names() + ")");
                report (bar.getSortButton().getCaption() == juce::String ("Sort") + juce::String (juce::CharPointer_UTF8 (" \xc2\xb7 ")) + "Make",
                        "the sort button names the order");
                ampsFolder.getChildFile ("Twin.nam").setLastModificationTime (juce::Time::getCurrentTime() + juce::RelativeTime::minutes (30));
                list.setSort (Sort::newest);
                list.rescan();
                report (list.getFile (0).getFileName() == "Twin.nam", "sorted by newest (" + names() + ")");
                list.setSort (Sort::name);

                // in use
                if (list.isLoaded && list.isLoaded (ampsFolder.getChildFile ("Plexi.nam")))
                {
                    list.setOnlyInUse (true);
                    report (list.getNumFiles() == 1 && list.getFile (0).getFileName() == "Plexi.nam", "\"in use\" keeps what is loaded");
                    report (bar.getInUseButton().isActive(), "...and lights its switch");
                    list.setOnlyInUse (false);
                }

                // Pedals offer three facets, Other starts with the type
                libPage.getSectionButton (Kind::pedals).triggerClick();
                settleLoop (300);
                report (bar.getButtons().size() == 3, "Pedals offer make, model and tone");
                libPage.getSectionButton (Kind::other).triggerClick();
                settleLoop (300);
                report (bar.getButtons().size() == 4 && bar.getButtons()[0]->getCaption() == "Type", "Other starts with the type");

                // Cabs: rate, length, channels
                list.toggleFilter (Facet::make, "x");
                libPage.getSectionButton (Kind::cabs).triggerClick();
                settleLoop (300);
                report (! list.getFilter().isActive() && bar.getButtons().size() == 3, "another section starts without filters");
                report (optionText (Facet::rate) == "44.1 kHz 1, 48 kHz 1", "IR rates (" + optionText (Facet::rate) + ")");
                report (optionText (Facet::length) == "Short (under 100 ms) 1, Long (over 400 ms) 1", "IR lengths (" + optionText (Facet::length) + ")");
                report (optionText (Facet::channels) == "Mono 1, Stereo 1", "IR channels (" + optionText (Facet::channels) + ")");
                list.toggleFilter (Facet::length, "long");
                report (list.getNumFiles() == 1 && list.getFile (0).getFileName() == "Hall.wav", "an IR filter narrows the list (" + names() + ")");
                list.clearFilters();
                list.setSort (Sort::length);
                report (names() == "Cab 4x12, Hall", "IRs sort by length (" + names() + ")");
                list.setSort (Sort::name);
                list.toggleFilter (Facet::rate, "44100");
                list.toggleFilter (Facet::rate, "48000");
                report (list.getNumFiles() == 2, "several rates at once");
                save (*editor, dir.getChildFile ("ui_library_filters_cabs.png"));

                // the popover of a facet
                list.clearFilters();
                bar.showOptions (Facet::rate, *bar.getButtons()[0]);
                settleLoop (300);
                report (findFirst<FilterOptionsPanel> (*editor) != nullptr, "a facet button opens its choices in a call-out");
                if (auto* panel = findFirst<FilterOptionsPanel> (*editor))
                    panel->toggleRow (0);
                settleLoop (100);
                save (*editor, dir.getChildFile ("ui_library_filter_popover.png"));
                if (auto* box = findFirst<juce::CallOutBox> (*editor))
                    box->dismiss();
                settleLoop (200);

                libPage.getSectionButton (Kind::pedals).triggerClick();
                settleLoop (300);
            }

            // Settings opens over the Library and gives it back
            view->getGearButton().triggerClick();
            settleLoop (300);
            report (blocks3.getOverlayKind() == BlockEditor::Overlay::settings && ! libPage.isVisible() && blocks3.isVisible(),
                    "Settings opens over the Library");
            view->getGearButton().triggerClick();
            settleLoop (300);
            report (view->getPage() == MainView::Page::library && libPage.isVisible() && ! blocks3.isVisible(), "...and closing it shows the Library again");

            view->getRigTab().triggerClick();
            settleLoop (300);
            report (view->getPage() == MainView::Page::rig && chainBar.isVisible() && blocks3.isVisible() && ! libPage.isVisible(),
                    "the Rig tab brings the chain back");

            p.unloadNamModel();
            setParam (p, "AMP_TYPE", 0.0f);
            for (int copy = 0; copy < PedalCatalog::namCopies; ++copy)
            {
                setParam (p, PedalCatalog::addedId (PedalCatalog::makeItem (PedalCatalog::captureType, copy)), 0.0f);
                p.unloadPedalModel (copy);
            }
            view->getChain().select (PedalCatalog::ampItem);
            settle();
        }

        FileLibrary::rootOverride().deleteRecursively();
        outside.deleteRecursively();
    }

    //==========================================================================
    // Tuner: the footer button opens it, the processor collects input only while it is open.
    if (! wanted ("pages"))
    {
    }
    else if (auto* view = findFirst<MainView> (*editor); view != nullptr)
    {
        auto& blocks2 = view->getBlocks();
        auto& footer = view->getFooter();

        // feeds a sine of `freq` straight into the processor, continuing the phase between calls
        long position = 0;
        auto feedTone = [&] (double freq, int numBlocks)
        {
            juce::MidiBuffer midi;
            for (int b = 0; b < numBlocks; ++b)
            {
                juce::AudioBuffer<float> buf (2, 512);
                for (int i = 0; i < 512; ++i)
                {
                    const float v = 0.25f * (float) std::sin (juce::MathConstants<double>::twoPi * freq * (double) (position + i) / 48000.0);
                    buf.setSample (0, i, v);
                    buf.setSample (1, i, v);
                }
                position += 512;
                p.processBlock (buf, midi);
            }
        };

        report (! p.isTunerActive(), "the tuner is off at first");

        footer.getTunerButton().triggerClick();
        settleLoop (100);
        auto* tuner = dynamic_cast<TunerView*> (blocks2.getOverlay());
        report (tuner != nullptr && blocks2.getOverlayKind() == BlockEditor::Overlay::tuner, "the Tuner button opens the tuner");
        report (p.isTunerActive(), "...and switches the tuner input on");
        report (footer.getTunerButton().getToggleState(), "...and the button stays lit");
        report (! blocks2.getAmpPage().isVisible(), "...and the block page steps aside");

        if (tuner != nullptr)
        {
            save (*editor, dir.getChildFile ("ui_tuner_idle.png"));
            report (! tuner->hasPitch(), "without sound the tuner shows no note");

            for (int i = 0; i < 6; ++i)
            {
                feedTone (196.0, 3);
                settleLoop (40);
            }
            settleLoop (200);
            report (tuner->hasPitch() && tuner->getNoteName() == "G" && tuner->getOctave() == 3, "a 196 Hz string shows G3: " + tuner->getNoteName() + juce::String (tuner->getOctave()));
            report (std::abs (tuner->getCents()) < 2.0f && tuner->isInTune(), "...in tune (" + juce::String (tuner->getCents(), 2) + " cents)");
            report (std::abs (tuner->getFrequency() - 196.0f) < 0.5f, "...at " + juce::String (tuner->getFrequency(), 2) + " Hz");
            save (*editor, dir.getChildFile ("ui_tuner_in_tune.png"));

            // 25 cents flat of A2
            const double flatA = 110.0 * std::pow (2.0, -25.0 / 1200.0);
            for (int i = 0; i < 8; ++i)
            {
                feedTone (flatA, 3);
                settleLoop (40);
            }
            settleLoop (200);
            report (tuner->getNoteName() == "A" && tuner->getOctave() == 2 && std::abs (tuner->getCents() + 25.0f) < 3.0f && ! tuner->isInTune(),
                    "a flat string shows its note and how far off it is: " + tuner->getNoteName() + juce::String (tuner->getOctave()) + " " + juce::String (tuner->getCents(), 1));
            save (*editor, dir.getChildFile ("ui_tuner_flat.png"));

            report (p.isTunerMuted() && tuner->getMuteSwitch().getToggleState(), "the tuner opens muted the first time");
            save (*editor, dir.getChildFile ("ui_tuner_muted.png"));
            tuner->getMuteSwitch().triggerClick();
            settleLoop (50);
            report (! p.isTunerMuted() && ! p.getTunerMuteDefault(), "the Mute switch lifts the mute and remembers that");

            // the string stops: after a moment the note goes away
            settleLoop (1800);
            report (! tuner->hasPitch(), "the note goes away once the sound has stopped");
        }

        // a click on a block closes the tuner and switches everything off
        view->getChain().select (PedalCatalog::ampItem);
        settleLoop (100);
        report (blocks2.getOverlayKind() == BlockEditor::Overlay::none && blocks2.getAmpPage().isVisible(), "clicking a block closes the tuner");
        report (! p.isTunerActive() && ! p.isTunerMuted(), "...switches the tuner input off and lifts the mute");
        report (! footer.getTunerButton().getToggleState(), "...and the Tuner button is not lit any more");

        // the button closes it too
        footer.getTunerButton().triggerClick();
        settleLoop (100);
        footer.getTunerButton().triggerClick();
        settleLoop (100);
        report (blocks2.getOverlayKind() == BlockEditor::Overlay::none && ! p.isTunerActive(), "the Tuner button toggles the tuner");

        // the mute switch was turned off by the user: it stays off the next time
        footer.getTunerButton().triggerClick();
        settleLoop (100);
        report (p.isTunerActive() && ! p.isTunerMuted(), "the tuner opens unmuted once the user turned the mute off");
        footer.getTunerButton().triggerClick();
        settleLoop (100);
        p.setTunerMuteDefault (true);
    }
    else
    {
        report (false, "the editor has a main view for the tuner");
    }

    //==========================================================================
    // Settings page: opened by the gear, closed by the gear or a block.
    if (! wanted ("pages"))
    {
    }
    else if (auto* view = findFirst<MainView> (*editor); view != nullptr)
    {
        auto& blocks2 = view->getBlocks();
        report (! view->getMinimiseButton().isVisible() && ! view->getCloseButton().isVisible(),
                "no window buttons without a standalone window (plugin in a DAW)");
        report (blocks2.getOverlayKind() == BlockEditor::Overlay::none, "no overlay page at first");

        {
            auto& button = view->getUpdateButton();
            report (! button.isVisible(), "no Update button while there is nothing to install");

            Updates::Status status { Updates::State::available, "9.1.0", 0, {}, true };
            p.updates->setStatus (status);
            settleLoop (150);
            report (button.isVisible() && button.isClickable() && button.getButtonText() == "Update", "a newer release shows the Update button");
            report (! button.getBounds().intersects (view->getSearchButton().getBounds())
                    && button.getScreenBounds().getRight() < findFirst<PresetBar> (*editor)->getPrevButton().getScreenX(), "...between the search and the presets");
            save (*editor, dir.getChildFile ("ui_update.png"));

            button.triggerClick();
            settleLoop (100);
            auto* dialog = findFirst<FormDialog> (*editor);
            report (dialog != nullptr, "...and a click says what will happen first");
            save (*editor, dir.getChildFile ("ui_update_dialog.png"));
            if (dialog != nullptr)
                dialog->getCancelButton().triggerClick();
            settleLoop (400);

            status.state = Updates::State::downloading;
            status.percent = 41;
            p.updates->setStatus (status);
            settleLoop (150);
            report (button.getButtonText() == "41 %" && ! button.isClickable(), "the button shows how far the download is");
            save (*editor, dir.getChildFile ("ui_update_download.png"));
            status.state = Updates::State::installed;
            p.updates->setStatus (status);
            settleLoop (150);
            report (button.getButtonText() == "Restart" && button.getTooltip().contains ("DAW"), "in a DAW the last step is a restart");
            p.updates->setStatus ({});
            settleLoop (150);
            report (! button.isVisible(), "...and without news it is gone again");
        }

        view->getGearButton().triggerClick();
        settleLoop (100);
        auto* settings = dynamic_cast<SettingsPage*> (blocks2.getOverlay());
        report (settings != nullptr && blocks2.getOverlayKind() == BlockEditor::Overlay::settings, "the gear opens the Settings page");
        report (view->getGearButton().getToggleState(), "...and the gear stays lit");
        report (! blocks2.getAmpPage().isVisible(), "...and the block page steps aside");
        report (! view->getChain().isVisible() && blocks2.getY() == view->getChain().getY(),
                "...and the page also takes the chain strip's place (full window)");
        report (settings != nullptr && ! settings->hasAudioSelector(), "inside a plugin the host owns the audio device: no device selector");
        report (settings != nullptr && settings->getAudioInfo().contains ("kHz"), "the Settings page shows the audio device: " + (settings != nullptr ? settings->getAudioInfo() : juce::String()));
        save (*editor, dir.getChildFile ("ui_settings_plugin.png"));

        if (settings != nullptr)
        {
            settings->getReferenceSlider().setValue (432.0, juce::sendNotificationSync);
            report (std::abs (p.getTunerReferenceHz() - 432.0f) < 0.01f, "the reference pitch slider sets the tuner's A4");

            juce::MemoryBlock state;
            p.getStateInformation (state);
            p.setTunerReferenceHz (440.0f);
            p.setStateInformation (state.getData(), (int) state.getSize());
            report (std::abs (p.getTunerReferenceHz() - 432.0f) < 0.01f, "...and it is saved with the session");
            p.setTunerReferenceHz (440.0f);
        }

        view->getGearButton().triggerClick();
        settleLoop (100);
        report (blocks2.getOverlayKind() == BlockEditor::Overlay::none && blocks2.getAmpPage().isVisible(), "the gear closes the Settings page again");
        report (view->getChain().isVisible() && blocks2.getY() > view->getChain().getY(), "...and the chain strip is back");

        // the Done button inside the page closes it too
        view->getGearButton().triggerClick();
        settleLoop (100);
        if (auto* page = dynamic_cast<SettingsPage*> (blocks2.getOverlay()))
        {
            page->getDoneButton().triggerClick();
            settleLoop (100);
        }
        report (blocks2.getOverlayKind() == BlockEditor::Overlay::none && view->getChain().isVisible(), "the Done button closes the Settings page");

        view->getGearButton().triggerClick();
        settleLoop (100);
        view->getChain().select (PedalCatalog::ampItem);
        settleLoop (100);
        report (blocks2.getOverlayKind() == BlockEditor::Overlay::none && blocks2.getAmpPage().isVisible(), "clicking a block closes the Settings page");
    }
    else
    {
        report (false, "the editor has a main view");
    }

    editor.reset();

    // The standalone window: its hooks add the window buttons and the audio device selector.
    if (wanted ("pages"))
    {
        int minimised = 0, toggled = 0, closed = 0;
        juce::AudioDeviceManager deviceManager;

        auto& hooks = StandaloneHooks::controller();
        hooks.minimise       = [&] { ++minimised; };
        hooks.toggleMaximise = [&] { ++toggled; };
        hooks.close          = [&] { ++closed; };
        hooks.isMaximised    = [&] { return toggled % 2 == 1; };
        hooks.deviceManager  = [&] { return &deviceManager; };

        for (auto id : { "GATE", "BOOST", "CHORUS", "DELAY", "REVERB" })
            setParam (p, juce::String (id) + "_ADDED", 1.0f);
        p.setOutputMuted (true);

        std::unique_ptr<juce::AudioProcessorEditor> standalone (p.createEditor());
        juce::MessageManager::getInstance()->runDispatchLoopUntil (300);

        if (auto* view = findFirst<MainView> (*standalone))
        {
            // muted start: the banner, the speaker button and the Space key
            auto& footer = view->getFooter();
            auto& mute = footer.getMuteButton();

            auto* firstRun = dynamic_cast<SetupPage*> (view->getBlocks().getOverlay());
            report (firstRun != nullptr && ! view->getMuteBanner().isVisible(), "the first start opens the setup");
            if (firstRun != nullptr)
                firstRun->getSkipButton().triggerClick();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (200);
            report (view->getBlocks().getOverlay() == nullptr && p.isSetupDone() && p.isOutputMuted(), "Skip closes it for good and leaves the sound off");
            report (view->getMuteBanner().isVisible() && mute.isVisible() && mute.getToggleState(), "a muted start shows the banner and lights the speaker button");
            report (mute.getBounds().getCentreY() == footer.outMeter.getY() + footer.outMeter.getLinesCentreY()
                        && mute.getRight() < footer.outMeter.getX(),
                    "the speaker button is centred on the Out slider and level bar");
            {
                const auto glyph = Icons::speaker (false).line.getBounds(), crossed = Icons::speaker (true).line.getBounds();
                report (glyph.getCentre().getDistanceFrom ({ 0.5f, 0.5f }) < 0.01f && crossed.getCentre().getDistanceFrom ({ 0.5f, 0.5f }) < 0.01f,
                        "...and the speaker sits in the middle of the button: " + glyph.getCentre().toString() + " / " + crossed.getCentre().toString());
            }
            feedSine (p);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
            save (*standalone, dir.getChildFile ("ui_started_muted.png"));

            view->getMuteBanner().getUnmuteButton().triggerClick();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
            report (! p.isOutputMuted() && ! view->getMuteBanner().isVisible() && ! mute.getToggleState(), "Unmute switches the output on and the banner goes away");
            report (view->handleShortcut (juce::KeyPress (juce::KeyPress::spaceKey)) && p.isOutputMuted(), "Space mutes");
            juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
            report (! view->getMuteBanner().isVisible() && mute.getToggleState(), "...without the banner, the button is enough");
            save (*standalone, dir.getChildFile ("ui_muted_by_hand.png"));
            mute.triggerClick();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
            report (! p.isOutputMuted(), "the speaker button switches it on again");

            view->handleShortcut (juce::KeyPress ('t'));
            report (view->getBlocks().getOverlayKind() == BlockEditor::Overlay::tuner, "T opens the tuner");
            view->handleShortcut (juce::KeyPress ('t'));
            report (view->getBlocks().getOverlayKind() == BlockEditor::Overlay::none, "...and closes it");
            report (! view->handleShortcut (juce::KeyPress ('q')), "other keys are left alone");

            // long chains: eight blocks fit, more of them scroll and the open one is always on screen
            {
                auto& bar = view->getChain();
                auto& strip = bar.getStrip();
                auto* viewport = findFirst<juce::Viewport> (bar);
                const int reverb = PedalCatalog::makeItem (6, 0);
                bar.select (reverb);
                report (strip.getWidth() <= viewport->getWidth(), "eight blocks fit without scrolling");
                save (*standalone, dir.getChildFile ("ui_chain_eight.png"));

                const int extraTypes[] = { 0, 2, 6 };   // a second gate, boost and reverb
                for (int type : extraTypes)
                    setParam (p, PedalCatalog::addedId (PedalCatalog::makeItem (type, 1)), 1.0f);
                juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
                report (strip.getWidth() > viewport->getWidth() && strip.getSlot (reverb).getWidth() == BlockTile::minWidth, "eleven blocks scroll");
                for (int block : { strip.getItemOrder().back(), strip.getItemOrder().front() })
                {
                    bar.select (block);
                    report (viewport->getViewArea().contains (strip.getSlot (block)), "...and opening a block brings it into view");
                    save (*standalone, dir.getChildFile (block == strip.getItemOrder().front() ? "ui_chain_scrolled_start.png" : "ui_chain_scrolled_end.png"));
                }

                for (int type : extraTypes)
                    setParam (p, PedalCatalog::addedId (PedalCatalog::makeItem (type, 1)), 0.0f);
                bar.select (PedalCatalog::ampItem);
            }

            // undo and A/B in the header
            juce::MessageManager::getInstance()->runDispatchLoopUntil (900);
            const float driveBefore = p.apvts.getRawParameterValue ("DRIVE")->load();
            setParam (p, "DRIVE", 91.0f);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (900);
            report (view->getUndoButton().isEnabled(), "a change lights Undo");
            view->getSlotButton (1).triggerClick();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (200);
            report (p.history.getActiveSlot() == 1 && view->getSlotButton (1).getToggleState() && ! view->getSlotButton (0).getToggleState(), "B is open after a click on it");
            view->getSlotButton (0).triggerClick();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (200);
            view->getUndoButton().triggerClick();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (200);
            report (std::abs (p.apvts.getRawParameterValue ("DRIVE")->load() - driveBefore) < 0.05f && view->getRedoButton().isEnabled(), "Undo takes the change back and lights Redo");
            report (view->getSlotButton (1).getRight() < view->getGearButton().getX()
                        && view->getRedoButton().getRight() < view->getWidth() / 2 - PresetBar::navWidth / 2, "the header buttons do not touch the preset name or the gear");

            report (view->getMinimiseButton().isVisible() && view->getMaximiseButton().isVisible() && view->getCloseButton().isVisible(),
                    "the standalone header has minimise, fit and close buttons");
            report (view->getMinimiseButton().getX() < view->getMaximiseButton().getX()
                        && view->getMaximiseButton().getX() < view->getCloseButton().getX()
                        && view->getCloseButton().getRight() <= Theme::designWidth,
                    "...in that order at the right end");
            report (view->getGearButton().getRight() < view->getMinimiseButton().getX(), "...with the gear to their left");

            view->getMinimiseButton().triggerClick();
            view->getMaximiseButton().triggerClick();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
            report (minimised == 1 && toggled == 1 && closed == 0, "minimise and fit call the window");
            view->getCloseButton().triggerClick();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
            report (closed == 1, "close asks the application to quit");

            // double click on the empty header fits the window
            const auto source = juce::Desktop::getInstance().getMainMouseSource();
            const auto now = juce::Time::getCurrentTime();
            const juce::Point<float> pos (200.0f, 20.0f);
            juce::MouseEvent e (source, pos, juce::ModifierKeys(), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, view, view, now, pos, now, 2, false);
            view->mouseDoubleClick (e);
            report (toggled == 2, "a double click on the header fits the window");

            view->getGearButton().triggerClick();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
            auto* settings = dynamic_cast<SettingsPage*> (view->getBlocks().getOverlay());
            report (settings != nullptr && settings->hasAudioSelector(), "the standalone Settings page has the audio device selector");
            save (*standalone, dir.getChildFile ("ui_settings_standalone.png"));
            if (settings != nullptr)
            {
                settings->getStartMutedSwitch().triggerClick();
                juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
                report (! p.getStartMuted(), "the Start muted switch is in Settings");
            }

            if (settings != nullptr)
            {
                settings->getSetupButton().triggerClick();
                juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
                report (dynamic_cast<SetupPage*> (view->getBlocks().getOverlay()) != nullptr, "the setup can be run again from Settings");
                save (*standalone, dir.getChildFile ("new_setup_device.png"));
                view->showPage (MainView::Page::rig);
                view->getGearButton().triggerClick();
                juce::MessageManager::getInstance()->runDispatchLoopUntil (200);
            }

            // with a real device, if this machine has one (an output only, so nothing is recorded or fed back)
            deviceManager.initialiseWithDefaultDevices (0, 2);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
            save (*standalone, dir.getChildFile ("ui_settings_device.png"));
        }
        else
        {
            report (false, "the standalone editor has a main view");
        }

        standalone.reset();
        hooks = {};
    }

    presetFolder.deleteRecursively();
}
