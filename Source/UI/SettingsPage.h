#pragma once

#include "../PluginProcessor.h"
#include "../StandaloneHooks.h"
#include "Theme.h"
#include "AudioInfo.h"
#include "AudioPanel.h"
#include "Widgets.h"

//==============================================================================
/** The Settings page (the gear in the header): audio device and muted start in the standalone,
    the tuner's reference pitch, and the version. It fills the whole area between the header and the footer (the chain strip
    is hidden meanwhile) until Done or the gear closes it. */
class SettingsPage : public juce::Component, private juce::Timer
{
public:
    explicit SettingsPage (TiniAudioProcessor& p) : processor (p), startMutedSwitch (Theme::green), updatesSwitch (Theme::green)
    {
        // Audio: the standalone owns the device; inside a DAW the host does.
        if (auto* manager = StandaloneHooks::controller().deviceManager ? StandaloneHooks::controller().deviceManager() : nullptr)
        {
            audioPanel = std::make_unique<AudioPanel> (*manager, processor);
            addAndMakeVisible (*audioPanel);

            startMutedSwitch.setToggleState (processor.getStartMuted(), juce::dontSendNotification);
            startMutedSwitch.onClick = [this] { processor.setStartMuted (startMutedSwitch.getToggleState()); };
            addAndMakeVisible (startMutedSwitch);

            setupButton.setButtonText ("Run setup again");
            setupButton.onClick = [this] { if (onRunSetup) onRunSetup(); };
            addAndMakeVisible (setupButton);
        }

        referenceSlider.setSliderStyle (juce::Slider::LinearHorizontal);
        referenceSlider.setRange (415.0, 466.0, 1.0);
        referenceSlider.setDoubleClickReturnValue (true, 440.0);
        referenceSlider.setValue (processor.getTunerReferenceHz(), juce::dontSendNotification);
        referenceSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 24);
        referenceSlider.setTextValueSuffix (" Hz");
        referenceSlider.setColour (juce::Slider::textBoxTextColourId, Theme::textHi);
        referenceSlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        referenceSlider.onValueChange = [this] { processor.setTunerReferenceHz ((float) referenceSlider.getValue()); };
        addAndMakeVisible (referenceSlider);

        updatesSwitch.setToggleState (processor.updates->isAutomatic(), juce::dontSendNotification);
        updatesSwitch.setTooltip ("Ask GitHub once a day if there is a newer version");
        updatesSwitch.onClick = [this] { processor.updates->setAutomatic (updatesSwitch.getToggleState()); repaint(); };
        addAndMakeVisible (updatesSwitch);

        // the page covers the chain strip, so it brings its own way back
        doneButton.setButtonText ("Done");
        doneButton.getProperties().set ("primary", true);
        doneButton.onClick = [this] { if (onClose) onClose(); };
        addAndMakeVisible (doneButton);

        updateAudioInfo();
        startTimerHz (1);
    }

    /** Called when the Done button was pressed; MainView closes the page. */
    std::function<void()> onClose;

    /** Called when the setup steps of the first start were asked for. */
    std::function<void()> onRunSetup;
    juce::TextButton& getSetupButton() { return setupButton; }

    juce::TextButton& getDoneButton() { return doneButton; }

    const juce::String& getAudioInfo() const { return audioInfo; }

    bool hasAudioSelector() const { return audioPanel != nullptr; }
    ToggleSwitch& getStartMutedSwitch() { return startMutedSwitch; }
    ToggleSwitch& getUpdatesSwitch() { return updatesSwitch; }
    juce::Slider& getReferenceSlider() { return referenceSlider; }

    void paint (juce::Graphics& g) override
    {
        g.setColour (Theme::textHi);
        g.setFont (Theme::ui (20.0f, true));
        g.drawText ("Settings", titleArea, juce::Justification::centredLeft, false);

        auto heading = [&] (const juce::String& text, juce::Rectangle<int> area)
        {
            g.setColour (Theme::textMid);
            g.setFont (Theme::ui (14.0f, true));
            g.drawText (text, area, juce::Justification::centredLeft, false);
        };

        heading ("Audio", audioHeading);
        if (audioPanel == nullptr)
        {
            g.setColour (Theme::textLo);
            g.setFont (Theme::ui (12.0f));
            g.drawText (audioInfo, audioInfoArea, juce::Justification::centredLeft, true);
            g.setColour (Theme::textLo);
            g.setFont (Theme::ui (12.0f));
            g.drawText ("The host application manages the audio device.", audioNote, juce::Justification::topLeft, true);
        }

        if (audioPanel != nullptr)
        {
            heading ("Startup", startupHeading);
            g.setColour (Theme::textHi);
            g.setFont (Theme::ui (14.0f));
            g.drawText ("Start muted", startMutedLabel, juce::Justification::centredLeft, false);
            g.setColour (Theme::textLo);
            g.setFont (Theme::ui (12.0f));
            g.drawText ("The output stays off until you unmute it.", startMutedHint, juce::Justification::centredLeft, false);
        }

        heading ("Tuner", tunerHeading);
        g.setColour (Theme::textLo);
        g.setFont (Theme::ui (12.0f));
        g.drawText ("Reference pitch (A4)", referenceLabel, juce::Justification::centredLeft, false);

        heading ("About", aboutHeading);
        g.setColour (Theme::textLo);
        g.setFont (Theme::ui (12.0f));
        g.drawText ("Check for updates", updatesLabel, juce::Justification::centredRight, false);
        g.drawText (juce::String (juce::CharPointer_UTF8 ("t\xc4\xb1n\xc4\xb1")) + " " + JucePlugin_VersionString + updateNote, aboutLines[0],
                    juce::Justification::centredLeft, false);
        g.drawText ("Typeface: Inter (SIL Open Font License 1.1)", aboutLines[1], juce::Justification::centredLeft, false);
        g.drawText ("Neural Amp Modeler core (MIT License)", aboutLines[2], juce::Justification::centredLeft, false);
        g.drawText ("Eigen (Mozilla Public License 2.0)", aboutLines[3], juce::Justification::centredLeft, false);
        g.drawText ("Free software, AGPL-3.0: github.com/Sezergumus/tini", aboutLines[4], juce::Justification::centredLeft, false);

        heading ("Shortcuts", shortcutsHeading);
        g.setFont (Theme::ui (12.0f));
        const auto keys = shortcuts();
        for (size_t i = 0; i < keys.size(); ++i)
        {
            const int rows = ((int) keys.size() + 1) / 2;
            auto cell = shortcutsArea.withTrimmedLeft (((int) i / rows) * (shortcutsArea.getWidth() / 2))
                            .withWidth (shortcutsArea.getWidth() / 2)
                            .withTrimmedTop (((int) i % rows) * 20).withHeight (20);
            g.setColour (Theme::textMid);
            g.drawText (keys[i].first, cell.removeFromLeft (92), juce::Justification::centredLeft, false);
            g.setColour (Theme::textLo);
            g.drawText (keys[i].second, cell, juce::Justification::centredLeft, false);
        }

        g.setColour (Theme::divider);
        g.fillRect (dividerX, audioHeading.getY(), 1, getHeight() - audioHeading.getY());
    }

    void resized() override
    {
        auto b = getLocalBounds();
        titleArea = b.removeFromTop (36);
        doneButton.setBounds (titleArea.removeFromRight (84).withSizeKeepingCentre (84, 32));
        b.removeFromTop (8);

        auto left = b.removeFromLeft (b.getWidth() * 60 / 100);
        dividerX = left.getRight() + 20;
        auto right = b.withTrimmedLeft (40);

        audioHeading = left.removeFromTop (24);
        left.removeFromTop (6);
        if (audioPanel == nullptr)
        {
            audioInfoArea = left.removeFromTop (20);
            audioNote = left.removeFromTop (40);
        }
        else
        {
            audioPanel->setBounds (left.withTrimmedRight (12));

            startupHeading = right.removeFromTop (24);
            right.removeFromTop (6);
            auto row = right.removeFromTop (28);
            startMutedSwitch.setBounds (row.removeFromRight (44));
            startMutedLabel = row;
            startMutedHint = right.removeFromTop (18);
            right.removeFromTop (10);
            setupButton.setBounds (right.removeFromTop (30).removeFromLeft (130));
            right.removeFromTop (20);
        }

        tunerHeading = right.removeFromTop (24);
        right.removeFromTop (6);
        referenceLabel = right.removeFromTop (20);
        referenceSlider.setBounds (right.removeFromTop (28));
        right.removeFromTop (16);

        shortcutsHeading = right.removeFromTop (24);
        right.removeFromTop (6);
        shortcutsArea = right.removeFromTop (((int) shortcuts().size() + 1) / 2 * 20);
        right.removeFromTop (14);

        aboutHeading = right.removeFromTop (24);
        updatesLabel = aboutHeading;
        updatesSwitch.setBounds (updatesLabel.removeFromRight (44));
        updatesLabel.removeFromRight (8);
        right.removeFromTop (6);
        for (auto& line : aboutLines)
            line = right.removeFromTop (18);
    }

private:
    void timerCallback() override { updateAudioInfo(); }

    /** The keys only work in the standalone: in a DAW they belong to the host. */
    std::vector<std::pair<juce::String, juce::String>> shortcuts() const
    {
        std::vector<std::pair<juce::String, juce::String>> list;
        if (audioPanel != nullptr)
            list = { { "Space", "Mute" }, { "T", "Tuner" }, { "Ctrl+Z / Y", "Undo, redo" },
                     { "Ctrl+S", "Save preset" }, { "Ctrl+K", "Search" }, { "Page Up / Dn", "Presets" } };
        list.push_back ({ "Shift+drag", "Fine control" });
        list.push_back ({ "Right click", "Knob menu" });
        return list;
    }

    void updateAudioInfo()
    {
        const auto text = AudioInfo::describe (processor);
        if (text != audioInfo)
        {
            audioInfo = text;
            repaint();
        }

        const auto status = processor.updates->getStatus();
        const auto note = status.state == Updates::State::available ? ": version " + status.version + " is available"
                        : status.checked && status.state == Updates::State::none ? juce::String (": up to date") : juce::String();
        if (note != updateNote)
        {
            updateNote = note;
            repaint();
        }
    }

    TiniAudioProcessor& processor;
    juce::String audioInfo, updateNote;
    std::unique_ptr<AudioPanel> audioPanel;
    ToggleSwitch startMutedSwitch, updatesSwitch;
    juce::Slider referenceSlider;
    juce::TextButton doneButton, setupButton;

    juce::Rectangle<int> titleArea, audioHeading, audioInfoArea, audioNote, tunerHeading, referenceLabel, aboutHeading, updatesLabel, shortcutsHeading, shortcutsArea,
                         startupHeading, startMutedLabel, startMutedHint;
    std::array<juce::Rectangle<int>, 5> aboutLines;
    int dividerX = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SettingsPage)
};
