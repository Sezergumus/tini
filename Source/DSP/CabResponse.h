#pragma once

#include <juce_dsp/juce_dsp.h>
#include "DefaultCab.h"

/** The frequency curve of a cabinet, for the Cab page. Worked out once when an impulse response is loaded, on the
    message thread; the audio does not use it. */
namespace CabResponse
{
    constexpr int numPoints = 240;
    constexpr float minHz = 20.0f, maxHz = 20000.0f;

    /** dB at numPoints frequencies, evenly spaced on a logarithmic axis. */
    using Curve = std::array<float, numPoints>;

    inline float frequencyAt (float unit) { return minHz * std::pow (maxHz / minHz, unit); }
    inline float unitOf (float hz)        { return std::log (hz / minHz) / std::log (maxHz / minHz); }
    inline float pointHz (int i)          { return frequencyAt ((float) i / (float) (numPoints - 1)); }

    /** Response of the first channel, smoothed over a sixth of an octave. 0 dB is the average between 100 Hz
        and 5 kHz, so a loud and a quiet file are drawn at the same height. */
    inline Curve analyse (const juce::AudioBuffer<float>& ir, double sampleRate)
    {
        Curve curve {};
        const int length = juce::jmin (ir.getNumSamples(), 1 << 17);
        if (length <= 0 || sampleRate <= 0.0)
            return curve;

        int order = 15;   // at least 32768 points, or the bass would be a few coarse steps
        while ((1 << order) < length)
            ++order;
        const int size = 1 << order;

        std::vector<float> data ((size_t) size * 2, 0.0f);
        std::copy (ir.getReadPointer (0), ir.getReadPointer (0) + length, data.begin());
        juce::dsp::FFT (order).performFrequencyOnlyForwardTransform (data.data(), true);

        const float binHz = (float) sampleRate / (float) size;
        const float halfWidth = std::pow (2.0f, 1.0f / 12.0f);
        const int lastBin = size / 2;

        float sum = 0.0f;
        int counted = 0;
        for (int i = 0; i < numPoints; ++i)
        {
            const float hz = pointHz (i);
            const int from = juce::jlimit (0, lastBin, juce::roundToInt (hz / halfWidth / binHz));
            const int to = juce::jlimit (from, lastBin, juce::roundToInt (hz * halfWidth / binHz));

            float power = 0.0f;
            for (int bin = from; bin <= to; ++bin)
                power += data[(size_t) bin] * data[(size_t) bin];
            power /= (float) (to - from + 1);

            curve[(size_t) i] = hz > (float) sampleRate * 0.5f ? -120.0f : 10.0f * std::log10 (power + 1.0e-12f);
            if (hz >= 100.0f && hz <= 5000.0f)
            {
                sum += curve[(size_t) i];
                ++counted;
            }
        }

        for (auto& db : curve)
            db -= sum / (float) counted;
        return curve;
    }

    inline Curve ofBuiltInCab() { return analyse (DefaultCab::makeBuffer(), DefaultCab::sampleRate); }

    inline Curve ofFile (juce::AudioFormatReader& reader)
    {
        juce::AudioBuffer<float> buffer (1, (int) juce::jlimit<juce::int64> (1, 1 << 17, reader.lengthInSamples));
        buffer.clear();
        reader.read (&buffer, 0, buffer.getNumSamples(), 0, true, false);
        return analyse (buffer, reader.sampleRate);
    }
}
