#pragma once

#include "Theme.h"
#include "Icons.h"
#include "../Updates.h"

//==============================================================================
/** A page tab in the header ("Rig", "Library"): flat text, the open page is bright with a line under it.
    Tabs share a radio group, so one is always lit. Adding a page means adding one more TabButton. */
class TabButton : public juce::Button
{
public:
    TabButton (const juce::String& label, int radioGroup) : juce::Button (label)
    {
        setButtonText (label);
        setClickingTogglesState (true);
        setRadioGroupId (radioGroup);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    /** Width that fits the label. */
    int getIdealWidth() const { return (int) Theme::ui (14.0f, true).getStringWidthFloat (getButtonText()) + 28; }

    void paintButton (juce::Graphics& g, bool highlighted, bool) override
    {
        auto r = getLocalBounds().toFloat();
        const bool open = getToggleState();

        // one segment of the capsule the header paints behind the tabs: the open page is a raised pill
        auto pill = r.withSizeKeepingCentre (r.getWidth() - 4.0f, 28.0f);

        if (open)
        {
            juce::Path p;
            p.addRoundedRectangle (pill, pill.getHeight() * 0.5f);
            juce::DropShadow (juce::Colours::black.withAlpha (0.4f), 4, { 0, 1 }).drawForPath (g, p);
            g.setColour (juce::Colour (0xff636366));
            g.fillPath (p);
        }
        else if (highlighted)
        {
            g.setColour (juce::Colours::white.withAlpha (0.06f));
            g.fillRoundedRectangle (pill, pill.getHeight() * 0.5f);
        }

        g.setColour (open || highlighted ? Theme::textHi : Theme::textMid);
        g.setFont (Theme::ui (14.0f, true));
        g.drawText (getButtonText(), r, juce::Justification::centred, false);
    }
};

//==============================================================================
/** Gear icon in the header: opens and closes the Settings page. Lit while the page is open. */
class GearButton : public juce::Button
{
public:
    static constexpr int size = 32;

    GearButton() : juce::Button ("settings")
    {
        setClickingTogglesState (false);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setTooltip ("Settings");
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        auto r = getLocalBounds().toFloat();

        if (highlighted || down)
        {
            g.setColour (juce::Colours::white.withAlpha (down ? 0.12f : 0.07f));
            g.fillRoundedRectangle (r, 6.0f);
        }

        Icons::draw (g, Icons::gear(), juce::Rectangle<float> (20.0f, 20.0f).withCentre (r.getCentre()),
                     getToggleState() ? Theme::accent : highlighted ? Theme::textHi : Theme::textMid, 1.6f);
    }
};

//==============================================================================
/** The small pill in the header when there is a newer release. It also shows how far the update is. */
class UpdateButton : public juce::Button
{
public:
    static constexpr int width = 68, height = 26;

    UpdateButton() : juce::Button ("update") { setMouseCursor (juce::MouseCursor::PointingHandCursor); }

    void setStatus (const Updates::Status& status)
    {
        using State = Updates::State;
        setVisible (status.state != State::none);

        const auto text = status.state == State::downloading ? juce::String (status.percent) + " %"
                        : status.state == State::installing  ? juce::String ("Installing")
                        : status.state == State::installed   ? juce::String ("Restart")
                                                             : juce::String ("Update");
        const bool click = status.state == State::available || status.state == State::failed;
        if (text == getButtonText() && click == clickable)
            return;

        clickable = click;
        setButtonText (text);
        setMouseCursor (click ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        setTooltip (click ? "Version " + status.version + " is ready to install"
                    : status.state == State::installed ? juce::String ("The new version loads when you restart your DAW") : juce::String());
        repaint();
    }

    bool isClickable() const { return clickable; }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        const auto r = getLocalBounds().toFloat();
        const bool hot = clickable && highlighted;
        g.setColour (clickable ? Theme::accent.withAlpha (down ? 0.36f : hot ? 0.30f : 0.20f) : juce::Colours::white.withAlpha (0.08f));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
        g.setColour (clickable ? Theme::light (Theme::accent) : Theme::textMid);
        g.setFont (getButtonText().endsWithChar ('%') ? Theme::mono (12.0f, true) : Theme::ui (12.0f, true));
        g.drawText (getButtonText(), getLocalBounds(), juce::Justification::centred, false);
    }

private:
    bool clickable = false;
};

//==============================================================================
/** Minimise / fit-to-screen / close, drawn flat at the right end of the header. Standalone only. */
class WindowButton : public juce::Button
{
public:
    enum class Kind { minimise, maximise, close };

    static constexpr int width = 44, height = 32;

    explicit WindowButton (Kind k)
        : juce::Button (k == Kind::minimise ? "window_minimise" : k == Kind::maximise ? "window_maximise" : "window_close"),
          kind (k)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setTooltip (k == Kind::minimise ? "Minimise" : k == Kind::maximise ? "Fit to screen" : "Close");
    }

    /** Maximise shows two overlapping squares while the window is fitted to the screen. */
    void setFitted (bool isFitted)
    {
        if (fitted == isFitted)
            return;
        fitted = isFitted;
        repaint();
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        auto r = getLocalBounds().toFloat();

        if (highlighted || down)
        {
            g.setColour (kind == Kind::close ? Theme::danger.withAlpha (down ? 0.85f : 1.0f)
                                             : juce::Colours::white.withAlpha (down ? 0.12f : 0.07f));
            g.fillRoundedRectangle (r.reduced (2.0f, 0.0f), 6.0f);
        }

        g.setColour (highlighted && kind == Kind::close ? juce::Colours::white : highlighted ? Theme::textHi : Theme::textMid);

        const auto c = r.getCentre();
        const juce::PathStrokeType stroke (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        juce::Path p;

        switch (kind)
        {
            case Kind::minimise:
                p.startNewSubPath (c.x - 5.0f, c.y + 0.5f);
                p.lineTo (c.x + 5.0f, c.y + 0.5f);
                break;

            case Kind::maximise:
                if (fitted)
                {
                    p.addRectangle (c.x - 5.0f, c.y - 2.0f, 7.0f, 7.0f);
                    p.startNewSubPath (c.x - 2.0f, c.y - 2.0f);
                    p.lineTo (c.x - 2.0f, c.y - 5.0f);
                    p.lineTo (c.x + 5.0f, c.y - 5.0f);
                    p.lineTo (c.x + 5.0f, c.y + 2.0f);
                    p.lineTo (c.x + 2.0f, c.y + 2.0f);
                }
                else
                {
                    p.addRectangle (c.x - 5.0f, c.y - 5.0f, 10.0f, 10.0f);
                }
                break;

            case Kind::close:
                p.startNewSubPath (c.x - 5.0f, c.y - 5.0f);  p.lineTo (c.x + 5.0f, c.y + 5.0f);
                p.startNewSubPath (c.x + 5.0f, c.y - 5.0f);  p.lineTo (c.x - 5.0f, c.y + 5.0f);
                break;
        }

        g.strokePath (p, stroke);
    }

    Kind getKind() const { return kind; }

private:
    Kind kind;
    bool fitted = false;
};
