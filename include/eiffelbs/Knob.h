// Knob.h
// eiffelbs-ui - rotary knob component (EiffelBS design system).
//
// Copyright (C) 2026 EiffelBS. Licensed under AGPLv3.
// Adapted from OpenVoxTuner Source/ui/LookAndFeel.{h,cpp}
// (original copyright (C) 2026 EiffelBS).
//
// A light strongly-typed wrapper over juce::Slider. The rendering itself
// lives in the shared LookAndFeel (see ebs::LookAndFeel::drawRotarySlider
// -> ebs::drawKnob routing), so ANY juce::Slider in an app using
// ebs::LookAndFeel picks up the EiffelBS knob painting; this class exists
// so editors can declare intent (`ebs::Knob`) and gain the small helpers
// below while keeping every layout/configuration call unchanged.
//
// Rendering summary (identical pixels to the OpenVoxTuner origin):
//   - dark rounded arc track, accent value arc (pivot-centred optionally),
//   - vertical-gradient knob cap with soft black outline,
//   - thin white pointer line.
//
// Colours resolve through the standard EiffelBS three-level contract on
// the STANDARD juce::Slider rotary ids (rotarySliderFillColourId /
// rotarySliderOutlineColourId):
//   1. per-instance Component::setColour(),
//   2. theme hook ebs::LookAndFeel::widgetThemeColour(),
//   3. built-in palette (accent() / accentSoft()), evaluated live so a
//      Dark/Light switch is picked up on the next repaint without any
//      bookkeeping call.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "eiffelbs/LookAndFeel.h"

namespace ebs
{
    class Knob : public juce::Slider
    {
    public:
        /** Defaults to a rotary drag style with NO text box - REQUIRED so
            painting routes through drawRotarySlider()/ebs::drawKnob across
            the FULL bounds (a default JUCE text box would reserve room
            below and offset/shrink the dial). This system places labels
            BESIDE knobs at editor level; sites wanting an integrated value
            box may still setTextBoxStyle() afterwards. */
        Knob()
        {
            setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        }


        /** Fill-from-centre mode: the value arc grows symmetrically from
            the range midpoint towards the thumb instead of from the range
            start. Intended for centred ranges (formant -5..+5 semitones,
            blend -1..+1, ...). Equivalent to setting the legacy DynamicObject
            property "centred", which remains honoured by the painter. */
        void setCentredFill (bool shouldFillFromCentre)
        {
            getProperties().set ("centred", shouldFillFromCentre);
        }

        bool isCentredFill() const
        {
            const auto& props = getProperties();
            return props.contains ("centred") && (bool) props["centred"];
        }

        /** Only react to the mouse wheel when the pointer is over THIS knob.
            JUCE's Slider accepts a wheel handed to it by an ancestor (a
            scrolling Viewport), so a knob inside a scroll area would steal
            the wheel even when the reader meant to scroll the page. Off by
            default: a plain rotary behaves exactly as before. */
        void setWheelRequiresHover (bool required) noexcept
        {
            wheelRequiresHover = required;
        }

        void mouseWheelMove (const juce::MouseEvent& e,
                             const juce::MouseWheelDetails& wheel) override
        {
            if (wheelRequiresHover && ! isOverDial (e.position))
            {
                // Pass it up so a scrolling Viewport still gets the wheel.
                juce::Component::mouseWheelMove (e, wheel);
                return;
            }
            juce::Slider::mouseWheelMove (e, wheel);
        }

    private:
        /** The visual dial is a circle centred in the bounds (see drawKnob).
            Use the SAME radius so a pointer in the empty corner of a wide
            knob cell does not capture a wheel meant for the sidebar scroll. */
        bool isOverDial (juce::Point<float> position) const noexcept
        {
            const auto b = getLocalBounds().toFloat();
            const float radius = juce::jmax (
                1.0f, juce::jmin (b.getWidth(), b.getHeight()) * 0.5f - 4.0f);
            return position.getDistanceFrom (b.getCentre()) <= radius + 2.0f;
        }

        bool wheelRequiresHover = false;
    };
} // namespace ebs
