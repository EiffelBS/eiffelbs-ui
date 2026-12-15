// MiniSlider.h
// eiffelbs-ui - slim themed horizontal slider (EiffelBS design system).
//
// Copyright (C) 2026 EiffelBS. Licensed under AGPLv3.
//
// The everyday linear slider, themed out of the box: a slim track whose
// UNFILLED remainder stays visible (dim bed) instead of blending into
// the panel background - the defect that made instance-coloured
// juce::Sliders look truncated past the thumb. Fill grows from the
// track start to the thumb, like the stock widget.
//
// Colours resolve through the standard juce::Slider ids (instance
// setColour wins), with themed defaults (dim bed, accent fill/thumb),
// so a bare widget is correct without any setColour call.
//
// No text box by default and no sentinel values: the slider shows a
// plain value at all times. When the consumer declares a known
// default with setDefaultValue(), the thumb parks on it and
// double-clicking returns to it; with no declared default,
// double-click does nothing. The JUCE value popup (hover/drag tip) is
// enabled by default, like the Restore-panel sliders it mirrors.
//
// A consumer-enabled text box keeps working: the painted track area
// shrinks by the box on whichever side the box sits.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "eiffelbs/Theme.h"

namespace ebs
{
    class MiniSlider : public juce::Slider
    {
    public:
        // Brace-init compatibility with plain juce::Slider declarations
        // (`juce::Slider x { LinearHorizontal, NoTextBox }`): style and
        // text-box position are the component's own choices, the
        // arguments are accepted and applied where they differ.
        MiniSlider (juce::Slider::SliderStyle styleToUse,
                    juce::Slider::TextEntryBoxPosition boxPositionToUse)
            : MiniSlider()
        {
            setSliderStyle (styleToUse);
            setTextBoxStyle (boxPositionToUse, false, 0, 0);
        }

        MiniSlider()
        {
            setSliderStyle (juce::Slider::LinearHorizontal);
            setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);

            // Preferred look (author choice, ex-Restore sliders): solid
            // panelBorder bed, accent fill, softer accent thumb.
            setColour (juce::Slider::backgroundColourId, panelBorder());
            setColour (juce::Slider::trackColourId,      accent());
            setColour (juce::Slider::thumbColourId,      accentSoft());

            // JUCE value tip while hovering/dragging (the Restore-panel
            // idiom): a small bubble at the thumb with the live value.
            // A consumer-set parent via setPopupDisplayEnabled wins over
            // this desktop-popup default.
            setPopupDisplayEnabled (true, true, nullptr, 1500);
        }

        /** Declare the known default value: parks the thumb on it and
            enables double-click-to-default. Call after setRange.
            Without a declared default, double-click does nothing. */
        void setDefaultValue (double v)
        {
            defaultValue = v;
            hasDefault = true;
            setDoubleClickReturnValue (true, v);
            setValue (v, juce::dontSendNotification);
        }

        bool hasDefaultValue() const noexcept { return hasDefault; }
        double getDefaultValue() const noexcept { return defaultValue; }

        void paint (juce::Graphics& g) override
        {
            constexpr float trackHeight = 4.0f;
            constexpr float thumbWidth  = 12.0f;

            auto b = getLocalBounds().toFloat();

            // Keep the track clear of a consumer-enabled text box.
            const auto boxPos = getTextBoxPosition();
            if (boxPos != juce::Slider::NoTextBox)
            {
                const float boxW = (float) getTextBoxWidth();
                switch (boxPos)
                {
                    case juce::Slider::TextBoxLeft:   b.removeFromLeft (boxW);  break;
                    case juce::Slider::TextBoxRight:  b.removeFromRight (boxW); break;
                    case juce::Slider::TextBoxAbove:  b.removeFromTop (boxW);    break;
                    case juce::Slider::TextBoxBelow:  b.removeFromBottom (boxW); break;
                    default: break;
                }
            }

            const auto trackTop   = b.getY() + (b.getHeight() - trackHeight) * 0.5f;
            const auto trackLeft  = b.getX() + thumbWidth * 0.5f;
            const auto trackRight = b.getRight() - thumbWidth * 0.5f;
            const auto trackWidth = trackRight - trackLeft;
            if (trackWidth <= 0.0f)
                return;

            // Full track bed - always painted, so the rail stays visible
            // past the thumb (the whole point of this component).
            const juce::Rectangle<float> trackBounds (trackLeft, trackTop,
                                                      trackWidth, trackHeight);
            g.setColour (findColour (juce::Slider::backgroundColourId));
            g.fillRoundedRectangle (trackBounds, trackHeight * 0.5f);

            // Filled part, track start -> thumb (skew-aware position).
            const double norm     = getNormalisableRange().convertTo0to1 (getValue());
            const float sliderPos = trackLeft + trackWidth * (float) norm;
            const float fillW     = sliderPos - trackLeft;
            if (fillW > 0.0f)
            {
                g.setColour (findColour (juce::Slider::trackColourId));
                g.fillRoundedRectangle ({ trackLeft, trackTop, fillW, trackHeight },
                                        trackHeight * 0.5f);
            }

            // Thumb.
            const float thumbCentreY = trackTop + trackHeight * 0.5f;
            g.setColour (findColour (juce::Slider::thumbColourId));
            g.fillEllipse (sliderPos - thumbWidth * 0.5f,
                           thumbCentreY - thumbWidth * 0.5f,
                           thumbWidth, thumbWidth);
        }

    private:
        double defaultValue = 0.0;
        bool hasDefault = false;
    };
} // namespace ebs
