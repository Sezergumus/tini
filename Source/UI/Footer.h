#pragma once

#include "../PluginProcessor.h"
#include "Theme.h"
#include "Widgets.h"
#include "MuteControls.h"
#include "../StandaloneHooks.h"

//==============================================================================
/** The bottom strip of the Rig: the input meter on the left, the output meter on the right and the
    Tuner button in the middle. Each meter also carries a gain line (input / output level in dB).
    The buttons are at the height of the meter lines. (The audio device text lives on the Settings page.) */
class Footer : public juce::Component
{
public:
    static constexpr int height = 60;

    explicit Footer (TiniAudioProcessor& p)
        : processor (p), inMeter ("In"), outMeter ("Out")
    {
        inMeter.attachGain  (processor.apvts, "IN_GAIN");
        outMeter.attachGain (processor.apvts, "OUT_GAIN");
        addAndMakeVisible (inMeter);
        addAndMakeVisible (outMeter);

        tunerButton.setButtonText ("Tuner");
        tunerButton.setClickingTogglesState (false);
        tunerButton.onClick = [this] { if (onTunerClicked) onTunerClicked(); };
        addAndMakeVisible (tunerButton);

        // the host has its own mute; here the button is the quick way out of feedback
        muteButton.onClick = [this] { processor.setOutputMuted (! processor.isOutputMuted()); refresh(); };
        addChildComponent (muteButton);
        muteButton.setVisible (StandaloneHooks::controller().available());
    }

    /** Called when the Tuner button was pressed; MainView opens or closes the tuner. */
    std::function<void()> onTunerClicked;

    void setTunerOpen (bool isOpen) { tunerButton.setToggleState (isOpen, juce::dontSendNotification); }

    /** Called from the UI timer: feeds the meters. */
    void refresh()
    {
        const float inDb  = juce::Decibels::gainToDecibels (processor.inputPeak.exchange (0.0f),  -60.0f);
        const float outDb = juce::Decibels::gainToDecibels (processor.outputPeak.exchange (0.0f), -60.0f);
        inMeter.pushLevel (inDb);
        outMeter.pushLevel (outDb);

        const bool muted = processor.isOutputMuted();
        outMeter.setMuted (muted);
        muteButton.setToggleState (muted, juce::dontSendNotification);
    }

    void resized() override
    {
        auto b = getLocalBounds();

        const int meterW = juce::jlimit (160, 240, b.getWidth() / 5);
        auto left  = b.removeFromLeft (meterW);
        auto right = b.removeFromRight (meterW);
        inMeter.setBounds (left);
        outMeter.setBounds (right);
        const int lineY = outMeter.getY() + outMeter.getLinesCentreY();
        muteButton.setBounds (juce::Rectangle<int> (MuteButton::size, MuteButton::size)
                                  .withCentre ({ right.getX() - 12 - MuteButton::size / 2, lineY }));

        // The Tuner button is in the middle of the window, at the height of the meter lines and the mute button.
        tunerButton.setBounds (juce::Rectangle<int> (76, 28).withCentre ({ getLocalBounds().getCentreX(), lineY }));
    }

    juce::TextButton& getTunerButton() { return tunerButton; }

    MuteButton& getMuteButton() { return muteButton; }

    LevelMeter inMeter, outMeter;

private:
    TiniAudioProcessor& processor;
    juce::TextButton tunerButton;
    MuteButton muteButton;
};
