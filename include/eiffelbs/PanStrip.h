// PanStrip.h
// eiffelbs-ui - horizontal balance strip (channel strip / track header style).
//
// Copyright (C) 2026 EiffelBS. Licensed under AGPLv3.
//
// The short rounded balance bar with a centre tick and a moving thumb that
// the Timeline's track header already draws by hand. Extracted so a mixer
// channel can offer exactly the same control. Value range is -1..1 (0 =
// centre). Click anywhere to jump, drag to sweep, double-click recentres,
// mouse wheel nudges.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>

#include "Theme.h"

namespace ebs
{
class PanStrip : public juce::Component,
                 public juce::SettableTooltipClient
{
public:
    PanStrip()
    {
        setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
    }

    void setThumbColour (juce::Colour colour)
    {
        thumbColour = colour;
        repaint();
    }

    double getValue() const noexcept { return value; }

    void setValue (double newValue, bool notify = false)
    {
        const auto clamped = juce::jlimit (-1.0, 1.0, newValue);
        if (std::abs (clamped - value) < 1.0e-9)
            return;
        value = clamped;
        repaint();
        if (notify && onValueChange != nullptr)
            onValueChange (value);
    }

    void setDefaultValue (double defaultValueIn) { defaultValue = defaultValueIn; }

    void paint (juce::Graphics& g) override
    {
        if (getWidth() <= 0 || getHeight() <= 0)
            return;
        auto bed = getLocalBounds().toFloat();
        g.setColour (bgDark().darker (0.35f));
        g.fillRoundedRectangle (bed, 3.0f);
        g.setColour (textDim().withAlpha (0.55f));
        g.drawRoundedRectangle (bed.reduced (0.5f), 3.0f, 1.0f);
        g.setColour (textDim().withAlpha (0.75f));
        g.drawVerticalLine (getWidth() / 2, 2.0f, (float) getHeight() - 2.0f);
        const int x = (int) std::lround (
            (value + 1.0) * 0.5 * (double) juce::jmax (1, getWidth() - 1));
        g.setColour (thumbColour);
        g.fillRoundedRectangle (juce::Rectangle<float> (
            (float) x - 2.5f, 1.0f, 5.0f, (float) getHeight() - 2.0f), 2.5f);
    }

    void mouseDown (const juce::MouseEvent& e) override { applyFromX (e.position.x); }
    void mouseDrag (const juce::MouseEvent& e) override { applyFromX (e.position.x); }
    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        setValue (defaultValue, true);
    }
    void mouseWheelMove (const juce::MouseEvent&,
                         const juce::MouseWheelDetails& wheel) override
    {
        setValue (value + (wheel.deltaY > 0.0f ? 1.0 : -1.0) * 0.05, true);
    }

    std::function<void (double)> onValueChange;

private:
    void applyFromX (int x)
    {
        const auto width = (double) juce::jmax (1, getWidth() - 1);
        setValue (juce::jlimit (0.0, 1.0, (double) x / width) * 2.0 - 1.0, true);
    }

    double value = 0.0;
    double defaultValue = 0.0;
    juce::Colour thumbColour = accent();
};

} // namespace ebs
