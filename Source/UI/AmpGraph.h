#pragma once

#include "PedalGraphs.h"

//==============================================================================
/** Turns the samples of a SampleFifo into a smooth line over the same logarithmic axis as the cab curve. */
class SpectrumLine
{
public:
    static constexpr int numPoints = 120;
    static constexpr float floorDb = -84.0f;

    /** Takes what is new in `fifo`. Returns false if the line did not move. */
    bool update (SampleFifo& fifo, double sampleRate)
    {
        std::array<float, 2048> chunk;
        bool fresh = false;
        for (int n = fifo.read (chunk.data(), (int) chunk.size()); n > 0; n = fifo.read (chunk.data(), (int) chunk.size()))
        {
            fresh = true;
            for (int i = 0; i < n; ++i)
            {
                ring[(size_t) write] = chunk[(size_t) i];
                write = (write + 1) % size;
            }
        }

        if (fresh && sampleRate > 0.0)
            analyse (sampleRate);
        else if (++idleFrames > 6)   // no audio: the line sinks
            target.fill (floorDb);

        bool moved = false;
        for (size_t i = 0; i < level.size(); ++i)
        {
            const float next = target[i] > level[i] ? level[i] + (target[i] - level[i]) * 0.6f
                                                    : juce::jmax (target[i], level[i] - 2.0f);
            moved = moved || std::abs (next - level[i]) > 0.01f;
            level[i] = next;
        }
        return moved;
    }

    float at (int point) const { return level[(size_t) point]; }
    static float pointHz (int point) { return CabResponse::frequencyAt ((float) point / (float) (numPoints - 1)); }

private:
    static constexpr int order = 12, size = 1 << order;

    void analyse (double sampleRate)
    {
        idleFrames = 0;
        for (int i = 0; i < size; ++i)
            data[(size_t) i] = ring[(size_t) ((write + i) % size)];
        std::fill (data.begin() + size, data.end(), 0.0f);
        window.multiplyWithWindowingTable (data.data(), (size_t) size);
        fft.performFrequencyOnlyForwardTransform (data.data(), true);

        const float binHz = (float) sampleRate / (float) size;
        const float halfStep = std::pow (CabResponse::maxHz / CabResponse::minHz, 0.5f / (float) (numPoints - 1));
        for (int i = 0; i < numPoints; ++i)
        {
            const float hz = pointHz (i), bin = hz / binHz;
            const int from = (int) std::ceil (hz / halfStep / binHz), to = juce::jmin (size / 2, (int) (hz * halfStep / binHz));

            float peak = 0.0f;
            for (int b = from; b <= to; ++b)
                peak = juce::jmax (peak, data[(size_t) b]);
            if (to < from && bin < (float) (size / 2))   // in the bass several points share a bin
                peak = juce::jmap (bin - std::floor (bin), data[(size_t) bin], data[(size_t) bin + 1]);

            // a guitar falls off towards the top: 3 dB per octave around 1 kHz brings it level to the eye
            const float db = juce::Decibels::gainToDecibels (peak * 4.0f / (float) size, -120.0f) + 3.0f * std::log2 (hz / 1000.0f);
            target[(size_t) i] = juce::jlimit (floorDb, 0.0f, db);
        }
    }

    static std::array<float, numPoints> silence() { std::array<float, numPoints> a; a.fill (floorDb); return a; }

    juce::dsp::FFT fft { order };
    juce::dsp::WindowingFunction<float> window { (size_t) size, juce::dsp::WindowingFunction<float>::hann, false };
    std::array<float, size> ring {};
    std::array<float, size * 2> data {};
    std::array<float, numPoints> target = silence(), level = silence();
    int write = 0, idleFrames = 0;
};

//==============================================================================
/** The tone of the amp: the curve that Low, Mid and High make, over the live spectrum of what leaves the amp. The
    three points are dragged up and down; a double click puts one back to 0 dB. */
class ToneCurveView : public juce::Component, public juce::SettableTooltipClient
{
public:
    ToneCurveView (TiniAudioProcessor& p, juce::Colour colour)
        : tint (colour), processor (p),
          params { p.apvts.getParameter ("LOW"), p.apvts.getParameter ("MID"), p.apvts.getParameter ("HIGH") }
    {
        for (size_t i = 0; i < 3; ++i)
        {
            attachments[i] = std::make_unique<juce::ParameterAttachment> (*params[i], [this, i] (float v) { values[i] = v; update(); });
            attachments[i]->sendInitialUpdate();
        }
        setTooltip ("Drag a point up or down. Behind the curve: the sound of the amp");
    }

    ~ToneCurveView() override { rest(); }

    /** Once per UI frame while the page shows. */
    void refresh()
    {
        processor.ampSpectrum.setActive (true);
        if (++frames % 2 == 0 && spectrum.update (processor.ampSpectrum, processor.getSampleRate()))
            repaint();
    }

    /** When the page closes: the audio thread stops copying. */
    void rest() { processor.ampSpectrum.setActive (false); }

    /** dB of the tone controls at a frequency. */
    float levelAt (float hz) const
    {
        double gain = 1.0;
        for (const auto& band : bands)
            gain *= band->getMagnitudeForFrequency (hz, 48000.0);
        return (float) juce::Decibels::gainToDecibels (gain, -60.0);
    }

    juce::Point<float> handleCentre (int i) const
    {
        return { xOf (TiniAudioProcessor::toneHz[(size_t) i]), juce::jlimit (11.0f, (float) getHeight() - 11.0f, yOf (dbOf (i))) };
    }

    float dbOf (int i) const { return TiniAudioProcessor::toneDb (values[(size_t) i]); }
    const SpectrumLine& getSpectrum() const { return spectrum; }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        drawGraphField (g, r);

        juce::Graphics::ScopedSaveState state (g);
        juce::Path clip;
        clip.addRoundedRectangle (r, 12.0f);
        g.reduceClipRegion (clip);

        // the sound
        juce::Path sound;
        sound.startNewSubPath (0.0f, r.getBottom() + 2.0f);
        for (int i = 0; i < SpectrumLine::numPoints; ++i)
            sound.lineTo (r.getWidth() * (float) i / (float) (SpectrumLine::numPoints - 1),
                          r.getBottom() + 2.0f - (r.getHeight() + 2.0f) * (1.0f - spectrum.at (i) / SpectrumLine::floorDb));
        sound.lineTo (r.getRight(), r.getBottom() + 2.0f);
        sound.closeSubPath();
        g.setColour (juce::Colours::white.withAlpha (0.12f));
        g.fillPath (sound);

        drawFrequencyGrid (g, r);
        g.setColour (juce::Colours::white.withAlpha (0.16f));
        g.fillRect (0.0f, yOf (0.0f), r.getWidth(), 1.0f);

        juce::Path line;
        constexpr int steps = 160;
        for (int i = 0; i <= steps; ++i)
        {
            const float unit = (float) i / (float) steps;
            const juce::Point<float> at (unit * r.getWidth(), juce::jlimit (-10.0f, r.getHeight() + 10.0f, yOf (levelAt (CabResponse::frequencyAt (unit)))));
            if (i == 0) line.startNewSubPath (at); else line.lineTo (at);
        }
        g.setColour (tint);
        g.strokePath (line, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        g.setFont (Theme::mono (12.0f, true));
        for (int i = 0; i < 3; ++i)
        {
            const auto at = handleCentre (i);
            drawGraphHandle (g, at, hot == i);

            // the value only where the pointer is: the knob below says it too
            if (hot == i)
            {
                const auto text = juce::String (dbOf (i) > 0.05f ? "+" : "") + juce::String (dbOf (i), 1) + " dB";
                g.setColour (Theme::textHi);
                g.drawText (text, juce::Rectangle<float> (70.0f, 16.0f).withCentre ({ at.x, at.y < 36.0f ? at.y + 24.0f : at.y - 24.0f }), juce::Justification::centred, false);
            }
        }
    }

    void mouseMove (const juce::MouseEvent& e) override { setHot (nearest (e.position)); }
    void mouseExit (const juce::MouseEvent&) override   { if (dragged < 0) setHot (-1); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragged = nearest (e.position);
        setHot (dragged);
        if (dragged < 0)
            return;
        attachments[(size_t) dragged]->beginGesture();
        grabOffset = e.position.y - handleCentre (dragged).y;
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragged < 0)
            return;
        const float db = topDb * (1.0f - 2.0f * (e.position.y - grabOffset) / (float) juce::jmax (1, getHeight()));
        attachments[(size_t) dragged]->setValueAsPartOfGesture (juce::jlimit (0.0f, 10.0f, 5.0f + db / TiniAudioProcessor::toneRangeDb * 5.0f));
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragged >= 0)
            attachments[(size_t) dragged]->endGesture();
        dragged = -1;
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (const int i = nearest (e.position); i >= 0)
            attachments[(size_t) i]->setValueAsCompleteGesture (5.0f);
    }

private:
    static constexpr float topDb = 18.0f;

    float xOf (float hz) const { return CabResponse::unitOf (hz) * (float) getWidth(); }
    float yOf (float db) const { return (float) getHeight() * 0.5f * (1.0f - db / topDb); }

    int nearest (juce::Point<float> p) const
    {
        for (int i = 0; i < 3; ++i)
            if (handleCentre (i).getDistanceFrom (p) < 22.0f)
                return i;
        return -1;
    }

    void setHot (int handle)
    {
        if (hot == handle)
            return;
        hot = handle;
        setMouseCursor (hot >= 0 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }

    void update()
    {
        // the filters of the processor, drawn for a 48 kHz session
        bands = TiniAudioProcessor::makeToneFilters (48000.0, values);
        repaint();
    }

    juce::Colour tint;
    TiniAudioProcessor& processor;
    std::array<juce::RangedAudioParameter*, 3> params;
    std::array<float, 3> values { 5.0f, 5.0f, 5.0f };
    TiniAudioProcessor::ToneFilters bands = TiniAudioProcessor::makeToneFilters (48000.0, values);
    SpectrumLine spectrum;
    int frames = 0, hot = -1, dragged = -1;
    float grabOffset = 0.0f;
    std::array<std::unique_ptr<juce::ParameterAttachment>, 3> attachments;
};
