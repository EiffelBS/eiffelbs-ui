// PencilButton.h
// eiffelbs-ui - shared filled-pencil edit button (EiffelBS design system).
//
// Copyright (C) 2026 EiffelBS. Licensed under AGPLv3.
//
// IconButton::Shape::edit draws the feather-icons pencil OUTLINE. Hosts that
// mean "edit this text field / rename in place" at small sizes do better
// with the conventional FILLED diagonal pencil, which stays legible at
// 16 px where the outline thins out (OpenTimbre's karaoke preparation
// reference-lyrics edit and Music presets rename both reached for it).
// This button draws that filled pencil, accent-coloured, with an optional
// label to its right; with an empty label it is an icon-only 26 px button.
// Disabled, the pencil dims to textDim like every other glyph.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>

#include "eiffelbs/Theme.h"
#include "eiffelbs/Fonts.h"

namespace ebs
{

    class PencilButton : public juce::Button
    {
    public:
        PencilButton() : juce::Button ("Edit reference lyrics")
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }
        void setLabelText (const juce::String& label)
        {
            setButtonText (label);
            repaint();
        }
        /** Width the button asks for: the 26 px icon box alone with no
            label, otherwise the pencil, its gap and the measured label. */
        int preferredWidth() const
        {
            if (getButtonText().isEmpty())
                return 26;
            return juce::jmax (72, (int) std::ceil (
                juce::GlyphArrangement::getStringWidth (ebs::fontHint(), getButtonText())) + 32);
        }
        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            auto b = getLocalBounds().toFloat();
            if (over || down)
            {
                g.setColour (ebs::accent().withAlpha (down ? 0.20f : 0.12f));
                g.fillRoundedRectangle (b, 6.0f);
            }
            auto content = b.reduced (4.0f, 0.0f);
            auto iconBox = content.removeFromLeft (18.0f)
                               .withSizeKeepingCentre (16.0f, 16.0f);

            juce::Path pencil;
            pencil.addRoundedRectangle (9.0f, 3.5f, 6.0f, 13.5f, 1.0f);
            pencil.addTriangle (9.0f, 17.0f, 12.0f, 21.5f, 15.0f, 17.0f);
            const auto transform = juce::AffineTransform::rotation (
                juce::MathConstants<float>::pi * 0.25f, 12.0f, 12.0f)
                .scaled (iconBox.getWidth() / 24.0f)
                .translated (iconBox.getX(), iconBox.getY());
            pencil.applyTransform (transform);
            g.setColour (isEnabled() ? ebs::accent() : ebs::textDim().withAlpha (0.6f));
            g.fillPath (pencil);

            juce::Path eraser;
            eraser.addLineSegment (juce::Line<float> (9.0f, 6.5f, 15.0f, 6.5f), 1.4f);
            eraser.applyTransform (transform);
            g.setColour (ebs::bgDark());
            g.strokePath (eraser, juce::PathStrokeType (1.0f));

            content.removeFromLeft (4.0f);
            g.setFont (ebs::fontHint());
            g.setColour (over ? ebs::text() : ebs::accent());
            g.drawText (getButtonText(), content, juce::Justification::centredLeft, true);
        }

    private:
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PencilButton)
    };

} // namespace ebs
