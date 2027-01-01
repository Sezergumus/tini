#pragma once

#include <JuceHeader.h>

/** How long the reverb of juce::dsp::Reverb rings, worked out from its feedback: the loop gain of its combs and the
    low pass inside them. Seconds until a frequency has dropped by 60 dB. */
namespace ReverbTail
{
    inline float seconds (float size, float damping, float hz, double sampleRate = 48000.0)
    {
        // the constants of juce::Reverb (Freeverb): eight combs, their mean length at any sample rate
        constexpr float combSeconds = 1378.0f / 44100.0f;
        const float feedback = 0.7f + 0.28f * size;
        const float d = 0.4f * damping;

        const float w = juce::MathConstants<float>::twoPi * hz / (float) sampleRate;
        const float lowPass = (1.0f - d) / std::sqrt (1.0f + d * d - 2.0f * d * std::cos (w));
        return -3.0f * combSeconds / std::log10 (feedback * lowPass);
    }
}
