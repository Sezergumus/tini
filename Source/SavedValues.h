#pragma once

#include <JuceHeader.h>

/** What the preset that is loaded says about a parameter. The processor implements it; the knobs ask it where their
    saved value is, without knowing the processor. Message thread only. */
struct SavedValues
{
    virtual ~SavedValues() = default;

    /** Plain value of a parameter in the loaded preset; nothing while the setup is untitled. */
    virtual std::optional<float> getSavedValue (const juce::String& parameterID) const = 0;
};
