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
// Double-click returns the value to the slider MINIMUM by default
// (JUCE's setDoubleClickReturnValue, enabled here): for ranges whose
// minimum is the "Auto / engine default" sentinel that is exactly the
// reset gesture, with no consumer code. Consumers whose default sits
// elsewhere call setDoubleClickReturnValue(true, theirDefault).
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
        MiniSlider()
        {
            setSliderStyle (juce::Slider::LinearHorizontal);
            setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);

            setColour (juce::Slider::backgroundColourId,
                       textDim().withAlpha (0.45f));
            setColour (juce::Slider::trackColourId,  accent());
            setColour (juce::Slider::thumbColourId,  accent());

            // Double-click -> minimum (the Auto sentinel when the range
            // starts at it). Clamped to the minimum by JUCE when a
            // consumer later sets a non-zero range minimum.
            setDoubleClickReturnValue (true, 0.0);
        }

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
    };
} // namespace ebs
