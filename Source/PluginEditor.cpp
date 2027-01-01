#include "PluginProcessor.h"
#include "PluginEditor.h"

//==============================================================================
TiniAudioProcessorEditor::TiniAudioProcessorEditor (TiniAudioProcessor& p)
    : AudioProcessorEditor (&p), view (p)
{
    addAndMakeVisible (view);

    constrainer.setMinimumSize (Theme::designWidth * 3 / 4, Theme::designHeight * 3 / 4);
    setConstrainer (&constrainer);
    setResizable (true, true);

    setSize (Theme::designWidth, Theme::designHeight);
}

float TiniAudioProcessorEditor::scaleFor (int width, int height)
{
    constexpr float justGrows = 1.25f;
    const float fit = juce::jmin ((float) width / (float) Theme::designWidth, (float) height / (float) Theme::designHeight);
    return fit <= justGrows ? fit : justGrows + (fit - justGrows) * 0.5f;
}

void TiniAudioProcessorEditor::resized()
{
    const float scale = scaleFor (getWidth(), getHeight());

    view.setTransform (juce::AffineTransform::scale (scale));
    view.setBounds (0, 0, juce::roundToInt ((float) getWidth() / scale), juce::roundToInt ((float) getHeight() / scale));
}
