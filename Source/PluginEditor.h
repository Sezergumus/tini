#pragma once

#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "UI/MainView.h"

//==============================================================================
/** Thin host window around a MainView. A bigger window is used for both: up to 125 % everything just grows, past
    that half of the gain goes into more room for the pages. Any shape of window works. */
class TiniAudioProcessorEditor : public juce::AudioProcessorEditor
{
public:
    explicit TiniAudioProcessorEditor (TiniAudioProcessor&);
    ~TiniAudioProcessorEditor() override = default;

    void resized() override;

    /** How much the UI is scaled in a window of this size. */
    static float scaleFor (int width, int height);

private:
    MainView view;
    juce::ComponentBoundsConstrainer constrainer;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TiniAudioProcessorEditor)
};
