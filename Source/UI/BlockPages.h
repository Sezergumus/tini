#pragma once

#include "../PluginProcessor.h"
#include "../PedalCatalog.h"
#include "Theme.h"
#include "Widgets.h"
#include "Panels.h"
#include "FileBrowser.h"
#include "NamGuide.h"
#include "PedalGraphs.h"
#include "AmpGraph.h"

/** Below this width a page has no room for a list beside its knobs (two blocks are open side by side). */
constexpr int narrowPageWidth = 700;

//==============================================================================
/** What a ModelSlot works on: a NAM engine of the processor and how to load / clear it. The amp slot
    and every NAM pedal copy have one. */
struct ModelTarget
{
    NamEngine& engine;
    std::function<void (const juce::File&)> load;
    std::function<void()> unload;
    FileLibrary::Kind kind = FileLibrary::Kind::amps;   // which library folder it browses
    juce::String emptyHint = "Load a .nam file to use it as the amp";
};

//==============================================================================
/** The strip of what is loaded in a slot: a name, a short detail line, the arrows to the previous / next
    file of the list, and a "more" menu (load from a file anywhere, show in the file manager, clear).
    Picking is the list's job (FileBrowserList, next to the slot); while the list is hidden the strip
    shows a Browse button that brings it back. ModelSlot and IrSlot share this. */
class SlotStrip : public juce::Component
{
public:
    static constexpr int height = 52;

    SlotStrip (const juce::String& prevName, const juce::String& nextName, const juce::String& what)
        : prevButton (false, prevName), nextButton (true, nextName)
    {
        prevButton.setTooltip ("Previous " + what + " in the list");
        nextButton.setTooltip ("Next " + what + " in the list");
        prevButton.onClick = [this] { step (-1); };
        nextButton.onClick = [this] { step (+1); };
        moreButton.onClick = [this] { showMoreMenu(); };

        browseButton.setButtonText ("Browse");
        browseButton.setTooltip ("Show the list");
        browseButton.onClick = [this] { setBrowseOpen (true); };

        for (auto* b : std::initializer_list<juce::Component*> { &prevButton, &nextButton, &moreButton })
            addAndMakeVisible (b);
        addChildComponent (browseButton);
    }

    /** Called when the list was shown or hidden. */
    std::function<void()> onBrowseToggled;
    bool isBrowseOpen() const { return browseOpen && listFits; }

    /** A narrow page (two blocks side by side) has no room for the list: no Browse button either. */
    void setListFits (bool fits)
    {
        if (fits == listFits)
            return;
        listFits = fits;
        browseButton.setVisible (offersBrowse());
        resized();
        repaint();
    }

    void setBrowseOpen (bool open)
    {
        if (open == browseOpen)
            return;

        browseOpen = open;
        browseButton.setVisible (offersBrowse());
        resized();
        repaint();

        if (onBrowseToggled)
            onBrowseToggled();
    }

    /** How the arrows find the file before / after the loaded one: the page hands in its list's order
        (FileBrowserList::neighbourOf). Without it they step through the file's folder. */
    std::function<juce::File (const juce::File&, int)> neighbour;

    void paint (juce::Graphics& g) override
    {
        Theme::drawInset (g, getLocalBounds().toFloat(), 8.0f);

        auto text = getLocalBounds().reduced (16, 7).withTrimmedRight (buttonsWidth() + 12);
        auto top = text.removeFromTop (text.getHeight() / 2);

        g.setColour (nameIsDim ? Theme::textMid : Theme::textHi);
        g.setFont (Theme::ui (14.0f, true));
        g.drawText (name, top, juce::Justification::centredLeft, true);

        g.setColour (detailIsError ? Theme::danger : Theme::textLo);
        g.setFont (Theme::ui (12.0f));
        g.drawText (detail, text, juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto buttons = getLocalBounds().reduced (10, 0).withSizeKeepingCentre (getWidth() - 20, 30);

        if (offersBrowse())
        {
            browseButton.setBounds (buttons.removeFromRight (browseWidth));
            buttons.removeFromRight (8);
        }

        moreButton.setBounds (buttons.removeFromRight (IconButton::size).withSizeKeepingCentre (IconButton::size, IconButton::size));
        buttons.removeFromRight (4);
        nextButton.setBounds (buttons.removeFromRight (28));
        prevButton.setBounds (buttons.removeFromRight (28));
    }

    // exposed so tests can drive them
    StepButton prevButton, nextButton;
    IconButton moreButton { "slot_more", Icons::more(), "More" };
    juce::TextButton browseButton;

protected:
    /** The file shown in the strip (the arrows step from it). */
    virtual juce::File currentFile() const = 0;
    virtual void loadFile (const juce::File& file) = 0;
    /** Opens the file dialog for a file from anywhere. */
    virtual void chooseFile() = 0;
    /** Takes the file out of the slot; `label` is what the menu calls that. */
    virtual void clearSlot() = 0;
    virtual juce::String clearLabel() const = 0;
    virtual bool canClear() const = 0;

    void setText (const juce::String& newName, const juce::String& newDetail, bool dim, bool error)
    {
        if (newName == name && newDetail == detail && dim == nameIsDim && error == detailIsError)
            return;

        name = newName;
        detail = newDetail;
        nameIsDim = dim;
        detailIsError = error;
        repaint();
    }

private:
    static constexpr int browseWidth = 72;

    int buttonsWidth() const
    {
        return 2 * 28 + 4 + IconButton::size + (offersBrowse() ? browseWidth + 8 : 0);
    }

    bool offersBrowse() const { return listFits && ! browseOpen; }

    void step (int delta)
    {
        const auto from = currentFile();
        const auto file = neighbour ? neighbour (from, delta) : juce::File();
        if (file.existsAsFile() && file != from)
            loadFile (file);
    }

    void showMoreMenu()
    {
        const auto file = currentFile();

        juce::PopupMenu menu;
        menu.addItem (1, "Load from file...");
        menu.addItem (2, "Show in file manager", file.existsAsFile());
        menu.addSeparator();
        menu.addItem (3, clearLabel(), canClear());
        Theme::styleMenu (menu, *this);

        menu.showMenuAsync (Theme::menuBelow (moreButton),
                            [safe = juce::Component::SafePointer<SlotStrip> (this), file] (int choice)
        {
            if (safe == nullptr)
                return;

            switch (choice)
            {
                case 1: safe->chooseFile(); break;
                case 2: file.revealToUser(); break;
                case 3: safe->clearSlot(); break;
                default: break;
            }
        });
    }

    juce::String name, detail;
    bool nameIsDim = true, detailIsError = false, browseOpen = true, listFits = true;
};

//==============================================================================
/** The strip of a Neural Amp Modeler model: its name and a short detail line (training rate, loudness,
    loading or error state). Works for any slot that holds a NAM model (see ModelTarget). */
class ModelSlot : public SlotStrip
{
public:
    /** The amp slot of the processor. */
    explicit ModelSlot (TiniAudioProcessor& p)
        : ModelSlot (p, ModelTarget { p.nam,
                                      [&p] (const juce::File& f) { p.loadNamModel (f); },
                                      [&p] { p.unloadNamModel(); },
                                      FileLibrary::Kind::amps,
                                      "Load a .nam file to use it as the amp" })
    {
    }

    ModelSlot (TiniAudioProcessor&, ModelTarget modelTarget)
        : SlotStrip ("model_prev", "model_next", "model"), target (std::move (modelTarget))
    {
        neighbour = [kind = target.kind] (const juce::File& f, int delta) { return FileLibrary::neighbour (f, kind, delta); };
        refresh();
    }

    /** Loads a model file (from the dialog, the arrows or the browser list). */
    void loadFile (const juce::File& file) override
    {
        if (! file.existsAsFile())
            return;

        target.load (file);
        if (onModelPicked)
            onModelPicked();   // picking a model means the user wants to hear it
        refresh();
    }

    /** Called when the user picked a model file and it started loading. */
    std::function<void()> onModelPicked;

    /** Takes the model out (the "Clear" of the more menu). */
    void clear()
    {
        target.unload();
        refresh();
    }

    /** Opens the file dialog (the guide that stands in for an empty slot has its own button for it). */
    void browseFiles() { chooseFile(); }

    /** Loads a model from anywhere: it is copied into the library first, so the list and the arrows find it. */
    void importAndLoad (const juce::File& file)
    {
        const auto imported = FileLibrary::importFile (file, target.kind);
        loadFile (imported.existsAsFile() ? imported : file);
    }

    /** True if the library has no model for this slot. */
    bool isLibraryEmpty() const
    {
        return FileLibrary::listTree (FileLibrary::libraryFolder (target.kind), FileLibrary::wildcardFor (target.kind)).isEmpty();
    }

    /** Called from the UI timer: follows the model's loading state. */
    void refresh()
    {
        const auto status = target.engine.getStatus();
        const auto info = target.engine.getModelInfo();

        juce::String name, detail;
        using State = NamEngine::Status::State;

        switch (status.state)
        {
            case State::empty:   name = "No model loaded"; detail = target.emptyHint; break;
            case State::loading: name = target.engine.getFile().getFileNameWithoutExtension(); detail = "Loading..."; break;
            case State::failed:  name = target.engine.getFile().getFileName(); detail = "Could not load: " + status.message.upToFirstOccurrenceOf ("\n", false, false); break;
            case State::ready:
            {
                name = info.name;
                const juce::String sep (juce::CharPointer_UTF8 (" \xc2\xb7 "));
                detail = (info.trainingRate > 0.0 ? juce::String (info.trainingRate / 1000.0, 1) + " kHz" : juce::String ("? kHz"))
                         + (info.hasLoudness ? sep + juce::String (info.loudnessDb, 1) + " dB" : juce::String())
                         + (info.resampled ? sep + "resampled" : juce::String());
                break;
            }
        }

        setText (name, detail, status.state == State::empty, status.state == State::failed);
    }

protected:
    juce::File currentFile() const override { return target.engine.getFile(); }
    void clearSlot() override               { clear(); }
    juce::String clearLabel() const override { return "Clear"; }
    bool canClear() const override          { return target.engine.getStatus().state != NamEngine::Status::State::empty; }

    void chooseFile() override
    {
        const auto current = target.engine.getFile();
        const auto library = FileLibrary::libraryFolder (target.kind);
        fileChooser = std::make_unique<juce::FileChooser> ("Select a Neural Amp Modeler model (.nam)",
                                                           current.existsAsFile() ? current.getParentDirectory()
                                                           : library.isDirectory() ? library
                                                           : FileLibrary::downloadsFolder(),
                                                           "*.nam");

        const auto flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;

        fileChooser->launchAsync (flags, [safe = juce::Component::SafePointer<ModelSlot> (this)] (const juce::FileChooser& fc)
        {
            const auto picked = fc.getResult();
            if (safe != nullptr && picked.existsAsFile())
                safe->importAndLoad (picked);
        });
    }

private:
    ModelTarget target;
    std::unique_ptr<juce::FileChooser> fileChooser;
};

//==============================================================================
/** The strip of an impulse response: its name, its sample rate and length.
    A second slot can be added next to it later for the A/B mix of two IRs. */
class IrSlot : public SlotStrip
{
public:
    explicit IrSlot (TiniAudioProcessor& p)
        : SlotStrip ("ir_prev", "ir_next", "impulse response"), processor (p)
    {
        neighbour = [] (const juce::File& f, int delta) { return FileLibrary::neighbour (f, FileLibrary::Kind::cabs, delta); };
        showFile (processor.loadedIrFile);
    }

    /** Loads an impulse response (from the dialog, the arrows or the browser list). */
    void loadFile (const juce::File& file) override
    {
        if (! file.existsAsFile())
            return;

        processor.loadImpulseResponse (file);
        showFile (file);
    }

    /** Goes back to the built-in cabinet (the "Use built-in cabinet" of the more menu). */
    void useBuiltIn()
    {
        processor.useBuiltInCab();
        showFile ({});
    }

    /** Called from the UI timer: a preset or session may have loaded another IR. */
    void refresh()
    {
        if (processor.loadedIrFile != shownFile)
            showFile (processor.loadedIrFile);
    }

protected:
    juce::File currentFile() const override  { return processor.loadedIrFile; }
    void clearSlot() override                { useBuiltIn(); }
    juce::String clearLabel() const override { return "Use built-in cabinet"; }
    bool canClear() const override           { return shownFile.existsAsFile(); }

    void chooseFile() override
    {
        const auto library = FileLibrary::libraryFolder (FileLibrary::Kind::cabs);
        fileChooser = std::make_unique<juce::FileChooser> ("Select an impulse response (.wav)",
                                                           processor.loadedIrFile.existsAsFile() ? processor.loadedIrFile.getParentDirectory()
                                                           : library.isDirectory() ? library
                                                           : FileLibrary::downloadsFolder(),
                                                           FileLibrary::irWildcard);

        const auto flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;

        fileChooser->launchAsync (flags, [safe = juce::Component::SafePointer<IrSlot> (this)] (const juce::FileChooser& fc)
        {
            // an impulse response from anywhere is copied into the library first
            const auto picked = fc.getResult();
            if (safe != nullptr && picked.existsAsFile())
            {
                const auto imported = FileLibrary::importFile (picked, FileLibrary::Kind::cabs);
                safe->loadFile (imported.existsAsFile() ? imported : picked);
            }
        });
    }

private:
    void showFile (const juce::File& file)
    {
        shownFile = file;
        juce::String info;

        if (file.existsAsFile())
        {
            if (std::unique_ptr<juce::AudioFormatReader> reader { processor.formatManager.createReaderFor (file) })
            {
                const double ms = 1000.0 * (double) reader->lengthInSamples / reader->sampleRate;
                info = juce::String (reader->sampleRate / 1000.0, 1) + " kHz" + juce::String (juce::CharPointer_UTF8 (" \xc2\xb7 "))
                       + juce::String (juce::roundToInt (ms)) + " ms";
            }
        }

        setText (file.existsAsFile() ? file.getFileName() : juce::String ("Built-in cabinet"),
                 info.isNotEmpty() ? info : juce::String ("Load a .wav file to use your own cabinet"),
                 ! file.existsAsFile(), false);
    }

    TiniAudioProcessor& processor;
    std::unique_ptr<juce::FileChooser> fileChooser;
    juce::File shownFile;
};

//==============================================================================
/** The amp: Built-in / NAM switch, the model slot while NAM is selected, the tone curve over the live sound, and the
    knobs. Drive comes first (Input takes its place for a NAM model, with the Level match switch under it), then Low,
    Mid and High, then Master. In NAM mode the list of models takes the right
    column, from the top of the page down. */
class AmpPage : public juce::Component
{
public:
    explicit AmpPage (TiniAudioProcessor& p)
        : modelSlot (p), processor (p), tone (p, Theme::ampColour),
          drive  ("Drive",  Theme::ampColour, 1),
          namIn  ("Input",  Theme::ampColour, 1, " dB"),
          low    ("Low",    Theme::ampColour, 1),
          mid    ("Mid",    Theme::ampColour, 1),
          high   ("High",   Theme::ampColour, 1),
          master ("Master", Theme::ampColour, 1)
    {
        auto& apvts = processor.apvts;

        drive.attach  (apvts, "DRIVE");
        namIn.attach  (apvts, "NAM_IN");
        low.attach    (apvts, "LOW");
        mid.attach    (apvts, "MID");
        high.attach   (apvts, "HIGH");
        master.attach (apvts, "MASTER");

        for (auto* k : { &low, &mid, &high })
            k->setBipolar();   // 5.0 is 0 dB

        for (auto* k : { &drive, &namIn, &low, &mid, &high, &master })
            addAndMakeVisible (k);
        addAndMakeVisible (tone);

        builtInButton.setButtonText ("Built-in");
        namButton.setButtonText ("NAM");
        for (auto* b : { &builtInButton, &namButton })
        {
            b->setClickingTogglesState (false);
            b->getProperties().set ("segment", true);
            addAndMakeVisible (b);
        }
        builtInButton.onClick = [this] { setAmpType (0); };
        namButton.onClick     = [this] { setAmpType (1); };

        levelSwitch.setTooltip ("Level match: every model plays at the same loudness (-18 dB)");
        levelAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (apvts, "NAM_NORM", levelSwitch);
        addChildComponent (levelSwitch);

        guide.onChoose = [this] { modelSlot.browseFiles(); };
        guide.onDrop = [this] (const juce::File& file) { modelSlot.importAndLoad (file); };
        addChildComponent (guide);

        modelSlot.onModelPicked = [this] { setAmpType (1); };
        modelSlot.onBrowseToggled = [this] { resized(); refresh(); };
        modelSlot.neighbour = [this] (const juce::File& f, int delta) { return browser.neighbourOf (f, delta); };
        addChildComponent (modelSlot);

        browser.onHide = [this] { modelSlot.setBrowseOpen (false); };
        browser.onPick = [this] (const juce::File& file) { modelSlot.loadFile (file); };
        browser.onRenamed = [this] (const juce::File& oldFile, const juce::File& newFile)
        {
            if (processor.nam.getFile() == oldFile)
                processor.loadNamModel (newFile);   // keep the loaded model; only its path changed
        };
        addChildComponent (browser);

        refresh();
    }

    void visibilityChanged() override
    {
        if (! isVisible())
            tone.rest();
    }

    /** Called from the UI timer: follows the amp type parameter and the model's loading state. */
    void refresh()
    {
        for (auto* k : { &drive, &namIn, &low, &mid, &high, &master })
            k->refreshSaved();

        const bool namMode = processor.apvts.getRawParameterValue ("AMP_TYPE")->load() > 0.5f;

        const bool guided = namMode && NamGuide::isNeeded (processor.nam);
        if (guided && (! laidOutWithGuide || ++libraryTicks >= 60))   // about once a second
        {
            libraryTicks = 0;
            libraryEmpty = modelSlot.isLibraryEmpty();
        }

        const bool modeChanged = namMode != laidOutInNamMode || guided != laidOutWithGuide;
        laidOutInNamMode = namMode;
        laidOutWithGuide = guided;

        builtInButton.setToggleState (! namMode, juce::dontSendNotification);
        namButton.setToggleState (namMode, juce::dontSendNotification);
        drive.setVisible (! namMode);
        namIn.setVisible (namMode && ! guided);
        levelSwitch.setVisible (namMode && ! guided);
        modelSlot.setVisible (namMode && ! guided);
        guide.setVisible (guided);
        for (auto* k : { &low, &mid, &high, &master })
            k->setVisible (! guided);
        tone.setVisible (! guided);
        if (guided)
        {
            tone.rest();
            guide.refresh (processor.nam);
        }
        else
        {
            tone.refresh();
        }

        const bool showBrowser = shouldShowBrowser();
        if (browser.isVisible() != showBrowser)
            browser.setVisible (showBrowser);

        if (modeChanged || showBrowser != laidOutWithBrowser)
            resized();   // the knobs make room for the list; the whole page is repainted

        if (namMode)
            modelSlot.refresh();

        if (showBrowser && processor.nam.getFile() != browsedFile)
        {
            browsedFile = processor.nam.getFile();
            browser.setCurrentFile (browsedFile);
        }
    }

    void paint (juce::Graphics& g) override
    {
        // track of the segmented switch
        g.setColour (juce::Colour (0x3d767680));   // tertiarySystemFill
        g.fillRoundedRectangle (segmentArea.toFloat(), 9.0f);

        if (levelSwitch.isVisible())
        {
            g.setColour (levelSwitch.getToggleState() ? Theme::textMid : Theme::textLo);
            g.setFont (Theme::ui (12.0f));
            g.drawText ("Level match", levelLabel, juce::Justification::centredLeft, false);
        }
    }

    void resized() override
    {
        auto b = getLocalBounds();

        // the list of models takes the right column while it is open (NAM mode only), the whole height:
        // everything for picking a model is in it, the strip on the left shows what plays
        modelSlot.setListFits (getWidth() >= narrowPageWidth);
        laidOutWithBrowser = shouldShowBrowser();
        if (laidOutWithBrowser)
        {
            browser.setBounds (b.removeFromRight (browserWidth));
            b.removeFromRight (20);
        }

        auto top = b.removeFromTop (ModelSlot::height);
        segmentArea = top.removeFromLeft (172).withSizeKeepingCentre (172, 36);
        builtInButton.setBounds (segmentArea.withWidth (86));
        namButton.setBounds (segmentArea.withTrimmedLeft (86));
        top.removeFromLeft (16);
        modelSlot.setBounds (top);

        b.removeFromTop (8);
        guide.setBounds (b.withTrimmedTop (4));

        // the tone curve gets what the knobs leave
        const int knobRow = knobSize + LabeledKnob::textHeight;
        auto row = b.removeFromBottom (knobRow + (laidOutInNamMode ? levelRowHeight : 0));
        tone.setBounds (b.withTrimmedTop (4).withTrimmedBottom (12));
        row.setHeight (knobRow);

        const int cellW = juce::jmin (168, row.getWidth() / 5);
        row = row.withSizeKeepingCentre (cellW * 5, knobRow);
        const auto first = row.removeFromLeft (cellW);
        drive.setBounds (first);
        namIn.setBounds (first);
        for (auto* k : { &low, &mid, &high, &master })
            k->setBounds (row.removeFromLeft (cellW));
        for (auto* k : { &drive, &namIn, &low, &mid, &high, &master })
            k->setMaxDiameter (juce::jmin (knobSize, cellW - 10));

        // the Level match switch sits under Input (it acts on the level the model gets)
        {
            const auto font = Theme::ui (12.0f);
            const int labelW = (int) std::ceil (font.getStringWidthFloat ("Level match")) + 2;
            auto line = juce::Rectangle<int> (44 + 8 + labelW, 28).withCentre ({ first.getCentreX(), first.getBottom() + 4 + 14 });
            line.setX (juce::jmax (0, line.getX()));
            levelSwitch.setBounds (line.removeFromLeft (44));
            line.removeFromLeft (8);
            levelLabel = line;
        }

        // the track of the switch and the label are painted here, not by a child
        repaint();
    }

    // exposed so tests can drive them
    juce::TextButton builtInButton, namButton;
    ModelSlot modelSlot;
    FileBrowserList browser { FileLibrary::Kind::amps };
    ToggleSwitch levelSwitch { Theme::ampColour };
    NamGuide guide { "amp", "Until then you hear the built-in amp." };

private:
    /** The list stands next to the knobs. While the guide shows it only helps if there is something in it. */
    bool shouldShowBrowser() const
    {
        return laidOutInNamMode && getWidth() >= narrowPageWidth && (laidOutWithGuide ? ! libraryEmpty : modelSlot.isBrowseOpen());
    }

    static constexpr int browserWidth = 300, levelRowHeight = 32, knobSize = 96;
    juce::File browsedFile;
    bool laidOutWithBrowser = false;
    bool laidOutInNamMode = false, laidOutWithGuide = false, libraryEmpty = false;
    int libraryTicks = 0;

    void setAmpType (int type)
    {
        if (auto* param = processor.apvts.getParameter ("AMP_TYPE"))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost (param->convertTo0to1 ((float) type));
            param->endChangeGesture();
        }
        refresh();
    }

    TiniAudioProcessor& processor;
    ToneCurveView tone;
    LabeledKnob drive, namIn, low, mid, high, master;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> levelAttachment;
    juce::Rectangle<int> segmentArea, levelLabel;

public:
    ToneCurveView& getToneCurve() { return tone; }
    LabeledKnob& getDriveKnob() { return drive; }
    LabeledKnob& getInputKnob() { return namIn; }
};

//==============================================================================
/** A pedal: its name and category, the bypass switch and one knob per parameter, all in the colour
    of the pedal's category. A NAM pedal is named after its model and also shows its model slot and the list
    of pedal captures. */
class PedalPage : public juce::Component
{
public:
    PedalPage (int chainItem, TiniAudioProcessor& processor)
        : PedalPage (chainItem, processor.apvts)
    {
        owner = &processor;

        if (PedalCatalog::typeOf (chainItem) == gateType)
        {
            gateView = std::make_unique<GateView> (*processor.apvts.getParameter (PedalCatalog::knobId (chainItem, 0)), tint);
            addAndMakeVisible (*gateView);
        }
        if (PedalCatalog::typeOf (chainItem) == delayType)
            buildDelay();
        if (PedalCatalog::typeOf (chainItem) == compType)
        {
            compView = std::make_unique<CompView> (*processor.apvts.getParameter (PedalCatalog::knobId (chainItem, 0)), tint);
            addAndMakeVisible (*compView);
        }
        if (PedalCatalog::typeOf (chainItem) == reverbType)
        {
            tailView = std::make_unique<TailView> (tint);
            addAndMakeVisible (*tailView);
        }
        if (getGraph() != nullptr)
            for (auto* k : knobs)
                k->setMaxDiameter (96);

        if (PedalCatalog::typeOf (chainItem) != PedalCatalog::captureType)
        {
            refresh();
            return;
        }

        const auto copy = PedalCatalog::copyOf (chainItem);
        auto& engine = processor.pedalNam[(size_t) copy];

        modelSlot = std::make_unique<ModelSlot> (processor,
            ModelTarget { engine,
                          [&processor, copy] (const juce::File& f) { processor.loadPedalModel (copy, f); },
                          [&processor, copy] { processor.unloadPedalModel (copy); },
                          FileLibrary::Kind::pedals,
                          "Load a .nam capture of a pedal" });
        modelSlot->onBrowseToggled = [this] { resized(); refresh(); };
        addAndMakeVisible (*modelSlot);

        browser = std::make_unique<FileBrowserList> (FileLibrary::Kind::pedals);
        modelSlot->neighbour = [this] (const juce::File& f, int delta) { return browser->neighbourOf (f, delta); };
        browser->onHide = [this] { modelSlot->setBrowseOpen (false); };
        browser->onPick = [this] (const juce::File& file) { modelSlot->loadFile (file); };
        browser->onRenamed = [&processor, copy] (const juce::File& oldFile, const juce::File& newFile)
        {
            if (processor.pedalNam[(size_t) copy].getFile() == oldFile)
                processor.loadPedalModel (copy, newFile);   // keep the loaded model; only its path changed
        };
        addAndMakeVisible (*browser);
        captureEngine = &engine;

        guide = std::make_unique<NamGuide> ("pedal", "Until then the sound passes through unchanged.");
        guide->onChoose = [this] { modelSlot->browseFiles(); };
        guide->onDrop = [this] (const juce::File& file) { modelSlot->importAndLoad (file); };
        addChildComponent (*guide);

        refresh();
    }

    /** Called from the UI timer: follows the model's loading state and the list's folder. */
    void refresh()
    {
        for (auto* k : knobs)
            k->refreshSaved();
        if (gateView != nullptr)
            refreshGate();
        if (echoView != nullptr)
            refreshDelay();
        if (compView != nullptr)
            refreshComp();
        if (tailView != nullptr)
            tailView->setState ({ knobValue (0) / 100.0f, knobValue (1) / 100.0f, knobValue (2) / 100.0f,
                                  owner->getSampleRate() > 0.0 ? owner->getSampleRate() : 48000.0, bypass.getToggleState() });
        if (modelSlot == nullptr)
            return;

        modelSlot->refresh();

        const bool guided = NamGuide::isNeeded (*captureEngine);
        if (guided)
            guide->refresh (*captureEngine);
        if (guided != guide->isVisible())
        {
            guide->setVisible (guided);
            modelSlot->setVisible (! guided);
            for (auto* k : knobs)
                k->setVisible (! guided);
            resized();
        }

        // the page carries the name of the model, and under it what the model says about itself
        const int copy = PedalCatalog::copyOf (item);
        const auto newTitle = namPedalName (*owner, copy);
        const auto detail = namPedalInfo (*owner, copy).detailLine();
        const auto newCategory = detail.isNotEmpty() ? detail : juce::String ("NAM model");

        if (newTitle != title || newCategory != category)
        {
            title = newTitle;
            category = newCategory;
            repaint();
        }

        const bool showBrowser = modelSlot->isBrowseOpen() || (guided && ! isNarrow());
        if (browser->isVisible() != showBrowser)
            browser->setVisible (showBrowser);

        if (showBrowser && captureEngine->getFile() != browsedFile)
        {
            browsedFile = captureEngine->getFile();
            browser->setCurrentFile (browsedFile);
        }
    }

    //==========================================================================
    // Delay: the tempo and the note

    /** A tap on the Tap button at `nowMs`: two or more in a row set the tempo. */
    void tap (double nowMs)
    {
        if (! taps.empty() && nowMs - taps.back() > 2000.0)
            taps.clear();
        taps.push_back (nowMs);
        if (taps.size() > 5)
            taps.erase (taps.begin());
        if (taps.size() < 2 || taps.back() <= taps.front())
            return;

        const double beatMs = (taps.back() - taps.front()) / (double) (taps.size() - 1);
        setValue ("TEMPO", (float) juce::jlimit (40, 240, juce::roundToInt (60000.0 / beatMs)));
        if (currentNote() == 0)
            setNote (1);   // tapping a tempo that nothing follows would do nothing
        refreshDelay();
    }

    /** 0 = free, 1.. = the notes of DELAY_NOTE. */
    void setNote (int note)
    {
        // going back to free keeps the time that plays now
        if (note == 0 && currentNote() != 0)
            setValue (PedalCatalog::knobId (item, 0), owner->getDelayTimeMs (item));
        setValue (noteId(), (float) note);
        refreshDelay();
    }

    int currentNote() const { return juce::roundToInt (owner->apvts.getRawParameterValue (noteId())->load()); }

    GateView* getGateView() { return gateView.get(); }
    EchoView* getEchoView() { return echoView.get(); }
    CompView* getCompView() { return compView.get(); }
    TailView* getTailView() { return tailView.get(); }

    /** The graph of this kind of pedal, if it has one. */
    juce::Component* getGraph()
    {
        for (juce::Component* graph : std::initializer_list<juce::Component*> { gateView.get(), echoView.get(), compView.get(), tailView.get() })
            if (graph != nullptr)
                return graph;
        return nullptr;
    }
    juce::TextButton& getTapButton() { return tapButton; }
    juce::TextButton* getNoteButton (int note) { return noteButtons[note]; }
    LabeledKnob* getKnob (int i) { return knobs[i]; }
    NamGuide* getGuide() { return guide.get(); }

    ModelSlot* getModelSlot() { return modelSlot.get(); }
    FileBrowserList* getBrowser() { return browser.get(); }

    PedalPage (int chainItem, juce::AudioProcessorValueTreeState& state)
        : item (chainItem), info (PedalCatalog::pedalOf (chainItem)),
          title (PedalCatalog::typeOf (chainItem) == PedalCatalog::captureType ? juce::String ("NAM Pedal")
                                                                               : Theme::titleCase (PedalCatalog::displayName (chainItem))),
          category (Theme::titleCase (info.category)),
          tint (blockColour (chainItem)), bypass (tint)
    {
        addAndMakeVisible (bypass);
        bypassAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, PedalCatalog::onId (item), bypass);
        bypass.onStateChange = [this] { repaint(); };

        for (size_t i = 0; i < info.knobs.size(); ++i)
        {
            const auto& k = info.knobs[i];
            auto* knob = knobs.add (new LabeledKnob (Theme::titleCase (k.label), tint, k.decimals, k.suffix));
            knob->attach (state, PedalCatalog::knobId (item, (int) i));
            knob->setMaxDiameter (120);
            addAndMakeVisible (knob);
        }
    }

    int getItem() const { return item; }
    const juce::String& getTitle() const { return title; }
    const juce::String& getCategory() const { return category; }
    ToggleSwitch& getBypass() { return bypass; }

    void paint (juce::Graphics& g) override
    {
        auto header = getLocalBounds().removeFromTop (headerHeight);

        // the name, then the category and what the pedal is doing as far as there is room before the switch
        const auto titleFont = Theme::ui (24.0f, true, -0.02f);
        const float room = (float) header.getWidth() - 130.0f;
        const float titleW = juce::jmin (room, titleFont.getStringWidthFloat (title) + 4.0f);
        g.setColour (Theme::textHi);
        g.setFont (titleFont);
        g.drawText (title, header.removeFromLeft ((int) std::ceil (titleW)), juce::Justification::centredLeft, true);

        // the category as a chip in its colour
        const auto chipFont = Theme::ui (12.0f, true);
        const auto chip = juce::Rectangle<float> ((float) header.getX() + 12.0f, (float) header.getCentreY() - 11.0f,
                                                  chipFont.getStringWidthFloat (category) + 20.0f, 22.0f);
        const auto statusFont = Theme::mono (14.0f);
        const float statusW = bypass.getToggleState() && status.isNotEmpty() ? statusFont.getStringWidthFloat ("Reduction 00.0 dB") + 12.0f : 0.0f;
        const bool showChip = chip.getRight() + (isNarrow() ? statusW : 0.0f) <= room;
        if (showChip)
        {
            g.setColour (tint.withAlpha (0.22f));
            g.fillRoundedRectangle (chip, 11.0f);
            g.setColour (Theme::light (tint));
            g.setFont (chipFont);
            g.drawText (category, chip, juce::Justification::centred, false);
        }
        g.setFont (statusFont);

        if (statusW > 0.0f)
        {
            g.setColour (statusLit ? Theme::light (tint) : Theme::textLo);
            g.drawText (status, chip.withX (showChip ? chip.getRight() + 12.0f : chip.getX()).withWidth (statusW),
                        juce::Justification::centredLeft, false);
        }

        if (echoView != nullptr)
        {
            g.setColour (juce::Colour (0x3d767680));
            g.fillRoundedRectangle (noteArea.toFloat(), 9.0f);
            g.setColour (currentNote() > 0 ? Theme::textHi : Theme::textLo);
            g.drawText (tempoText, tempoArea, juce::Justification::centredRight, false);
        }

        g.setColour (bypass.getToggleState() ? Theme::textMid : Theme::textLo);
        g.drawText (bypass.getToggleState() ? "On" : "Bypassed",
                    getLocalBounds().removeFromTop (headerHeight).withTrimmedRight (52), juce::Justification::centredRight, false);
    }

    void resized() override
    {
        auto b = getLocalBounds();
        auto header = b.removeFromTop (headerHeight);
        bypass.setBounds (header.removeFromRight (44).withSizeKeepingCentre (44, 28));

        if (echoView != nullptr)
        {
            // the tempo and the notes: in the header, on a narrow page in a row of their own
            if (isNarrow())
                header = b.removeFromTop (40);
            else
                header.removeFromRight (84);   // "Bypassed"

            const int noteW = isNarrow() ? 70 : 84;
            noteArea = header.removeFromRight (noteButtons.size() * noteW).withSizeKeepingCentre (noteButtons.size() * noteW, 32);
            auto segments = noteArea;
            for (auto* button : noteButtons)
                button->setBounds (segments.removeFromLeft (noteW));
            header.removeFromRight (16);
            if (tapButton.isVisible())
            {
                tapButton.setBounds (header.removeFromRight (60).withSizeKeepingCentre (60, 30));
                header.removeFromRight (12);
            }
            tempoArea = header.removeFromRight (juce::jmin (150, header.getWidth()));
        }

        if (auto* graph = getGraph())
        {
            graph->setBounds (b.withTrimmedTop (4).withTrimmedBottom (96 + LabeledKnob::textHeight + 12));
            b.setTop (graph->getBottom() + 12);
        }

        if (modelSlot != nullptr)
        {
            // the list takes the right column under the header, the strip and the knobs the rest
            modelSlot->setListFits (! isNarrow());
            if (modelSlot->isBrowseOpen() || (guide->isVisible() && ! isNarrow()))
            {
                browser->setBounds (b.removeFromRight (300));
                b.removeFromRight (20);
            }

            guide->setBounds (b.withTrimmedTop (4));
            modelSlot->setBounds (b.removeFromTop (ModelSlot::height));
            b.removeFromTop (8);
        }

        const int n = knobs.size();
        if (n == 0)
            return;

        const int cellW = juce::jmin (180, b.getWidth() / n);
        const int cellH = juce::jmin (b.getHeight(), 120 + LabeledKnob::textHeight);
        auto row = b.withSizeKeepingCentre (cellW * n, cellH);

        for (auto* k : knobs)
            k->setBounds (row.removeFromLeft (cellW));
    }

private:
    bool isNarrow() const { return getWidth() < narrowPageWidth; }

    static constexpr int headerHeight = 44, gateType = 0, compType = 1, delayType = 5, reverbType = 6;

    void refreshGate()
    {
        auto& levels = owner->gateLevels[(size_t) PedalCatalog::copyOf (item)];
        const float in = levels.in.exchange (-1.0f), out = levels.out.exchange (-1.0f);
        gateView->push (in, out, bypass.getToggleState());

        setStatus (gateView->isOpen() ? "Open" : "Closed", gateView->isOpen());
    }

    void refreshComp()
    {
        auto& levels = owner->compLevels[(size_t) PedalCatalog::copyOf (item)];
        const float in = levels.in.exchange (-1.0f), out = levels.out.exchange (-1.0f);
        compView->push (in, out);

        const float db = compView->getReduction();
        setStatus ("Reduction " + juce::String (db, 1) + " dB", db >= 0.1f);
    }

    /** What the pedal is doing now, in words beside its name. */
    void setStatus (const juce::String& text, bool lit)
    {
        if (text == status && lit == statusLit)
            return;
        status = text;
        statusLit = lit;
        repaint (getLocalBounds().removeFromTop (headerHeight));
    }

    void buildDelay()
    {
        echoView = std::make_unique<EchoView> (tint);
        addAndMakeVisible (*echoView);

        tapButton.setButtonText ("Tap");
        tapButton.setTooltip ("Tap along with the song to set the tempo");
        tapButton.getProperties().set ("primary", true);
        tapButton.setTriggeredOnMouseDown (true);
        tapButton.onClick = [this] { tap (juce::Time::getMillisecondCounterHiRes()); };
        addAndMakeVisible (tapButton);

        const auto names = owner->apvts.getParameter (noteId())->getAllValueStrings();
        for (int i = 0; i < names.size(); ++i)
        {
            auto* b = noteButtons.add (new juce::TextButton (names[i]));
            b->getProperties().set ("segment", true);
            b->onClick = [this, i] { setNote (i); };
            addAndMakeVisible (b);
        }

        // turning the Time knob takes the delay off the tempo
        knobs[0]->onEdited = [this]
        {
            if (currentNote() == 0)
                return;
            setValue (PedalCatalog::knobId (item, 0), (float) knobs[0]->slider.getValue());
            setValue (noteId(), 0.0f);
        };
    }

    void refreshDelay()
    {
        const int note = currentNote();
        for (int i = 0; i < noteButtons.size(); ++i)
            noteButtons[i]->setToggleState (i == note, juce::dontSendNotification);

        const float timeMs = owner->getDelayTimeMs (item);
        knobs[0]->showValue (timeMs);

        echoView->setState ({ timeMs, knobValue (1) / 100.0f, knobValue (2) / 100.0f, note > 0 ? 60000.0f / owner->getTempo() : 0.0f,
                              bypass.getToggleState() });

        const bool host = owner->isTempoFromHost();
        const auto text = juce::String (juce::roundToInt (owner->getTempo())) + " BPM" + (host ? " from host" : "");
        if (text != tempoText || tapButton.isVisible() == host)
        {
            tempoText = text;
            tapButton.setVisible (! host);
            resized();
        }
        if (note != shownNote)
        {
            shownNote = note;
            repaint();
        }
    }

    float knobValue (int knob) const { return owner->apvts.getRawParameterValue (PedalCatalog::knobId (item, knob))->load(); }
    juce::String noteId() const { return PedalCatalog::suffixedId ("DELAY_NOTE", PedalCatalog::copyOf (item)); }

    void setValue (const juce::String& id, float value)
    {
        auto* param = owner->apvts.getParameter (id);
        param->beginChangeGesture();
        param->setValueNotifyingHost (param->convertTo0to1 (value));
        param->endChangeGesture();
    }

    int item;
    const PedalCatalog::Pedal& info;
    juce::String title, category;
    juce::Colour tint;
    ToggleSwitch bypass;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bypassAttachment;
    juce::OwnedArray<LabeledKnob> knobs;

    TiniAudioProcessor* owner = nullptr;

    // one graph at most, by the kind of pedal
    std::unique_ptr<GateView> gateView;
    std::unique_ptr<CompView> compView;
    std::unique_ptr<TailView> tailView;
    juce::String status;
    bool statusLit = false;

    // delay only
    std::unique_ptr<EchoView> echoView;
    juce::TextButton tapButton;
    juce::OwnedArray<juce::TextButton> noteButtons;
    juce::Rectangle<int> noteArea, tempoArea;
    juce::String tempoText;
    std::vector<double> taps;
    int shownNote = -1;

    // NAM pedal only
    std::unique_ptr<NamGuide> guide;
    std::unique_ptr<ModelSlot> modelSlot;
    std::unique_ptr<FileBrowserList> browser;
    NamEngine* captureEngine = nullptr;
    juce::File browsedFile;
};

//==============================================================================
/** The cab: the impulse response slot, its frequency curve with the two filters, and their knobs. */
class CabPage : public juce::Component
{
public:
    explicit CabPage (TiniAudioProcessor& p)
        : irSlot (p), processor (p),
          curve (*p.apvts.getParameter ("CAB_LOWCUT"), *p.apvts.getParameter ("CAB_HIGHCUT"), Theme::cabColour),
          lowCut  ("Low cut",  Theme::cabColour, 0, " Hz"),
          highCut ("High cut", Theme::cabColour, 1, " kHz")
    {
        lowCut.attach  (p.apvts, "CAB_LOWCUT");
        highCut.attach (p.apvts, "CAB_HIGHCUT");

        lowCut.setValueFormat ([] (double v) { return juce::String (juce::roundToInt (v)) + " Hz"; },
                               [] (const juce::String& t) { return t.getDoubleValue(); });
        highCut.setValueFormat ([] (double v) { return juce::String (v / 1000.0, 1) + " kHz"; },
                                [] (const juce::String& t)
                                {
                                    const double v = t.getDoubleValue();
                                    return t.containsIgnoreCase ("k") || v < 100.0 ? v * 1000.0 : v;   // "12" means 12 kHz
                                });

        lowCut.setMaxDiameter (96);
        highCut.setMaxDiameter (96);

        addAndMakeVisible (curve);
        curve.setCab (CabResponse::ofBuiltInCab());
        addAndMakeVisible (irSlot);
        addAndMakeVisible (lowCut);
        addAndMakeVisible (highCut);

        irSlot.onBrowseToggled = [this] { resized(); refresh(); };
        irSlot.neighbour = [this] (const juce::File& f, int delta) { return browser.neighbourOf (f, delta); };
        browser.onHide = [this] { irSlot.setBrowseOpen (false); };
        browser.onPick = [this] (const juce::File& file) { irSlot.loadFile (file); };
        browser.onRenamed = [this] (const juce::File& oldFile, const juce::File& newFile)
        {
            if (processor.loadedIrFile == oldFile)
                processor.loadImpulseResponse (newFile);
        };
        addAndMakeVisible (browser);
    }

    void refresh()
    {
        irSlot.refresh();
        lowCut.refreshSaved();
        highCut.refreshSaved();

        if (processor.loadedIrFile != drawnFile)
        {
            drawnFile = processor.loadedIrFile;
            const std::unique_ptr<juce::AudioFormatReader> reader { drawnFile.existsAsFile() ? processor.formatManager.createReaderFor (drawnFile) : nullptr };
            curve.setCab (reader != nullptr ? CabResponse::ofFile (*reader) : CabResponse::ofBuiltInCab());
        }

        const bool showBrowser = irSlot.isBrowseOpen();
        if (browser.isVisible() != showBrowser)
            browser.setVisible (showBrowser);

        if (showBrowser && processor.loadedIrFile != browsedFile)
        {
            browsedFile = processor.loadedIrFile;
            browser.setCurrentFile (browsedFile);
        }
    }

    void resized() override
    {
        auto b = getLocalBounds();

        // the list takes the right column, the whole height; the strip and the filters the rest
        irSlot.setListFits (getWidth() >= narrowPageWidth);
        if (irSlot.isBrowseOpen())
        {
            browser.setBounds (b.removeFromRight (300));
            b.removeFromRight (20);
        }

        irSlot.setBounds (b.removeFromTop (IrSlot::height));
        b.removeFromTop (8);

        const int cellW = 200;
        auto row = b.removeFromBottom (96 + LabeledKnob::textHeight).withSizeKeepingCentre (cellW * 2, 96 + LabeledKnob::textHeight);
        curve.setBounds (b.withTrimmedTop (4).withTrimmedBottom (12));
        lowCut.setBounds (row.removeFromLeft (cellW));
        highCut.setBounds (row);
    }

    IrSlot irSlot;
    FileBrowserList browser { FileLibrary::Kind::cabs };
    CabCurveView& getCurve() { return curve; }

private:
    TiniAudioProcessor& processor;
    juce::File browsedFile, drawnFile;
    CabCurveView curve;
    LabeledKnob lowCut, highCut;
};

//==============================================================================
/** The pin in the corner of a page: keeps the page open beside the next block that is opened. */
class PinButton : public juce::Button
{
public:
    static constexpr int size = 24;

    PinButton() : juce::Button ("pin") { setMouseCursor (juce::MouseCursor::PointingHandCursor); }

    void setPinned (bool pinned)
    {
        setToggleState (pinned, juce::dontSendNotification);
        setTooltip (pinned ? "Unpin: one page at a time" : "Pin: keep this page open beside another one");
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        const auto r = getLocalBounds().toFloat();
        if (highlighted || down || getToggleState())
        {
            g.setColour (juce::Colours::white.withAlpha (down ? 0.18f : 0.10f));
            g.fillEllipse (r);
        }
        Icons::draw (g, Icons::pin(), r.withSizeKeepingCentre (14.0f, 14.0f),
                     getToggleState() || highlighted ? Theme::textHi : Theme::textLo, 1.4f);
    }
};

//==============================================================================
/** The big area below the chain strip: shows the page of the selected block, or a page that takes
    its place (the Settings page, the tuner) until a block is clicked. A pinned block keeps its page open
    beside the selected one, in the order of the chain. Neither is part of a preset. */
class BlockEditor : public juce::Component
{
public:
    enum class Overlay { none, settings, tuner, addPedal, setup };

    explicit BlockEditor (TiniAudioProcessor& p)
        : processor (p), ampPage (p), cabPage (p)
    {
        addChildComponent (ampPage);
        addChildComponent (cabPage);
        for (size_t i = 0; i < pins.size(); ++i)
        {
            pins[i].onClick = [this, i]
            {
                if (const auto open = openBlocks(); i < open.size() && onPinClicked)
                    onPinClicked (open[i]);
            };
            addChildComponent (pins[i]);
        }
        show (PedalCatalog::ampItem);
    }

    /** Opens the page of a block: a pedal item, PedalCatalog::ampItem or cabBlock. */
    void show (int block)
    {
        closeOverlay();
        shown = block;
        updatePages();
    }

    /** Keeps the page of `block` open beside the shown one (-1: only the shown one). */
    void setPinned (int block)
    {
        pinned = block;
        updatePages();
    }

    /** Called with the block whose pin was clicked. */
    std::function<void (int)> onPinClicked;

    /** Puts `page` in place of the block page. A block click (show) or closeOverlay() brings it back. */
    void showOverlay (std::unique_ptr<juce::Component> page, Overlay kind)
    {
        closeOverlay (false);

        overlay = std::move (page);
        overlayKind = kind;
        addAndMakeVisible (*overlay);

        updatePages();
        notifyOverlay();
    }

    void closeOverlay (bool notify = true)
    {
        if (overlay == nullptr)
            return;

        removeChildComponent (overlay.get());
        overlay.reset();
        overlayKind = Overlay::none;
        updatePages();

        if (notify)
            notifyOverlay();
    }

    Overlay getOverlayKind() const { return overlayKind; }
    juce::Component* getOverlay() { return overlay.get(); }

    /** Called whenever an overlay page opened or closed. */
    std::function<void()> onOverlayChanged;

    int getShownBlock() const { return shown; }

    /** The blocks whose pages are open, as they follow each other in the chain. */
    std::vector<int> openBlocks() const
    {
        if (pinned < 0 || pinned == shown)
            return { shown };

        const auto order = processor.getChainOrder();
        const bool pinnedFirst = std::find (order.begin(), order.end(), pinned) < std::find (order.begin(), order.end(), shown);
        return pinnedFirst ? std::vector<int> { pinned, shown } : std::vector<int> { shown, pinned };
    }

    void refresh()
    {
        if (openBlocks() != laidOut)   // a block was dragged past the other
            updatePages();

        if (ampPage.isVisible())
            ampPage.refresh();
        if (cabPage.isVisible())
            cabPage.refresh();
        for (auto& page : pedalPages)
            if (page->isVisible())
                page->refresh();
    }

    void paint (juce::Graphics& g) override
    {
        // a page takes the colour of its block; the pedal picker the accent, the tuner green
        if (overlay == nullptr)
        {
            for (size_t i = 0; i < laidOut.size(); ++i)
                Theme::drawTintedPanel (g, paneArea (i).toFloat(), blockColour (laidOut[i]));
        }
        else if (overlayKind == Overlay::addPedal)
            Theme::drawTintedPanel (g, getLocalBounds().toFloat(), Theme::accent);
        else if (overlayKind == Overlay::tuner || overlayKind == Overlay::setup)
            Theme::drawTintedPanel (g, getLocalBounds().toFloat(), Theme::green);
        else
            Theme::drawPanel (g, getLocalBounds().toFloat());
    }

    void resized() override
    {
        for (size_t i = 0; i < laidOut.size(); ++i)
        {
            const auto pane = paneArea (i);
            if (auto* page = pageOf (laidOut[i]))
                page->setBounds (pane.reduced (laidOut.size() > 1 ? 24 : 32, 24));
            pins[i].setBounds (pane.getRight() - PinButton::size - 6, pane.getY() + 5, PinButton::size, PinButton::size);
        }
        if (overlay != nullptr)
            overlay->setBounds (getLocalBounds().reduced (32, 24));
    }

    AmpPage& getAmpPage() { return ampPage; }
    CabPage& getCabPage() { return cabPage; }

    /** The page of the selected block if it is a pedal. */
    PedalPage* getPedalPage() { return pedalPageOf (shown); }

    /** The open page of a block, or nullptr. */
    juce::Component* pageOf (int block)
    {
        if (block == PedalCatalog::ampItem)
            return &ampPage;
        if (block == cabBlock)
            return &cabPage;
        return pedalPageOf (block);
    }

    PinButton& getPin (size_t pane) { return pins[pane]; }

private:
    PedalPage* pedalPageOf (int block)
    {
        for (auto& page : pedalPages)
            if (page->getItem() == block)
                return page.get();
        return nullptr;
    }

    juce::Rectangle<int> paneArea (size_t pane) const
    {
        constexpr int gap = 12;
        const auto b = getLocalBounds();
        if (laidOut.size() < 2)
            return b;
        const int w = (b.getWidth() - gap) / 2;
        return pane == 0 ? b.withWidth (w) : b.withLeft (b.getRight() - w);
    }

    /** Creates, drops, shows and places the pages so they match what is open. */
    void updatePages()
    {
        laidOut = openBlocks();
        auto isOpen = [this] (int block) { return std::find (laidOut.begin(), laidOut.end(), block) != laidOut.end(); };

        pedalPages.erase (std::remove_if (pedalPages.begin(), pedalPages.end(), [&] (auto& page) { return ! isOpen (page->getItem()); }),
                          pedalPages.end());
        for (int block : laidOut)
            if (PedalCatalog::isPedal (block) && pedalPageOf (block) == nullptr)
            {
                pedalPages.push_back (std::make_unique<PedalPage> (block, processor));
                addAndMakeVisible (*pedalPages.back());
            }

        const bool pagesVisible = overlay == nullptr;
        ampPage.setVisible (pagesVisible && isOpen (PedalCatalog::ampItem));
        cabPage.setVisible (pagesVisible && isOpen (cabBlock));
        for (auto& page : pedalPages)
            page->setVisible (pagesVisible);

        for (size_t i = 0; i < pins.size(); ++i)
        {
            pins[i].setVisible (pagesVisible && i < laidOut.size());
            pins[i].setPinned (i < laidOut.size() && laidOut[i] == pinned);
            pins[i].toFront (false);
        }

        resized();
        repaint();
    }

    void notifyOverlay()
    {
        if (onOverlayChanged)
            onOverlayChanged();
    }

    TiniAudioProcessor& processor;
    AmpPage ampPage;
    CabPage cabPage;
    std::vector<std::unique_ptr<PedalPage>> pedalPages;
    std::array<PinButton, 2> pins;
    std::unique_ptr<juce::Component> overlay;
    Overlay overlayKind = Overlay::none;
    int shown = PedalCatalog::ampItem, pinned = -1;
    std::vector<int> laidOut;
};
