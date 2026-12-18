// IconTextButton.h
// eiffelbs-ui - shared icon + text label button (EiffelBS design system).
//
// Copyright (C) 2026 EiffelBS. Licensed under AGPLv3.
//
// An IconButton that also carries a TEXT label. IconButton draws a glyph alone,
// and juce::DrawableButton centres its label and its image on top of each other,
// so neither produces "icon at the left, text glued to its right" without an
// override. That layout is what an action needs: a row of icon-only buttons is
// a guess, and one labelled button among guesses is the one a reader looks for.
//
// The glyph is drawn from the SAME path builder IconButton exposes, so a shape
// looks pixel-identical at the same size whichever of the two buttons renders
// it. Everything else - the colours, the hover, the framed chrome - follows the
// shared colour language: bgDark fill, panelBorder outline, accent on hover,
// one 5 px corner radius.
//
// A candidate for IconButton itself once a second project needs it; kept
// separate so IconButton's own surface (which several panels measure by shape)
// does not move under them.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>

#include "eiffelbs/Theme.h"
#include "eiffelbs/LookAndFeel.h"
#include "eiffelbs/IconButton.h"
#include "eiffelbs/PillPainter.h"

namespace ebs
{

    class IconTextButton : public juce::Button
    {
    public:
        /** `shape` is any IconButton::Shape: the glyph is built by the SAME
         *  path builder, so a shape means exactly what it means there.
         *  `text` is drawn to the RIGHT of the glyph, on one line. */
        /** `text` defaults to empty: a kebab-only mini-options button carries
         *  no label and asking for one in braces would read as a typo. */
        IconTextButton (IconButton::Shape shape,
                        const juce::String& text = juce::String())
            : juce::Button (text), shape (shape)
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        /** Glyph side in pixels (the same 10 px IconButton uses), and the
         *  gap between the glyph and the label. */
        void setIconSide (float px)
        {
            if (juce::exactlyEqual (iconSide, px))
                return;
            iconSide = px;
            repaint();
        }

        /** FRAMED mode: draws a real button chrome around the icon+text - rounded
         *  bgDark fill + panelBorder outline, brighter on hover (accent 40%
         *  outline), darker when down, pointing-hand cursor. For standalone
         *  mini action buttons. */
        void setFramed (bool shouldBeFramed)
        {
            if (framed == shouldBeFramed)
                return;
            framed = shouldBeFramed;
            if (framed)
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
            repaint();
        }

        /** The label's font. Defaults to fontHint(), the size the button was
         *  designed at; a denser host (the Settings window) passes its own.
         *  widthForLabel() measures from the SAME font, so a layout that
         *  sizes the button to its label cannot disagree with the paint. */
        void setFont (const juce::Font& f)
        {
            font = f;
            repaint();
        }

        const juce::Font& getFont() const noexcept { return font; }

        /** Test seam: paint the SAME path with an explicit hover state. */
        void paintForTest (juce::Graphics& g, bool over, bool down)
        {
            paintButton (g, over, down);
        }

        /** Paints the icon+label button. A primary action is requested with
            setComponentID ("primary"), exactly like LookAndFeel's TextButton
            primary: solid accent fill, white label and glyph, brighter on
            hover and darker when pressed. Everything else keeps the neutral
            pill (IconTextButton's historical look). */
        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            if (getComponentID() == "primary")
            {
                paintPrimary (g, over, down);
                return;
            }
            // ONE pill language for the whole app (PillPainter.h): uniform
            // chrome at rest, an unmistakable hover, and a destructive glyph
            // turning red under the pointer. The author asked for every icon
            // button of Settings to read like the Models row pills.
            paintPillButton (g, getLocalBounds(), shape, getButtonText(), font,
                             iconSide, PillTone::neutral, over, down,
                             isEnabled());
        }

        /** The width the button needs for its own label at the current font.
         *  A layout that sizes this button to a guess either cuts the text
         *  mid-word or leaves a dead band the pointer crosses before the click
         *  counts, so the width is measured, never assumed. */
        int widthForLabel() const
        {
            const int labelW = (int) std::ceil (
                juce::GlyphArrangement::getStringWidth (font, getButtonText()));
            const int iconW = (int) std::ceil (iconSide * 1.30f);
            if (getComponentID() == "primary")
            {
                // Primary CTAs keep a real 14 px side inset plus a small
                // advance-rounding guard: a measured label must never have
                // its final glyph shaved by the rounded edge.
                return 14 + iconW + gap_ + labelW + 6 + 14;
            }
            return 7 + (int) (iconSide * 1.30f) + gap_ + labelW + 7;
        }

    private:
        void paintPrimary (juce::Graphics& g, bool over, bool down)
        {
            // Mirrors LookAndFeel::drawButtonBackground / drawButtonText for
            // a TextButton whose ComponentID is "primary": solid accent at
            // rest, brighter on hover, darker when down, 4 px corners, white
            // ink (dimmed while disabled). The glyph leads the label on the
            // same baseline row; the width is always widthForLabel(), so the
            // pair sits with the same 7 px margins as a neutral pill.
            const auto area = getLocalBounds();
            const auto b = area.toFloat().reduced (0.5f);
            const auto fill = down ? accent().darker (0.10f)
                              : over ? accent().brighter (0.08f)
                                     : accent();
            g.setColour (fill);
            g.fillRoundedRectangle (b, 4.0f);

            constexpr int sideInset = 14;
            auto row = area.reduced (sideInset, 0);
            const int iconW = (int) std::ceil (iconSide * 1.30f);
            const int labelW = (int) std::ceil (
                juce::GlyphArrangement::getStringWidth (font, getButtonText())) + 6;
            // Natural width centres the pair (a wider CTA such as a full-row
            // action must not glue its glyph to the far left); widthForLabel
            // asks for exactly this content plus the 14 px side margins.
            if (row.getWidth() > iconW + gap_ + labelW)
                row = row.withSizeKeepingCentre (iconW + gap_ + labelW,
                                                 row.getHeight());
            auto iconBox = row.removeFromLeft (iconW).toFloat();
            const auto ink = isEnabled() ? juce::Colours::white : textDim();
            g.setColour (ink);
            g.fillPath (IconButton::glyphPath (shape,
                                               iconBox.withSizeKeepingCentre (
                                                   iconSide, iconSide),
                                               false, false, iconSide));
            row.removeFromLeft (gap_);
            g.setFont (font);
            g.drawText (getButtonText(), row.removeFromLeft (labelW),
                        juce::Justification::centredLeft, false);
        }

        IconButton::Shape shape;
        float iconSide = 10.0f;
        int   gap_     = 4;
        bool  framed   = false;
        juce::Font font = fontHint();

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (IconTextButton)
    };

} // namespace ebs
