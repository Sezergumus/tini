#pragma once

#include "../PluginProcessor.h"
#include "../LatencyProbe.h"
#include "Theme.h"

//==============================================================================
/** The audio device settings of the standalone, in the app's own look: driver, device, channels, sample
    rate and buffer, a live level under the input, and the round-trip latency as the one big number.
    Every choice is applied right away; if the driver refuses it, its message is shown instead of the
    line under the latency. */
class AudioPanel : public juce::Component, private juce::ChangeListener, private juce::Timer
{
public:
    AudioPanel (juce::AudioDeviceManager& m, TiniAudioProcessor& p)
        : manager (m), processor (p), inputLevel (m.getInputLevelGetter())
    {
        for (auto* row : { &driver, &outputDevice, &inputDevice, &input, &output, &rate })
        {
            addAndMakeVisible (row->box);
            row->box.setTextWhenNothingSelected ("None");
            row->box.setTextWhenNoChoicesAvailable ("None");
        }

        driver.box.onChange       = [this] { chooseDriver(); };
        outputDevice.box.onChange = [this] { chooseDevice (false); };
        inputDevice.box.onChange  = [this] { chooseDevice (true); };
        input.box.onChange        = [this] { chooseChannels (true); };
        output.box.onChange       = [this] { chooseChannels (false); };
        rate.box.onChange         = [this]
        {
            auto setup = manager.getAudioDeviceSetup();
            setup.sampleRate = rate.box.getSelectedId();
            applySetup (setup);
        };

        controlPanelButton.setButtonText ("Driver panel");
        controlPanelButton.setTooltip ("Open the settings of the audio driver");
        controlPanelButton.onClick = [this]
        {
            if (auto* device = manager.getCurrentAudioDevice())
                if (device->showControlPanel())
                {
                    manager.closeAudioDevice();
                    manager.restartLastAudioDevice();
                }
        };
        addChildComponent (controlPanelButton);

        manager.addChangeListener (this);
        refresh();
        startTimerHz (30);
    }

    ~AudioPanel() override { manager.removeChangeListener (this); }

    void paint (juce::Graphics& g) override
    {
        g.setFont (Theme::ui (14.0f));
        g.setColour (Theme::textMid);
        for (auto* row : { &driver, &outputDevice, &inputDevice, &input, &output, &rate })
            if (row->box.isVisible())
                g.drawText (row->label, labelArea (row->box.getBounds()), juce::Justification::centredLeft, true);

        // the input as it arrives, so a wrong channel shows at once
        g.setColour (Theme::trackBg);
        g.fillRoundedRectangle (levelArea.toFloat(), 2.5f);
        if (shownLevel > 0.005f)
        {
            g.setColour (shownLevel > 0.985f ? Theme::danger : Theme::green);
            g.fillRoundedRectangle (levelArea.toFloat().withWidth ((float) levelArea.getWidth() * shownLevel), 2.5f);
        }

        if (! bufferButtons.isEmpty())
        {
            g.setColour (Theme::textMid);
            g.setFont (Theme::ui (14.0f));
            g.drawText ("Buffer", labelArea (bufferArea), juce::Justification::centredLeft, false);
            g.setColour (juce::Colour (0x3d767680));
            g.fillRoundedRectangle (bufferArea.toFloat(), 9.0f);
        }

        g.setColour (Theme::textHi);
        g.setFont (Theme::ui (38.0f, true, -0.02f));
        g.drawText (latencyText, latencyArea, juce::Justification::centredLeft, false);
        g.setColour (error.isNotEmpty() ? Theme::danger : Theme::textMid);
        g.setFont (Theme::ui (14.0f));
        g.drawText (error.isNotEmpty() ? error : latencyHint, hintArea, juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto b = getLocalBounds();
        auto next = [&] (int gap) { auto r = b.removeFromTop (rowHeight).withTrimmedLeft (labelWidth); b.removeFromTop (gap); return r; };

        driver.box.setBounds (next (rowGap));
        outputDevice.box.setBounds (next (rowGap));
        if (inputDevice.box.isVisible())
            inputDevice.box.setBounds (next (rowGap));
        input.box.setBounds (next (6));
        levelArea = b.removeFromTop (5).withTrimmedLeft (labelWidth);
        b.removeFromTop (rowGap + 2);
        output.box.setBounds (next (rowGap));
        rate.box.setBounds (next (rowGap));

        bufferArea = next (10);
        auto segments = bufferArea;
        for (int i = 0; i < bufferButtons.size(); ++i)
            bufferButtons[i]->setBounds (segments.removeFromLeft (segments.getWidth() / (bufferButtons.size() - i)));

        latencyArea = b.removeFromTop (44).withTrimmedLeft (labelWidth);
        controlPanelButton.setBounds (latencyArea.removeFromRight (108).withSizeKeepingCentre (108, 30));
        hintArea = b.removeFromTop (20).withTrimmedLeft (labelWidth);
    }

private:
    struct Row
    {
        explicit Row (const char* text) : label (text) {}

        juce::String label;
        juce::ComboBox box;
    };

    static constexpr int labelWidth = 116, rowHeight = 32, rowGap = 8, pairId = 1000;

    static juce::Rectangle<int> labelArea (juce::Rectangle<int> control)
    {
        return control.withX (0).withWidth (labelWidth - 8);
    }

    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }

    void timerCallback() override
    {
        const float db = juce::Decibels::gainToDecibels ((float) inputLevel->getCurrentLevel(), -60.0f);
        const float level = Theme::dbToUnit (db);
        if (std::abs (level - shownLevel) > 0.002f)
        {
            shownLevel = level;
            repaint (levelArea);
        }

        updateLatency();
    }

    void updateLatency()
    {
        const auto info = LatencyProbe::query();
        const double ms = LatencyProbe::roundTripMs (info, processor.getLatencySamples());

        if (++cpuTicks >= 30)   // once a second, or the number could not be read
        {
            cpuTicks = 0;
            cpuPercent = juce::roundToInt (manager.getCpuUsage() * 100.0);
        }

        const auto text = ms >= 0.0 ? juce::String (ms, 1) + " ms" : juce::String ("No audio");
        auto hint = ms < 0.0  ? juce::String ("Choose a device to start")
                        : ms < 12.0 ? juce::String ("Round trip, comfortable to play")
                        : ms < 25.0 ? juce::String ("Round trip, a slight delay")
                                    : juce::String ("Round trip, try a smaller buffer or an ASIO driver");

        if (ms >= 0.0)
            hint << juce::String (juce::CharPointer_UTF8 (" \xc2\xb7 ")) << "CPU " << cpuPercent << " %";

        if (text != latencyText || hint != latencyHint)
        {
            latencyText = text;
            latencyHint = hint;
            repaint();
        }
    }

    //==========================================================================
    /** Reads everything from the device manager again. */
    void refresh()
    {
        constexpr auto quiet = juce::dontSendNotification;

        const auto& types = manager.getAvailableDeviceTypes();
        driver.box.clear (quiet);
        for (int i = 0; i < types.size(); ++i)
            driver.box.addItem (types[i]->getTypeName(), i + 1);

        auto* type = manager.getCurrentDeviceTypeObject();
        driver.box.setSelectedId (type != nullptr ? types.indexOf (type) + 1 : 0, quiet);

        const bool separate = type != nullptr && type->hasSeparateInputsAndOutputs();
        const auto setup = manager.getAudioDeviceSetup();
        outputDevice.label = separate ? "Output device" : "Device";
        inputDevice.box.setVisible (separate);
        fillDevices (outputDevice.box, type, false, setup.outputDeviceName);
        fillDevices (inputDevice.box, type, true, setup.inputDeviceName);

        auto* device = manager.getCurrentAudioDevice();
        fillChannels (input.box, device != nullptr ? device->getInputChannelNames() : juce::StringArray(),
                      device != nullptr ? device->getActiveInputChannels() : juce::BigInteger(), true);
        fillChannels (output.box, device != nullptr ? device->getOutputChannelNames() : juce::StringArray(),
                      device != nullptr ? device->getActiveOutputChannels() : juce::BigInteger(), false);

        rate.box.clear (quiet);
        if (device != nullptr)
        {
            for (const double r : device->getAvailableSampleRates())
                rate.box.addItem (juce::String (r / 1000.0, 1) + " kHz", juce::roundToInt (r));
            rate.box.setSelectedId (juce::roundToInt (device->getCurrentSampleRate()), quiet);
        }

        fillBuffers (device);
        controlPanelButton.setVisible (device != nullptr && device->hasControlPanel());

        updateLatency();
        resized();
        repaint();
    }

    static void fillDevices (juce::ComboBox& box, juce::AudioIODeviceType* type, bool inputs, const juce::String& current)
    {
        box.clear (juce::dontSendNotification);
        if (type == nullptr)
            return;

        const auto names = type->getDeviceNames (inputs);
        for (int i = 0; i < names.size(); ++i)
            box.addItem (names[i], i + 1);
        box.setSelectedId (names.indexOf (current) + 1, juce::dontSendNotification);
    }

    /** Inputs can be one channel (a guitar: it plays on both sides) or a pair; outputs are pairs. */
    static void fillChannels (juce::ComboBox& box, const juce::StringArray& names, const juce::BigInteger& active, bool singles)
    {
        box.clear (juce::dontSendNotification);

        if (singles || names.size() == 1)
            for (int i = 0; i < names.size(); ++i)
                box.addItem (names[i], i + 1);

        for (int i = 0; i + 1 < names.size(); i += 2)
            box.addItem (names[i] + " + " + names[i + 1].fromLastOccurrenceOf (" ", false, false), pairId + i);

        const int first = active.findNextSetBit (0);
        if (first >= 0)
            box.setSelectedId (active.countNumberOfSetBits() > 1 ? pairId + first : first + 1, juce::dontSendNotification);
    }

    void fillBuffers (juce::AudioIODevice* device)
    {
        bufferButtons.clear();
        if (device == nullptr)
            return;

        const auto available = device->getAvailableBufferSizes();
        const int current = device->getCurrentBufferSizeSamples();

        juce::SortedSet<int> sizes;
        for (const int size : { 64, 128, 256, 512, 1024 })
            if (available.contains (size))
                sizes.add (size);
        if (sizes.size() < 2)   // a driver with sizes of its own
            for (const int size : available)
                if (size >= 64 && sizes.size() < 5)
                    sizes.add (size);
        sizes.add (current);

        for (const int size : sizes)
        {
            auto* b = bufferButtons.add (new juce::TextButton (juce::String (size)));
            b->getProperties().set ("segment", true);
            b->setToggleState (size == current, juce::dontSendNotification);
            b->onClick = [this, size]
            {
                // applying the size rebuilds these buttons: do it after the click has returned
                juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<AudioPanel> (this), size]
                {
                    if (safe == nullptr)
                        return;
                    auto setup = safe->manager.getAudioDeviceSetup();
                    setup.bufferSize = size;
                    safe->applySetup (setup);
                });
            };
            addAndMakeVisible (b);
        }
    }

    //==========================================================================
    void chooseDriver()
    {
        error = {};
        if (auto* type = manager.getAvailableDeviceTypes()[driver.box.getSelectedId() - 1])
            manager.setCurrentAudioDeviceType (type->getTypeName(), true);
        refresh();
    }

    void chooseDevice (bool isInput)
    {
        auto setup = manager.getAudioDeviceSetup();
        const auto name = (isInput ? inputDevice : outputDevice).box.getText();

        if (isInput || ! inputDevice.box.isVisible())
        {
            setup.inputDeviceName = name;
            setup.useDefaultInputChannels = true;
        }
        if (! isInput)
        {
            setup.outputDeviceName = name;
            setup.useDefaultOutputChannels = true;
        }
        applySetup (setup);
    }

    void chooseChannels (bool isInput)
    {
        const int id = (isInput ? input : output).box.getSelectedId();
        if (id <= 0)
            return;

        juce::BigInteger channels;
        channels.setRange (id >= pairId ? id - pairId : id - 1, id >= pairId ? 2 : 1, true);

        auto setup = manager.getAudioDeviceSetup();
        (isInput ? setup.inputChannels : setup.outputChannels) = channels;
        (isInput ? setup.useDefaultInputChannels : setup.useDefaultOutputChannels) = false;
        applySetup (setup);
    }

    void applySetup (const juce::AudioDeviceManager::AudioDeviceSetup& setup)
    {
        error = manager.setAudioDeviceSetup (setup, true);
        refresh();
    }

    juce::AudioDeviceManager& manager;
    TiniAudioProcessor& processor;
    juce::AudioDeviceManager::LevelMeter::Ptr inputLevel;

    Row driver { "Driver" }, outputDevice { "Device" }, inputDevice { "Input device" },
        input { "Input" }, output { "Output" }, rate { "Sample rate" };
    juce::OwnedArray<juce::TextButton> bufferButtons;
    juce::TextButton controlPanelButton;

    juce::Rectangle<int> levelArea, bufferArea, latencyArea, hintArea;
    juce::String latencyText, latencyHint, error;
    float shownLevel = 0.0f;
    int cpuTicks = 29, cpuPercent = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioPanel)
};
