#pragma once

#include "../PluginProcessor.h"
#include "../StandaloneHooks.h"
#include "AudioPanel.h"
#include "Theme.h"

//==============================================================================
/** The three steps of the first start of the standalone: choose the device, set the level of the guitar, turn the
    sound on. Can be skipped at any point, and run again from Settings. */
class SetupPage : public juce::Component, private juce::Timer
{
public:
    enum Step { device, level, sound };

    /** `inputDb` gives the newest input peak in dB (what the In meter shows). */
    SetupPage (TiniAudioProcessor& p, std::function<float()> inputDb)
        : processor (p), readInput (std::move (inputDb))
    {
        if (auto* manager = StandaloneHooks::controller().deviceManager ? StandaloneHooks::controller().deviceManager() : nullptr)
        {
            audioPanel = std::make_unique<AudioPanel> (*manager, processor);
            addChildComponent (*audioPanel);
        }

        nextButton.getProperties().set ("primary", true);
        nextButton.onClick = [this] { next(); };
        backButton.setButtonText ("Back");
        backButton.onClick = [this] { showStep (step - 1); };
        skipButton.setButtonText ("Skip setup");
        skipButton.onClick = [this] { if (onClose) onClose(); };
        for (auto* b : { &nextButton, &backButton, &skipButton })
            addAndMakeVisible (b);

        showStep (device);
        startTimerHz (30);
    }

    /** The last step was finished or the setup was skipped: the owner closes the page. */
    std::function<void()> onClose;

    int getStep() const { return step; }
    juce::TextButton& getNextButton() { return nextButton; }
    juce::TextButton& getSkipButton() { return skipButton; }

    void showStep (int newStep)
    {
        step = juce::jlimit ((int) device, (int) sound, newStep);
        if (audioPanel != nullptr)
            audioPanel->setVisible (step == device);
        backButton.setVisible (step != device);
        nextButton.setButtonText (step == sound ? "Turn the sound on" : "Next");
        held = -60.0f;
        resized();
        repaint();
    }

    /** What the page says about the loudest level of the last moments (dB). */
    static juce::String judge (float db)
    {
        if (db < -45.0f)    return "No signal yet. Check the cable and the input you chose.";
        if (db < targetLow) return "Too quiet. Turn the gain on your interface up.";
        if (db <= targetHigh) return "Good level.";
        return "Too loud. Turn the gain on your interface down.";
    }

    void paint (juce::Graphics& g) override
    {
        // where we are: three short bars, filled up to this step
        for (int i = 0; i < 3; ++i)
        {
            g.setColour (i <= step ? Theme::green : Theme::trackBg);
            g.fillRoundedRectangle ((float) (getWidth() / 2 - 64 + i * 44), 4.0f, 40.0f, 4.0f, 2.0f);
        }

        static const char* const titles[] = { "Choose your audio device", "Hit your lowest string hard", "Turn the sound on" };
        static const char* const hints[] = { "Play a note: the green line under Input moves when your guitar arrives.",
                                             "Turn the gain on your interface until the level stays inside the white frame.",
                                             "Turn your speakers or headphones down first, then raise them slowly." };
        g.setColour (Theme::textHi);
        g.setFont (Theme::ui (24.0f, true, -0.02f));
        g.drawText (titles[step], titleArea, juce::Justification::centred, false);
        g.setColour (Theme::textMid);
        g.setFont (Theme::ui (14.0f));
        g.drawText (hints[step], hintArea, juce::Justification::centred, false);

        if (step == level)
            paintLevel (g);
    }

    void resized() override
    {
        auto b = getLocalBounds();
        b.removeFromTop (20);
        auto buttons = b.removeFromBottom (36);
        const int middle = step == level ? 110 : 0;
        if (step != device)   // short pages sit in the middle
            b = b.withSizeKeepingCentre (b.getWidth(), 32 + 24 + middle);
        titleArea = b.removeFromTop (32);
        hintArea = b.removeFromTop (24);

        if (audioPanel != nullptr)
            audioPanel->setBounds (b.withTrimmedTop (16).withSizeKeepingCentre (620, b.getHeight() - 16));
        levelArea = b.withTrimmedTop (32).removeFromTop (28).withSizeKeepingCentre (560, 28);

        skipButton.setBounds (buttons.removeFromLeft (110));
        nextButton.setBounds (buttons.removeFromRight (step == sound ? 160 : 100));
        buttons.removeFromRight (10);
        backButton.setBounds (buttons.removeFromRight (84));
    }

private:
    static constexpr float targetLow = -18.0f, targetHigh = -6.0f;

    void next()
    {
        if (step != sound)
        {
            showStep (step + 1);
            return;
        }

        processor.setOutputMuted (false);
        if (onClose)
            onClose();
    }

    void timerCallback() override
    {
        const float db = readInput ? readInput() : -60.0f;
        shown = db > shown ? db : juce::jmax (db, shown - 1.5f);

        // the verdict follows the loudest moment of the last two seconds, so it can be read
        if (db >= held) { held = db; holdFrames = 60; }
        else if (--holdFrames <= 0) held = juce::jmax (db, held - 1.5f);

        if (step == level)
            repaint();
    }

    void paintLevel (juce::Graphics& g)
    {
        const auto r = levelArea.toFloat();
        const bool good = held >= targetLow && held <= targetHigh;

        g.setColour (Theme::trackBg);
        g.fillRoundedRectangle (r, 8.0f);
        if (const float w = r.getWidth() * Theme::dbToUnit (shown); w > 1.0f)
        {
            juce::Graphics::ScopedSaveState state (g);
            juce::Path clip;
            clip.addRoundedRectangle (r, 8.0f);
            g.reduceClipRegion (clip);
            g.setColour (shown > -1.0f ? Theme::danger : shown > targetHigh ? Theme::ampColour : Theme::green);
            g.fillRect (r.withWidth (w));
        }

        const float from = r.getX() + r.getWidth() * Theme::dbToUnit (targetLow), to = r.getX() + r.getWidth() * Theme::dbToUnit (targetHigh);
        g.setColour (juce::Colours::white);
        g.drawRoundedRectangle (from, r.getY() - 5.0f, to - from, r.getHeight() + 10.0f, 8.0f, 2.0f);

        g.setColour (good ? Theme::green : Theme::textHi);
        g.setFont (Theme::ui (15.0f, true));
        g.drawText (judge (held), levelArea.translated (0, 44), juce::Justification::centred, false);
    }

    TiniAudioProcessor& processor;
    std::function<float()> readInput;
    std::unique_ptr<AudioPanel> audioPanel;
    juce::TextButton nextButton, backButton, skipButton;
    juce::Rectangle<int> titleArea, hintArea, levelArea;
    int step = device, holdFrames = 0;
    float shown = -60.0f, held = -60.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SetupPage)
};
