#pragma once

#include "../PluginProcessor.h"
#include "../DSP/CabResponse.h"
#include "Theme.h"

//==============================================================================
/** The dark field the graphs are drawn on. */
inline void drawGraphField (juce::Graphics& g, juce::Rectangle<float> r)
{
    g.setColour (juce::Colours::black.withAlpha (0.32f));
    g.fillRoundedRectangle (r, 12.0f);
}

/** Lines at 100 Hz, 1 kHz and 10 kHz for a graph over 20 Hz to 20 kHz. */
inline void drawFrequencyGrid (juce::Graphics& g, juce::Rectangle<float> r)
{
    g.setFont (Theme::ui (12.0f));
    for (const auto& [hz, text] : { std::pair { 100.0f, "100 Hz" }, std::pair { 1000.0f, "1 kHz" }, std::pair { 10000.0f, "10 kHz" } })
    {
        const float x = r.getX() + CabResponse::unitOf (hz) * r.getWidth();
        g.setColour (juce::Colours::white.withAlpha (0.10f));
        g.fillRect (x, r.getY(), 1.0f, r.getHeight());
        g.setColour (Theme::textLo);
        g.drawText (text, juce::Rectangle<float> (x + 6.0f, r.getBottom() - 20.0f, 60.0f, 14.0f), juce::Justification::centredLeft, false);
    }
}

/** The white point of a graph that can be dragged. */
inline void drawGraphHandle (juce::Graphics& g, juce::Point<float> centre, bool hot)
{
    const float d = hot ? 18.0f : 16.0f;
    juce::Path dot;
    dot.addEllipse (juce::Rectangle<float> (d, d).withCentre (centre));
    juce::DropShadow (juce::Colours::black.withAlpha (0.5f), 5, { 0, 1 }).drawForPath (g, dot);
    g.setColour (juce::Colours::white);
    g.fillPath (dot);
}

//==============================================================================
/** The level at a noise gate as it scrolls by, with the threshold as a line to drag. Each column is the level
    that reaches the gate; the part the gate lets through is in the pedal's colour, the rest is grey. */
class GateView : public juce::Component, public juce::SettableTooltipClient
{
public:
    GateView (juce::RangedAudioParameter& thresholdParam, juce::Colour colour)
        : tint (colour), parameter (thresholdParam),
          attachment (thresholdParam, [this] (float v) { threshold = v; repaint(); })
    {
        attachment.sendInitialUpdate();
        setTooltip ("Drag the line just above the noise, below your notes");
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    }

    /** Once per UI frame: the newest peaks (linear) before and after the gate, negative if no audio came. */
    void push (float in, float out, bool gateIsOn)
    {
        active = gateIsOn;
        pendingIn = juce::jmax (pendingIn, in);
        pendingOut = juce::jmax (pendingOut, out);

        if (++frames < framesPerColumn)
            return;
        frames = 0;

        // with a large buffer a column can pass without a new block: the last level still stands
        silentColumns = pendingIn < 0.0f ? silentColumns + 1 : 0;
        if (pendingIn >= 0.0f || silentColumns > 4)
            latest = { juce::Decibels::gainToDecibels (pendingIn, floorDb), juce::Decibels::gainToDecibels (pendingOut, floorDb) };
        pendingIn = pendingOut = -1.0f;

        columns[(size_t) next] = latest;
        next = (next + 1) % (int) columns.size();
        repaint();
    }

    /** True while the signal comes through (within 6 dB of what goes in). */
    bool isOpen() const { return latest.in > floorDb + 1.0f && latest.out > latest.in - 6.0f; }

    float getThreshold() const { return threshold; }
    float yOf (float db) const { return (float) getHeight() * (1.0f - (db - floorDb) / -floorDb); }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        drawGraphField (g, r);

        {
            juce::Graphics::ScopedSaveState state (g);
            juce::Path clip;
            clip.addRoundedRectangle (r, 12.0f);
            g.reduceClipRegion (clip);

            const int n = juce::jmin ((int) columns.size(), (int) std::ceil (r.getWidth() / columnStep));
            for (int i = 0; i < n; ++i)
            {
                const auto& c = columns[(size_t) ((next - 1 - i + 2 * (int) columns.size()) % (int) columns.size())];
                const float x = r.getRight() - columnStep * (float) (i + 1);
                const float inY = yOf (c.in), outY = yOf (juce::jmin (c.in, c.out));
                g.setColour (Theme::disabled.withAlpha (0.75f));
                g.fillRect (x, inY, columnStep - 1.5f, r.getBottom() - inY);
                g.setColour (active ? tint : tint.withMultipliedSaturation (0.3f).withMultipliedBrightness (0.6f));
                g.fillRect (x, outY, columnStep - 1.5f, r.getBottom() - outY);
            }
        }

        const float y = yOf (threshold);
        g.setColour (juce::Colours::white);
        g.fillRect (r.getX(), y - 1.0f, r.getWidth(), 2.0f);
        drawGraphHandle (g, { r.getRight() - 22.0f, y }, isMouseOverOrDragging());

        const auto text = "Threshold " + juce::String (juce::roundToInt (threshold)) + " dB";
        const auto font = Theme::ui (12.0f, true);
        auto label = juce::Rectangle<float> (font.getStringWidthFloat (text) + 18.0f, 22.0f).withX (r.getX() + 12.0f);
        label.setY (y < 34.0f ? y + 7.0f : y - 29.0f);
        g.setColour (juce::Colours::black.withAlpha (0.8f));
        g.fillRoundedRectangle (label, 11.0f);
        g.setColour (Theme::textHi);
        g.setFont (font);
        g.drawText (text, label, juce::Justification::centred, false);
    }

    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { repaint(); }
    void mouseDown (const juce::MouseEvent& e) override { attachment.beginGesture(); mouseDrag (e); }
    void mouseUp (const juce::MouseEvent&) override    { attachment.endGesture(); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const float db = floorDb * ((float) e.y / (float) juce::jmax (1, getHeight()));
        const auto range = parameter.getNormalisableRange().getRange();
        attachment.setValueAsPartOfGesture (range.clipValue (db));
    }
    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        attachment.setValueAsCompleteGesture (parameter.convertFrom0to1 (parameter.getDefaultValue()));
    }

private:
    static constexpr float floorDb = -80.0f, columnStep = 5.0f;
    static constexpr int framesPerColumn = 3;   // 20 columns a second

    struct Column { float in = floorDb, out = floorDb; };

    juce::Colour tint;
    juce::RangedAudioParameter& parameter;
    float threshold = -55.0f;
    std::array<Column, 240> columns;
    Column latest;
    int next = 0, frames = 0, silentColumns = 0;
    float pendingIn = -1.0f, pendingOut = -1.0f;
    bool active = true;
    juce::ParameterAttachment attachment;
};

//==============================================================================
/** When the repeats of a delay come and how loud they are: the note that was played in white, then the repeats.
    The lines behind are the beats when the delay follows the tempo, half seconds when it does not. */
class EchoView : public juce::Component
{
public:
    explicit EchoView (juce::Colour colour) : tint (colour) { setInterceptsMouseClicks (false, false); }

    struct State
    {
        float timeMs = 380.0f, feedback = 0.35f, mix = 0.3f, beatMs = 0.0f;   // beatMs 0 = not in tempo
        bool active = true;
        bool operator== (const State& o) const
        {
            return timeMs == o.timeMs && feedback == o.feedback && mix == o.mix && beatMs == o.beatMs && active == o.active;
        }
    };

    void setState (const State& s)
    {
        if (! (s == state))
        {
            state = s;
            repaint();
        }
    }

    const State& getState() const { return state; }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        drawGraphField (g, r);

        const float spanMs = juce::jmax (2400.0f, state.timeMs * 3.3f);
        const float left = r.getX() + 24.0f, width = r.getWidth() - 48.0f;
        const float base = r.getBottom() - 28.0f, tall = base - r.getY() - 16.0f;
        auto xOf = [&] (float ms) { return left + width * ms / spanMs; };

        const bool inTempo = state.beatMs > 0.0f;
        const float gridMs = inTempo ? state.beatMs : 500.0f;
        g.setFont (Theme::ui (12.0f));
        for (int i = 0; (float) i * gridMs <= spanMs; ++i)
        {
            const float x = xOf ((float) i * gridMs);
            g.setColour (juce::Colours::white.withAlpha (0.12f));
            g.fillRect (x - 0.5f, r.getY() + 12.0f, 1.0f, base - r.getY() - 12.0f);
            if (x + 40.0f < r.getRight())
            {
                g.setColour (Theme::textLo);
                g.drawText (inTempo ? juce::String (i + 1) : juce::String ((float) i * 0.5f, 1) + " s",
                            juce::Rectangle<float> (x - 20.0f, base + 7.0f, 40.0f, 14.0f), juce::Justification::centred, false);
            }
        }

        auto bar = [&] (float ms, float level, juce::Colour c)
        {
            const float h = juce::jmax (8.0f, tall * std::sqrt (level));   // closer to how loud it sounds than the plain level
            g.setColour (c);
            g.fillRoundedRectangle (xOf (ms) - 4.0f, base - h, 8.0f, h, 4.0f);
        };

        bar (0.0f, 1.0f, Theme::textHi);
        float level = state.mix;
        for (int i = 1; (float) i * state.timeMs <= spanMs && level > 0.012f; ++i, level *= state.feedback)
            bar ((float) i * state.timeMs, level, state.active ? tint : Theme::disabled);
    }

private:
    juce::Colour tint;
    State state;
};

//==============================================================================
/** The frequency curve of the cabinet with its two filters. The points at the ends are the low and the high cut and
    can be dragged sideways; the dashed line is the cabinet without the filters. */
class CabCurveView : public juce::Component, public juce::SettableTooltipClient
{
public:
    CabCurveView (juce::RangedAudioParameter& low, juce::RangedAudioParameter& high, juce::Colour colour)
        : tint (colour), params { &low, &high },
          lowAttachment (low, [this] (float v) { cuts[0] = v; update(); }),
          highAttachment (high, [this] (float v) { cuts[1] = v; update(); })
    {
        lowAttachment.sendInitialUpdate();
        highAttachment.sendInitialUpdate();
        setTooltip ("Drag the two points to cut the lows and the highs. Dashed: the cabinet alone");
    }

    void setCab (const CabResponse::Curve& newCurve)
    {
        cab = newCurve;
        update();
    }

    float getCut (int handle) const { return cuts[(size_t) handle]; }

    /** Level at a frequency, filters included (dB). */
    float levelAt (float hz) const
    {
        const float unit = juce::jlimit (0.0f, 1.0f, CabResponse::unitOf (hz)) * (float) (CabResponse::numPoints - 1);
        const int i = juce::jmin ((int) unit, CabResponse::numPoints - 2);
        return juce::jmap (unit - (float) i, curve[(size_t) i], curve[(size_t) i + 1]);
    }

    juce::Point<float> handleCentre (int handle) const
    {
        const float hz = cuts[(size_t) handle];
        return { juce::jlimit (12.0f, (float) getWidth() - 12.0f, xOf (hz)),
                 juce::jlimit (12.0f, (float) getHeight() - 12.0f, yOf (levelAt (hz))) };
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        drawGraphField (g, r);

        juce::Graphics::ScopedSaveState state (g);
        juce::Path clip;
        clip.addRoundedRectangle (r, 12.0f);
        g.reduceClipRegion (clip);

        drawFrequencyGrid (g, r);

        const auto line = pathOf (curve);
        auto area = line;
        area.lineTo (r.getRight(), r.getBottom() + 10.0f);
        area.lineTo (r.getX(), r.getBottom() + 10.0f);
        area.closeSubPath();
        g.setColour (tint.withAlpha (0.18f));
        g.fillPath (area);

        juce::Path dashed;
        const float dashes[] = { 4.0f, 4.0f };
        juce::PathStrokeType (1.2f).createDashedStroke (dashed, pathOf (cab), dashes, 2);
        g.setColour (Theme::textLo);
        g.fillPath (dashed);

        g.setColour (tint);
        g.strokePath (line, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        for (int i = 0; i < 2; ++i)
            drawGraphHandle (g, handleCentre (i), hot == i);
    }

    void mouseMove (const juce::MouseEvent& e) override { setHot (nearest (e.position)); }
    void mouseExit (const juce::MouseEvent&) override   { setHot (-1); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragged = nearest (e.position);
        if (dragged < 0)
            return;
        attachmentOf (dragged).beginGesture();
        grabOffset = e.position.x - handleCentre (dragged).x;
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragged < 0)
            return;
        const float hz = CabResponse::frequencyAt (juce::jlimit (0.0f, 1.0f, (e.position.x - grabOffset) / (float) juce::jmax (1, getWidth())));
        attachmentOf (dragged).setValueAsPartOfGesture (params[(size_t) dragged]->getNormalisableRange().getRange().clipValue (hz));
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragged >= 0)
            attachmentOf (dragged).endGesture();
        dragged = -1;
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (const int i = nearest (e.position); i >= 0)
            attachmentOf (i).setValueAsCompleteGesture (params[(size_t) i]->convertFrom0to1 (params[(size_t) i]->getDefaultValue()));
    }

private:
    static constexpr float topDb = 15.0f, bottomDb = -36.0f;

    float xOf (float hz) const { return CabResponse::unitOf (hz) * (float) getWidth(); }
    float yOf (float db) const { return (float) getHeight() * (topDb - db) / (topDb - bottomDb); }

    juce::ParameterAttachment& attachmentOf (int i) { return i == 0 ? lowAttachment : highAttachment; }

    /** The handle under the pointer: anywhere above or below it counts, they only move sideways. */
    int nearest (juce::Point<float> p) const
    {
        for (int i = 0; i < 2; ++i)
            if (std::abs (handleCentre (i).x - p.x) < 22.0f)
                return i;
        return -1;
    }

    void setHot (int handle)
    {
        if (hot == handle)
            return;
        hot = handle;
        setMouseCursor (hot >= 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }

    void update()
    {
        // drawn with the filters of a 48 kHz session; at other rates only the last octave differs a little
        const auto low = juce::dsp::IIR::Coefficients<float>::makeHighPass (48000.0, cuts[0]);
        const auto high = juce::dsp::IIR::Coefficients<float>::makeLowPass (48000.0, cuts[1]);
        for (int i = 0; i < CabResponse::numPoints; ++i)
        {
            const double hz = CabResponse::pointHz (i);
            const double gain = low->getMagnitudeForFrequency (hz, 48000.0) * high->getMagnitudeForFrequency (hz, 48000.0);
            curve[(size_t) i] = cab[(size_t) i] + (float) juce::Decibels::gainToDecibels (gain, -120.0);
        }
        repaint();
    }

    juce::Path pathOf (const CabResponse::Curve& values) const
    {
        juce::Path p;
        for (int i = 0; i < CabResponse::numPoints; ++i)
        {
            const float x = (float) getWidth() * (float) i / (float) (CabResponse::numPoints - 1);
            const float y = juce::jlimit (-10.0f, (float) getHeight() + 10.0f, yOf (values[(size_t) i]));
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        return p;
    }

    juce::Colour tint;
    std::array<juce::RangedAudioParameter*, 2> params;
    std::array<float, 2> cuts { 20.0f, 20000.0f };
    CabResponse::Curve cab {}, curve {};
    int hot = -1, dragged = -1;
    float grabOffset = 0.0f;
    juce::ParameterAttachment lowAttachment, highAttachment;
};
