#pragma once

#include "Theme.h"
#include "../DSP/NamEngine.h"

//==============================================================================
/** Takes the place of the knobs while a NAM slot has no model to play: says what to do next, takes a dropped
    .nam file, and explains a file that could not be read in plain words (the raw error is under Details). */
class NamGuide : public juce::Component, public juce::FileDragAndDropTarget
{
public:
    /** `meanwhile` says what is heard as long as there is no model. */
    explicit NamGuide (const juce::String& subject, const juce::String& meanwhile)
        : what (subject), fallback (meanwhile)
    {
        chooseButton.getProperties().set ("primary", true);
        chooseButton.onClick = [this] { if (onChoose) onChoose(); };
        addAndMakeVisible (chooseButton);

        sideButton.onClick = [this]
        {
            if (! failed)
            {
                juce::URL ("https://www.tone3000.com").launchInDefaultBrowser();
                return;
            }
            showDetails = ! showDetails;
            updateText();
        };
        addAndMakeVisible (sideButton);
        updateText();
    }

    std::function<void()> onChoose;
    std::function<void (const juce::File&)> onDrop;

    /** True if a slot in this state has nothing to show but the guide. */
    static bool isNeeded (const NamEngine& engine)
    {
        const auto state = engine.getStatus().state;
        return state == NamEngine::Status::State::empty || state == NamEngine::Status::State::failed;
    }

    /** Called from the UI timer. */
    void refresh (const NamEngine& engine)
    {
        const auto status = engine.getStatus();
        const bool nowFailed = status.state == NamEngine::Status::State::failed;
        const auto newFile = engine.getFile().getFileName();
        const bool nowPlaying = engine.hasModel();

        if (nowFailed == failed && newFile == fileName && status.message == message && nowPlaying == stillPlaying)
            return;

        failed = nowFailed;
        fileName = newFile;
        message = status.message;
        stillPlaying = nowPlaying;
        showDetails = false;
        updateText();
    }

    bool isShowingError() const { return failed; }
    const juce::String& getTitle() const { return title; }
    const juce::String& getBody() const { return body; }
    juce::TextButton& getChooseButton() { return chooseButton; }
    juce::TextButton& getSideButton() { return sideButton; }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (highlight ? Theme::accent.withAlpha (0.12f) : juce::Colours::black.withAlpha (0.18f));
        g.fillRoundedRectangle (r, 14.0f);

        juce::Path outline, dashed;
        outline.addRoundedRectangle (r, 14.0f);
        const float dashes[] = { 6.0f, 5.0f };
        juce::PathStrokeType (1.4f).createDashedStroke (dashed, outline, dashes, 2);
        g.setColour (highlight ? Theme::accent : Theme::textLo);
        g.fillPath (dashed);

        g.setColour (Theme::textHi);
        g.setFont (Theme::ui (20.0f, true, -0.01f));
        g.drawText (title, titleArea, juce::Justification::centred, true);
        g.setColour (Theme::textMid);
        g.setFont (Theme::ui (13.0f));
        g.drawFittedText (body, bodyArea, juce::Justification::centredTop, 4);
    }

    void resized() override
    {
        auto b = getLocalBounds().reduced (24, 12);
        const int textH = showDetails ? 76 : 40;
        b = b.withSizeKeepingCentre (juce::jmin (b.getWidth(), 520), 28 + 8 + textH + 16 + 34);
        titleArea = b.removeFromTop (28);
        b.removeFromTop (8);
        bodyArea = b.removeFromTop (textH);
        b.removeFromTop (16);

        auto row = b.removeFromTop (34).withSizeKeepingCentre (150 + 10 + 150, 34);
        chooseButton.setBounds (row.removeFromLeft (150));
        row.removeFromLeft (10);
        sideButton.setBounds (row);
    }

    //==========================================================================
    bool isInterestedInFileDrag (const juce::StringArray& paths) override
    {
        return paths.size() == 1 && paths[0].endsWithIgnoreCase (".nam");   // several files or a zip: the library sorts them
    }
    void fileDragEnter (const juce::StringArray&, int, int) override { highlight = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override            { highlight = false; repaint(); }
    void filesDropped (const juce::StringArray& paths, int, int) override
    {
        highlight = false;
        repaint();
        if (onDrop)
            onDrop (juce::File (paths[0]));
    }

private:
    void updateText()
    {
        if (failed)
        {
            title = "This file could not be read";
            body = "\"" + fileName + "\" may be damaged or only partly downloaded.\n"
                 + (stillPlaying ? juce::String ("Your previous sound is still playing.") : fallback);
            if (showDetails)
                body << "\n" << message.replaceCharacters ("\r\n", "  ");
        }
        else
        {
            title = "Drop a .nam file here";
            body = "A .nam file is a capture of a real " + what + ". There are thousands of free ones.\n" + fallback;
        }

        chooseButton.setButtonText (failed ? "Choose another file" : "Choose a file");
        sideButton.setButtonText (! failed ? "Open TONE3000" : showDetails ? "Hide details" : "Details");
        sideButton.setTooltip (failed ? juce::String() : juce::String ("Opens tone3000.com in your browser"));
        resized();
        repaint();
    }

    juce::String what, fallback, title, body, fileName, message;
    bool failed = false, stillPlaying = false, showDetails = false, highlight = false;
    juce::TextButton chooseButton, sideButton;
    juce::Rectangle<int> titleArea, bodyArea;
};
