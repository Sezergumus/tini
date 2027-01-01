#pragma once

#include "Theme.h"
#include "Icons.h"

//==============================================================================
/** The round speaker button next to the Out meter (standalone): mutes the output at once, in case of
    feedback. White with a crossed speaker while muted. */
class MuteButton : public juce::Button
{
public:
    static constexpr int size = 32;

    MuteButton() : juce::Button ("mute")
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setTooltip ("Mute the output (Space)");
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        const auto r = getLocalBounds().toFloat();
        const bool muted = getToggleState();

        g.setColour (muted ? Theme::textHi.withAlpha (down ? 0.8f : 1.0f)
                           : juce::Colours::white.withAlpha (down ? 0.20f : highlighted ? 0.15f : 0.10f));
        g.fillEllipse (r);

        Icons::draw (g, Icons::speaker (muted), juce::Rectangle<float> (17.0f, 17.0f).withCentre (r.getCentre()),
                     muted ? juce::Colours::black : Theme::textHi, 1.5f);
    }
};

//==============================================================================
/** Shown over the bottom of the Rig after a muted start, until the output is switched on. */
class MuteBanner : public juce::Component
{
public:
    static constexpr int width = 404, height = 38;

    MuteBanner()
    {
        unmuteButton.setButtonText ("Unmute");
        unmuteButton.getProperties().set ("primary", true);
        unmuteButton.onClick = [this] { if (onUnmute) onUnmute(); };
        addAndMakeVisible (unmuteButton);
    }

    std::function<void()> onUnmute;

    juce::TextButton& getUnmuteButton() { return unmuteButton; }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (juce::Colour (0xff3a3a3c));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
        g.setColour (juce::Colours::white.withAlpha (0.14f));
        g.drawRoundedRectangle (r, r.getHeight() * 0.5f, 1.0f);

        g.setColour (Theme::textHi);
        g.setFont (Theme::ui (13.0f, true));
        g.drawText ("Started muted. Check your input, then unmute.", getLocalBounds().withTrimmedLeft (18),
                    juce::Justification::centredLeft, false);
    }

    void resized() override
    {
        unmuteButton.setBounds (getLocalBounds().reduced (5).removeFromRight (78));
    }

private:
    juce::TextButton unmuteButton;
};
