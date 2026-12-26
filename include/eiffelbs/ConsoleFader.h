// ConsoleFader.h
// eiffelbs-ui - vertical fader for a mixing-console channel strip.
//
// Copyright (C) 2026 EiffelBS. Licensed under AGPLv3.
//
// A pro-console fader: a recessed groove and a wide cap with a centre line and
// grip ridges, moved by dragging the cap's height. Unlike juce::Slider there
// is no track fill and no text box - the host draws its own dB scale beside it
// (positionForValue() gives the cap's centre for exactly that).
//
// Double-click resets to the declared default. Mouse wheel nudges by the
// interval. The host supplies range, value and colours.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>

#include "Theme.h"

namespace ebs
{
class ConsoleFader : public juce::Component,
                     public juce::SettableTooltipClient
{
public:
    ConsoleFader()
    {
        setWantsKeyboardFocus (false);
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    }

    void setRange (double minimum, double maximum, double intervalToUse = 0.0)
    {
        if (maximum <= minimum)
            maximum = minimum + 1.0;
        minValue = minimum;
        maxValue = maximum;
        interval = juce::jmax (0.0, intervalToUse);
        value = juce::jlimit (minValue, maxValue, value);
        repaint();
    }

    double getValue() const noexcept { return value; }

    /** notify=false is the host refresh path; drags fire onValueChange. */
    void setValue (double newValue, bool notify = false)
    {
        const auto clamped = juce::jlimit (minValue, maxValue, newValue);
        if (std::abs (clamped - value) < 1.0e-9)
            return;
        value = clamped;
        repaint();
        if (notify && onValueChange != nullptr)
            onValueChange (value);
    }

    void setDefaultValue (double defaultValueIn)
    {
        defaultValue = defaultValueIn;
        hasDefault = true;
    }

    void setCapColour (juce::Colour colour)
    {
        capColour = colour;
        repaint();
    }

    /** Centre y of the cap for a value, in this component's coordinates. */
    float positionForValue (double v) const noexcept
    {
        const auto travel = travelBottom() - travelTop();
        const auto span = maxValue - minValue;
        const auto fraction = span > 0.0
            ? juce::jlimit (0.0, 1.0, (v - minValue) / span) : 0.0;
        // travelTop/travelBottom are cap-CENTRE positions already.
        return travelBottom() - (float) fraction * travel;
    }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat();
        if (b.getWidth() <= 0.0f || b.getHeight() <= 0.0f)
            return;
        const float centreX = b.getCentreX();
        const float grooveWidth = 12.0f;
        const float top = 8.0f;
        const float bottom = b.getBottom() - 8.0f;
        auto groove = juce::Rectangle<float> (centreX - grooveWidth * 0.5f, top,
                                              grooveWidth, bottom - top);
        g.setColour (bgDark().darker (0.45f));
        g.fillRoundedRectangle (groove, grooveWidth * 0.5f);
        g.setColour (textDim().withAlpha (0.35f));
        g.drawRoundedRectangle (groove.reduced (0.5f), grooveWidth * 0.5f, 1.0f);
        g.setColour (bgDark().brighter (0.14f));
        g.fillRect (centreX - 1.0f, top + 3.0f, 2.0f,
                    juce::jmax (0.0f, groove.getHeight() - 6.0f));

        const float centreY = positionForValue (value);
        auto cap = juce::Rectangle<float> (centreX - capWidth * 0.5f,
                                           centreY - capHeight * 0.5f,
                                           capWidth, capHeight);
        // Shadow, then the metal cap with a light-to-dark vertical gradient.
        g.setColour (juce::Colours::black.withAlpha (0.40f));
        g.fillRoundedRectangle (cap.translated (0.0f, 2.0f), 3.0f);
        const auto shown = isMouseOverOrDragging()
            ? capColour.brighter (0.16f) : capColour;
        g.setGradientFill (juce::ColourGradient (
            shown.brighter (0.30f), cap.getX(), cap.getY(),
            shown.darker (0.38f), cap.getX(), cap.getBottom(), false));
        g.fillRoundedRectangle (cap, 3.0f);
        g.setColour (shown.contrasting (0.7f).withAlpha (0.55f));
        g.drawRoundedRectangle (cap.reduced (0.5f), 3.0f, 1.0f);

        // The centre line of the cap is the read line (white, console style).
        g.setColour (juce::Colours::white.withAlpha (0.92f));
        g.fillRect (cap.getX() + 2.0f, centreY - 1.0f, cap.getWidth() - 4.0f, 2.0f);
        // Grip ridges above and below the read line.
        g.setColour (juce::Colours::black.withAlpha (0.24f));
        for (const float offset : { -8.0f, -5.0f, 5.0f, 8.0f })
            g.fillRect (cap.getX() + 5.0f, centreY + offset - 0.5f,
                        cap.getWidth() - 10.0f, 1.0f);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragStartY = e.position.y;
        dragStartValue = value;
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! e.mouseWasDraggedSinceMouseDown()
            && std::abs (e.position.y - dragStartY) < 2)
            return;
        const float travel = juce::jmax (1.0f, travelBottom() - travelTop());
        const double span = maxValue - minValue;
        double next = dragStartValue
            + (double) (dragStartY - e.position.y) * span / travel;
        if (e.mods.isShiftDown())
            next = dragStartValue
                + (double) (dragStartY - e.position.y) * span / travel * 0.25;
        if (interval > 0.0)
            next = minValue + std::round ((next - minValue) / interval) * interval;
        setValue (next, true);
    }

    void mouseUp (const juce::MouseEvent&) override { repaint(); }
    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        if (hasDefault)
            setValue (defaultValue, true);
    }

    void mouseWheelMove (const juce::MouseEvent&,
                         const juce::MouseWheelDetails& wheel) override
    {
        const auto step = interval > 0.0 ? interval : (maxValue - minValue) * 0.01;
        setValue (value + (wheel.deltaY > 0.0f ? 1.0 : -1.0) * step * 4.0, true);
    }

    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }

    std::function<void (double)> onValueChange;

private:
    float travelTop() const noexcept { return 8.0f + capHeight * 0.5f; }
    float travelBottom() const noexcept
    {
        return juce::jmax (travelTop(),
                           (float) getHeight() - 8.0f - capHeight * 0.5f);
    }

    double minValue = 0.0, maxValue = 1.0, value = 0.0;
    double interval = 0.0;
    double defaultValue = 0.0;
    bool hasDefault = false;
    double dragStartValue = 0.0;
    int dragStartY = 0;
    juce::Colour capColour { 0xffb9c2cb };

    static constexpr float capWidth = 30.0f;
    static constexpr float capHeight = 26.0f;
};

} // namespace ebs
