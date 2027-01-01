#pragma once

#include "Theme.h"
#include "Icons.h"
#include "../SavedValues.h"

//==============================================================================
/** The line under a knob. Shows the knob's name, and its value while the knob is hovered or
    dragged. A click turns it into a text box so a value can be typed. */
class KnobCaption : public juce::Label
{
public:
    KnobCaption()
    {
        setEditable (true, false, false);
        setJustificationType (juce::Justification::centred);
        setFont (Theme::ui (12.0f));
        setMouseCursor (juce::MouseCursor::IBeamCursor);
    }

    void paint (juce::Graphics& g) override
    {
        if (isBeingEdited())
            return;

        g.setColour (findColour (juce::Label::textColourId));
        g.setFont (getFont());
        g.drawText (getText(), getLocalBounds(), juce::Justification::centred, false);
    }

    /** The typing box: the app's own text box (rounded, inset, accent outline) in the label's font,
        text centred under the knob. Not taken from the label's colours (which dim while idle). */
    juce::TextEditor* createEditorComponent() override
    {
        auto* editor = new juce::TextEditor (getName());
        editor->setOpaque (false);
        editor->setBorder ({});
        editor->setIndents (4, 0);
        editor->setJustification (juce::Justification::centred);
        editor->setFont (getFont());
        editor->applyFontToAllText (getFont());
        return editor;
    }

    void resized() override
    {
        juce::Label::resized();

        // a value is short: a compact box in the middle instead of the whole caption row
        if (auto* editor = getCurrentTextEditor())
            editor->setBounds (getLocalBounds().withSizeKeepingCentre (juce::jmin (getWidth(), 76), getHeight()));
    }
};

//==============================================================================
/** The rotary itself: Shift while dragging turns it ten times finer, the right button opens a menu instead of
    turning it. */
class KnobSlider : public juce::Slider
{
public:
    std::function<void()> onMenu;

    void mouseDown (const juce::MouseEvent& e) override
    {
        menuPress = e.mods.isPopupMenu();
        if (menuPress)
        {
            if (onMenu)
                onMenu();
            return;
        }
        last = virtualPos = e.position;
        juce::Slider::mouseDown (e);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (menuPress)
            return;

        // the slider follows a pointer that moves slower than the real one: Shift can come and go without a jump
        virtualPos += (e.position - last) * (e.mods.isShiftDown() ? 0.1f : 1.0f);
        last = e.position;
        juce::Slider::mouseDrag (e.withNewPosition (virtualPos));
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! menuPress)
            juce::Slider::mouseUp (e);
        menuPress = false;
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            juce::Slider::mouseDoubleClick (e);
    }

private:
    juce::Point<float> last, virtualPos;
    bool menuPress = false;
};

/** What the menu of a knob can do (see LabeledKnob::perform). */
enum class KnobAction { type = 1, resetToDefault, backToSaved, copy, paste };

//==============================================================================
/** Flat rotary knob bound to a parameter. The name and the value are written below it.
    Double-click resets to the default (done by the parameter attachment), a click on the value lets you type
    one, a right click opens a menu with both and with the value of the loaded preset. */
class LabeledKnob : public juce::Component
{
public:
    /** `colour` is the colour of the value arc: the page gives its own (cyan for amp and cab, the
        category colour for a pedal). */
    /** What the name and the value need under the knob. */
    static constexpr int textHeight = 46;

    LabeledKnob (const juce::String& displayName, juce::Colour colour,
                 int decimals = 1, const juce::String& suffix = {})
        : name (displayName), unit (suffix), decimalPlaces (decimals), tint (colour)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.2f,
                                    juce::MathConstants<float>::pi * 2.8f, true);
        slider.setColour (juce::Slider::rotarySliderFillColourId, colour);
        slider.onValueChange = [this]
        {
            updateCaption();
            if (dragging && onEdited)
                onEdited();
        };
        slider.onDragStart = [this] { dragging = true; };   // (the wheel and a double click count as drags too)
        slider.onDragEnd   = [this] { dragging = false; };
        slider.onMenu = [this] { showMenu(); };
        addAndMakeVisible (slider);

        caption.onTextChange = [this]
        {
            const auto text = caption.getText();
            if (text.containsAnyOf ("0123456789"))
            {
                slider.setValue (parse ? parse (text) : text.getDoubleValue(), juce::sendNotificationSync);
                if (onEdited)
                    onEdited();
            }
            updateCaption();
        };
        caption.onEditorHide = [this] { updateCaption(); };
        addAndMakeVisible (caption);

        updateCaption();
    }

    void attach (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramID)
    {
        attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (apvts, paramID, slider);
        parameter = apvts.getParameter (paramID);
        savedValues = dynamic_cast<SavedValues*> (&apvts.processor);

        // a range like -12 to +12 dB has its "nothing" in the middle
        const auto range = slider.getRange();
        if (std::abs (range.getStart() + range.getEnd()) < 1.0e-6)
            setBipolar();
        updateCaption();
        refreshSaved();
    }

    /** The middle of the knob does nothing: the ring fills from there. */
    void setBipolar()
    {
        slider.getProperties().set ("bipolar", true);
        slider.repaint();
    }

    /** Called from the UI timer: the mark of the preset's value follows preset changes. */
    void refreshSaved()
    {
        const auto value = savedValue();
        const juce::var mark = value ? juce::var (slider.valueToProportionOfLength (*value)) : juce::var();
        if (slider.getProperties()["saved"] != mark)
        {
            slider.getProperties().set ("saved", mark);
            slider.repaint();
        }

        // what the mark stands for, while the knob is somewhere else
        slider.setTooltip (canPerform (KnobAction::backToSaved) ? "Preset: " + valueText (*value) : juce::String());
    }

    juce::String valueText (double value) const { return format ? format (value) : Theme::number (value, decimalPlaces) + unit; }

    //==========================================================================
    // The menu of the knob

    bool canPerform (KnobAction action) const
    {
        switch (action)
        {
            case KnobAction::backToSaved: return savedValue().has_value() && std::abs (*savedValue() - slider.getValue()) > 1.0e-4;
            case KnobAction::paste:       return clipboard().has_value();
            default:                      return true;
        }
    }

    void perform (KnobAction action)
    {
        if (! canPerform (action))
            return;

        switch (action)
        {
            case KnobAction::type:           caption.showEditor(); break;
            case KnobAction::resetToDefault: edit (slider.getDoubleClickReturnValue()); break;
            case KnobAction::backToSaved:    edit (*savedValue()); break;
            case KnobAction::copy:           clipboard() = slider.getValue(); break;
            case KnobAction::paste:          edit (*clipboard()); break;
        }
    }

    void showMenu()
    {
        auto text = [this] (double value) { return valueText (value); };

        juce::PopupMenu menu;
        auto add = [&] (KnobAction action, const juce::String& name, const juce::String& value = {})
        {
            juce::PopupMenu::Item item (name);
            item.itemID = (int) action;
            item.isEnabled = canPerform (action);
            item.shortcutKeyDescription = value;
            menu.addItem (item);
        };

        add (KnobAction::type, "Type a value");
        add (KnobAction::resetToDefault, "Reset to default", text (slider.getDoubleClickReturnValue()));
        add (KnobAction::backToSaved, "Back to saved value", savedValue() ? text (*savedValue()) : juce::String());
        menu.addSeparator();
        add (KnobAction::copy, "Copy value");
        add (KnobAction::paste, "Paste value");

        // automation and the like, if the host offers a menu for its parameters
        if (auto* editor = findParentComponentOfClass<juce::AudioProcessorEditor>(); editor != nullptr && parameter != nullptr)
            if (auto* host = editor->getHostContext())
                if (const auto hostMenu = host->getContextMenuForParameter (parameter))
                {
                    menu.addSeparator();
                    menu.addSubMenu ("Host", hostMenu->getEquivalentPopupMenu());
                }

        Theme::styleMenu (menu, *this);
        menu.showMenuAsync (Theme::menuAtMouse (*this), [safe = juce::Component::SafePointer<LabeledKnob> (this)] (int choice)
        {
            if (safe != nullptr && choice > 0 && choice <= (int) KnobAction::paste)
                safe->perform ((KnobAction) choice);
        });
    }

    /** Custom text for the value (e.g. "12.5 kHz") and how typed text is read back. */
    void setValueFormat (std::function<juce::String (double)> formatter, std::function<double (const juce::String&)> parser)
    {
        format = std::move (formatter);
        parse = std::move (parser);
        updateCaption();
    }

    /** Called after the user changed the value (not for automation, presets or undo). */
    std::function<void()> onEdited;

    /** Shows a value that does not come from the parameter (a delay time worked out from the tempo). */
    void showValue (double value)
    {
        if (dragging || caption.isBeingEdited() || slider.getValue() == value)
            return;
        slider.setValue (value, juce::dontSendNotification);
        updateCaption();
    }

    void resized() override
    {
        auto b = getLocalBounds();
        auto text = b.removeFromBottom (textHeight);
        nameArea = text.removeFromTop (18).translated (0, 2);
        caption.setBounds (text.removeFromBottom (26));
        caption.setFont (Theme::mono (maxDiameter > 150 ? 20.0f : 15.0f, true));

        const int d = juce::jmin (b.getWidth(), b.getHeight(), maxDiameter);
        slider.setBounds (b.withSizeKeepingCentre (d, d));
    }

    /** Caps the knob size so the arc has room to breathe inside its cell. */
    void setMaxDiameter (int d) { maxDiameter = d; resized(); }

    void paint (juce::Graphics& g) override
    {
        g.setColour (Theme::textMid);
        g.setFont (Theme::ui (14.0f));
        g.drawText (name, nameArea, juce::Justification::centred, false);
    }

    juce::String getValueText() const
    {
        return format ? format (slider.getValue()) : Theme::number (slider.getValue(), decimalPlaces) + unit;
    }

    KnobSlider slider;

private:
    /** A change made by the user without dragging. */
    void edit (double value)
    {
        slider.setValue (value, juce::sendNotificationSync);
        if (onEdited)
            onEdited();
    }

    std::optional<float> savedValue() const
    {
        return savedValues != nullptr && parameter != nullptr ? savedValues->getSavedValue (parameter->paramID) : std::nullopt;
    }

    /** One clipboard for all knobs; a pasted value is brought into the range of the knob it lands on. */
    static std::optional<double>& clipboard()
    {
        static std::optional<double> value;
        return value;
    }

    void updateCaption()
    {
        if (! caption.isBeingEdited())
            caption.setText (getValueText(), juce::dontSendNotification);
    }

    juce::String name, unit;
    int decimalPlaces;
    int maxDiameter = 96;
    bool dragging = false;
    juce::Colour tint;
    std::function<juce::String (double)> format;
    std::function<double (const juce::String&)> parse;
    KnobCaption caption;
    juce::Rectangle<int> nameArea;
    juce::RangedAudioParameter* parameter = nullptr;
    SavedValues* savedValues = nullptr;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

//==============================================================================
/** Small pill switch, used for the bypass of a pedal. On = the pedal is active. */
class ToggleSwitch : public juce::Button
{
public:
    explicit ToggleSwitch (juce::Colour colour) : juce::Button ("switch"), tint (colour)
    {
        setClickingTogglesState (true);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool) override
    {
        // iOS switch: a capsule filled with the colour when on, a white knob with a soft shadow
        const bool on = getToggleState();
        auto r = getLocalBounds().toFloat().withSizeKeepingCentre (42.0f, 25.0f);

        if (on)
            g.setGradientFill (Theme::fillGradient (highlighted ? tint.brighter (0.1f) : tint, r));
        else
            g.setColour (juce::Colour (0xff39393d).brighter (highlighted ? 0.12f : 0.0f));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);

        const float d = r.getHeight() - 4.0f;
        const float x = on ? r.getRight() - 2.0f - d : r.getX() + 2.0f;
        juce::Path knob;
        knob.addEllipse (x, r.getY() + 2.0f, d, d);
        juce::DropShadow (juce::Colours::black.withAlpha (0.35f), 4, { 0, 2 }).drawForPath (g, knob);
        g.setColour (juce::Colours::white);
        g.fillPath (knob);
    }

private:
    juce::Colour tint;
};

//==============================================================================
/** Previous / next arrow (presets, models, impulse responses). */
class StepButton : public juce::Button
{
public:
    explicit StepButton (bool pointsRight, const juce::String& name = {})
        : juce::Button (name.isNotEmpty() ? name : (pointsRight ? "preset_next" : "preset_prev")), right (pointsRight)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f);

        if (highlighted || down)
        {
            g.setColour (juce::Colours::white.withAlpha (down ? 0.12f : 0.07f));
            g.fillRoundedRectangle (r, 6.0f);
        }

        const auto c = r.getCentre();
        const float dx = right ? 2.5f : -2.5f;
        juce::Path chevron;
        chevron.startNewSubPath (c.x - dx, c.y - 5.0f);
        chevron.lineTo (c.x + dx, c.y);
        chevron.lineTo (c.x - dx, c.y + 5.0f);

        g.setColour (highlighted ? Theme::textHi : Theme::textMid);
        g.strokePath (chevron, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

private:
    bool right;
};

//==============================================================================
/** A flat icon button (search, add, open folder, more, hide the list): the glyph alone, a soft
    background while hovered, the accent colour while its toggle state is on. */
class IconButton : public juce::Button
{
public:
    static constexpr int size = 28;

    IconButton (const juce::String& name, Icons::Glyph icon, const juce::String& tooltip)
        : juce::Button (name), glyph (std::move (icon))
    {
        setTooltip (tooltip);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        auto r = getLocalBounds().toFloat();

        if ((highlighted || down) && isEnabled())
        {
            g.setColour (juce::Colours::white.withAlpha (down ? 0.12f : 0.07f));
            g.fillRoundedRectangle (r, 6.0f);
        }

        const auto colour = ! isEnabled() ? Theme::disabled
                          : getToggleState() ? Theme::accent
                          : highlighted ? Theme::textHi : Theme::textMid;
        Icons::draw (g, glyph, juce::Rectangle<float> (16.0f, 16.0f).withCentre (r.getCentre()), colour, 1.5f);
    }

private:
    Icons::Glyph glyph;
};

//==============================================================================
/** Slim horizontal peak meter with a gain slider: a label on the left; on top a thin gain line with a
    thumb (drag, wheel, double click = 0 dB) and the value on its right; under it the level bar with
    small dB marks. One colour, a peak-hold tick, red only while the level clips.

    The level bar always shows the signal at its own point (after the input gain, after the output
    gain), so it also works as the visualiser for the gain you set. */
class LevelMeter : public juce::Component
{
public:
    explicit LevelMeter (const juce::String& caption) : title (caption) {}

    /** Makes the gain line work: it edits `parameterID` (a dB value) of `apvts`, host-automatable. */
    void attachGain (juce::AudioProcessorValueTreeState& apvts, const juce::String& parameterID)
    {
        gainParam = apvts.getParameter (parameterID);
        gainRange = apvts.getParameterRange (parameterID);
        syncGain();
        repaint();
    }

    /** Current gain in dB (0 when no gain is attached). */
    float getGainDb() const { return gainDb; }

    /** Sets the gain in dB (clamped to the parameter's range) and tells the host. */
    void setGainDb (float db)
    {
        if (gainParam == nullptr)
            return;

        db = gainRange.snapToLegalValue (gainRange.getRange().clipValue (db));
        gainParam->setValueNotifyingHost (gainParam->convertTo0to1 (db));
        syncGain();
        repaint();
    }

    /** Feed the newest block peak (dBFS). Call at the UI refresh rate. */
    void pushLevel (float db)
    {
        db = juce::jmax (db, floorDb);

        shown = db > shown ? db : juce::jmax (db, shown - 0.9f);   // ~54 dB/s fall-off

        if (db >= peak) { peak = db; holdFrames = 45; }
        else if (holdFrames > 0) --holdFrames;
        else peak = juce::jmax (floorDb, peak - 0.6f);

        syncGain();   // follows host automation and presets
        repaint();
    }

    /** Writes "Muted" in place of the gain while the output is off. */
    void setMuted (bool isMuted)
    {
        if (muted != isMuted)
        {
            muted = isMuted;
            repaint();
        }
    }

    /** Middle of the gain line and the level bar together (the dB marks below do not count): what sits
        next to the meter lines up with this. */
    int getLinesCentreY() const
    {
        const auto area = contentArea();
        return juce::roundToInt (area.getY() + (area.getHeight() - marksHeight) * 0.5f);
    }

    /** The held peak (dB). */
    float getPeakDb() const { return peak; }

    /** True while the meter shows a level that is at or very near full scale. */
    bool isClipping() const { return peak > -1.0f; }

    void paint (juce::Graphics& g) override
    {
        const auto area = contentArea();

        g.setColour (Theme::textLo);
        g.setFont (Theme::ui (12.0f));
        g.drawText (title, area.withWidth (labelWidth).withHeight (area.getHeight() - marksHeight),
                    juce::Justification::centredLeft, false);

        const auto bar = barArea();
        g.setColour (Theme::trackBg);
        g.fillRoundedRectangle (bar, barHeight * 0.5f);

        const float w = bar.getWidth() * Theme::dbToUnit (shown, floorDb);
        if (w > 0.5f)
        {
            // green through yellow to orange along the scale (fixed to dB, not to the level), red while clipping
            if (isClipping())
            {
                g.setColour (Theme::danger);
            }
            else
            {
                juce::ColourGradient grad (Theme::green, bar.getX(), 0.0f, Theme::ampColour, bar.getRight(), 0.0f, false);
                grad.addColour (Theme::dbToUnit (-18.0f, floorDb), Theme::green);
                grad.addColour (Theme::dbToUnit (-6.0f, floorDb), Theme::amber);
                g.setGradientFill (grad);
            }
            g.fillRoundedRectangle (bar.withWidth (w), barHeight * 0.5f);
        }

        if (peak > floorDb + 1.0f)
        {
            const float px = bar.getX() + bar.getWidth() * Theme::dbToUnit (peak, floorDb);
            g.setColour (isClipping() ? Theme::danger : Theme::textHi);
            g.fillRect (px - 1.0f, bar.getY() - 2.0f, 2.0f, bar.getHeight() + 4.0f);
        }

        // dB marks under the bar
        g.setFont (Theme::ui (12.0f));
        g.setColour (Theme::textLo);
        for (const int mark : { -48, -24, -12, 0 })
        {
            const float x = bar.getX() + bar.getWidth() * Theme::dbToUnit ((float) mark, floorDb);
            g.drawText (juce::String (mark), juce::Rectangle<float> (x - 14.0f, bar.getBottom() + 4.0f, 28.0f, 12.0f),
                        juce::Justification::centred, false);
        }

        if (gainParam != nullptr)
            paintGain (g);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (gainParam == nullptr || ! gainHitArea().contains (e.position))
            return;

        dragging = true;
        gainParam->beginChangeGesture();
        setGainFromX (e.position.x);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragging)
            setGainFromX (e.position.x);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging)
        {
            dragging = false;
            gainParam->endChangeGesture();
        }
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (gainParam != nullptr && gainHitArea().contains (e.position))
            setGainDb (0.0f);
    }

    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override
    {
        if (gainParam == nullptr || wheel.deltaY == 0.0f)
            return;

        gainParam->beginChangeGesture();
        setGainDb (gainDb + (wheel.deltaY > 0.0f ? 0.5f : -0.5f));
        gainParam->endChangeGesture();
    }

    /** The gain line's bounds (empty without a gain), so tests can drag it. */
    juce::Rectangle<float> getGainLineBounds() const { return gainParam != nullptr ? gainRowArea() : juce::Rectangle<float>(); }

private:
    static constexpr float floorDb = -60.0f;
    static constexpr float labelWidth = 28.0f;
    static constexpr float barHeight = 6.0f;
    static constexpr float rowHeight = 14.0f;       // the gain line row (only when a gain is attached)
    static constexpr float barRowHeight = 12.0f;    // the level bar row
    static constexpr float marksHeight = 16.0f;     // dB marks under the bar
    static constexpr float valueWidth = 62.0f;      // gain text on the right of the gain line

    /** The unit (gain line + bar + marks) is centred as a whole in the component, so the footer can put
        everything else on the same centre line. */
    juce::Rectangle<float> contentArea() const
    {
        const float h = (gainParam != nullptr ? rowHeight : 0.0f) + barRowHeight + marksHeight;
        return getLocalBounds().toFloat().withSizeKeepingCentre ((float) getWidth(), h);
    }

    juce::Rectangle<float> gainRowArea() const
    {
        auto r = contentArea();
        r.removeFromLeft (labelWidth);
        return r.removeFromTop (rowHeight).withTrimmedRight (valueWidth);
    }

    juce::Rectangle<float> barArea() const
    {
        auto r = contentArea();
        r.removeFromLeft (labelWidth);
        if (gainParam != nullptr)
            r.removeFromTop (rowHeight);
        auto row = r.removeFromTop (barRowHeight).withTrimmedRight (valueWidth);
        return row.withSizeKeepingCentre (row.getWidth(), barHeight);
    }

    juce::Rectangle<float> gainHitArea() const { return gainRowArea().expanded (6.0f, 4.0f); }

    float gainToX (float db) const
    {
        const auto row = gainRowArea();
        return row.getX() + row.getWidth() * gainRange.convertTo0to1 (db);
    }

    void setGainFromX (float x)
    {
        const auto row = gainRowArea();
        const float unit = juce::jlimit (0.0f, 1.0f, (x - row.getX()) / row.getWidth());
        setGainDb (gainRange.convertFrom0to1 (unit));
    }

    void syncGain()
    {
        if (gainParam != nullptr)
            gainDb = gainRange.convertFrom0to1 (gainParam->getValue());
    }

    void paintGain (juce::Graphics& g) const
    {
        const auto row = gainRowArea();
        const float y = row.getCentreY();
        const float zeroX = gainToX (0.0f), thumbX = gainToX (gainDb);
        const bool changed = std::abs (gainDb) > 0.05f;

        g.setColour (Theme::trackBg);
        g.fillRoundedRectangle (row.getX(), y - 1.5f, row.getWidth(), 3.0f, 1.5f);

        // the filled part runs from 0 dB to the thumb, so it reads as a boost or a cut
        if (changed)
        {
            g.setColour (Theme::accent.withAlpha (0.55f));
            g.fillRect (juce::jmin (zeroX, thumbX), y - 1.5f, std::abs (thumbX - zeroX), 3.0f);
        }

        g.setColour (Theme::textLo);
        g.fillRect (zeroX - 0.5f, y - 4.5f, 1.0f, 9.0f);   // 0 dB notch

        juce::Path thumb;
        thumb.addEllipse (thumbX - 5.5f, y - 5.5f, 11.0f, 11.0f);
        juce::DropShadow (juce::Colours::black.withAlpha (0.5f), 4, { 0, 1 }).drawForPath (g, thumb);
        g.setColour (juce::Colours::white);
        g.fillPath (thumb);

        g.setColour (changed ? Theme::textHi : Theme::textLo);
        g.setFont (Theme::mono (12.0f));
        const auto text = muted ? juce::String ("Muted") : juce::String (gainDb > 0.05f ? "+" : "") + juce::String (gainDb, 1) + " dB";
        g.drawText (text, juce::Rectangle<float> (row.getRight() + 10.0f, row.getY(), valueWidth - 10.0f, row.getHeight()),
                    juce::Justification::centredLeft, false);
    }

    juce::String title;
    float shown = floorDb, peak = floorDb;
    int holdFrames = 0;

    juce::RangedAudioParameter* gainParam = nullptr;
    juce::NormalisableRange<float> gainRange;
    float gainDb = 0.0f;
    bool dragging = false, muted = false;
};
