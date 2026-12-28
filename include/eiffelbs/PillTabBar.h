// PillTabBar.h
// eiffelbs-ui - the callback-driven pill tab strip (icon + label per tab).
//
// WHY: ebs::PillTabSwitch paints the SAME pills but is bound to a
// juce::TabbedComponent, and a panel that owns its own page switching (the
// Assistant editor: three files, one sticky Save bar) cannot host a
// TabbedComponent without restructuring. This bar is the same look with no
// host component: the caller owns the active index and the pages, the bar only
// paints, measures and reports taps (author request 2026-10-26).
//
// The geometry is the one the switch already established: a rounded bgPanel
// track with the active slot as an accent-tinted pill. Each pill is sized to
// its OWN content (icon + label + padding): a short label no longer reserves
// the empty width of the longest tab in the strip.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <functional>
#include <optional>
#include <vector>

#include "eiffelbs/Theme.h"
#include "eiffelbs/Fonts.h"
#include "eiffelbs/IconButton.h"

namespace ebs
{

class PillTabBar : public juce::Component,
                   public juce::SettableTooltipClient,
                   private juce::Timer
{
public:
    PillTabBar()
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setWantsKeyboardFocus (false);
    }

    ~PillTabBar() override { stopTimer(); }

    /** Display labels, in tab order. */
    void setTabs (const juce::StringArray& labels)
    {
        tabLabels = labels;
        active = juce::jlimit (0, juce::jmax (0, labels.size() - 1), active);
        repaint();
    }

    /** Optional glyph per tab (nullopt = text only). */
    std::function<std::optional<IconButton::Shape> (int)> onTabIcon;

    /** Fired when the reader taps a DIFFERENT tab. */
    std::function<void (int)> onTabSelected;

    int activeIndex() const noexcept { return active; }
    int tabCount() const noexcept { return tabLabels.size(); }

    /** Bounds of one pill in the bar's own coordinates. Hosts that scroll the
        active pill into view use this now that slots differ in width. */
    juce::Rectangle<int> tabBounds (int index) const
    {
        return tabRect (index).getSmallestIntegerContainer();
    }

    /** Programmatic selection (the host's guard may refuse: it answers by
        calling this with the index it really shows). */
    void setActiveIndex (int index, bool notify = false)
    {
        const int next = juce::jlimit (0, juce::jmax (0, tabCount() - 1), index);
        if (next == active)
            return;
        active = next;
        startSlide();
        repaint();
        if (notify && onTabSelected != nullptr)
            onTabSelected (active);
    }

    /** Width the strip asks for: each pill measured from its own label
        (and its icon, when the glyph provider gives that tab one). */
    int preferredWidth() const
    {
        int total = 2 * kPad;
        for (int i = 0; i < tabCount(); ++i)
            total += juce::roundToInt (tabWidth (i));
        return total;
    }

    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().toFloat().reduced (1.0f);
        const float radius = area.getHeight() * 0.5f;
        g.setColour (bgPanel());
        g.fillRoundedRectangle (area, radius);
        g.setColour (text().withAlpha (0.18f));
        g.drawRoundedRectangle (area, radius, 1.0f);

        // The ACTIVE pill slides between the tabs' real rectangles (eased,
        // travelling and resizing with the two labels): the eye follows ONE
        // object moving, instead of a pill blinking out and another appearing
        // (author request 2026-10-26).
        if (tabCount() > 0)
        {
            const auto pill = pillRectForPosition (pillPos);
            g.setColour (accent().withAlpha (0.18f));
            g.fillRoundedRectangle (pill, radius - 2.0f);
            g.setColour (accent());
            g.drawRoundedRectangle (pill, radius - 2.0f, 1.0f);
        }

        for (int i = 0; i < tabCount(); ++i)
        {
            const auto r = tabRect (i);
            const bool on = i == active;

            auto textArea = r.reduced (8.0f, 0.0f);
            const auto glyph = onTabIcon != nullptr ? onTabIcon (i) : std::nullopt;
            if (glyph.has_value())
            {
                const auto box = textArea.removeFromLeft (16.0f)
                                         .withSizeKeepingCentre (12.0f, 12.0f);
                g.setColour (on ? accent() : textDim());
                g.fillPath (IconButton::glyphPath (*glyph, box, false, false,
                                                   12.0f));
                textArea.removeFromLeft (4.0f);
            }
            g.setColour (on ? text() : textDim());
            g.setFont (fontHint());
            g.drawText (tabLabels[i], textArea.toNearestInt(),
                        glyph.has_value()
                            ? juce::Justification::centredLeft
                            : juce::Justification::centred, true);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const int i = tabAt (e.x);
        if (i >= 0 && i != active)
        {
            active = i;
            startSlide();
            repaint();
            if (onTabSelected != nullptr)
                onTabSelected (active);
        }
    }

    // === TEST SEAMS ========================================================
    int tabAtForTest (int x) const { return tabAt (x); }
    void clickTabForTest (int index)
    {
        if (index >= 0 && index < tabCount() && index != active)
        {
            active = index;
            startSlide();
            repaint();
            if (onTabSelected != nullptr)
                onTabSelected (active);
        }
    }

    /** Advances the slide by `dt` seconds; the timer calls it, the gate drives
        it so a headless test never depends on wall-clock timers. */
    void stepAnimationForTest (double dt) { advanceAnimation (dt); }
    float pillPositionForTest() const { return pillPos; }
    int tabWidthForTest (int index) const
    {
        return index >= 0 && index < tabCount()
            ? juce::roundToInt (tabWidth (index)) : 0;
    }

private:
    static constexpr int kPad = 4;

    void startSlide()
    {
        targetPillPos = (float) juce::jmax (0, active);
        if (std::abs (targetPillPos - pillPos) < 0.01f)
        {
            pillPos = targetPillPos;
            stopTimer();
            return;
        }
        if (! isTimerRunning())
            startTimerHz (60);
    }

    void advanceAnimation (double dtSeconds)
    {
        const float target = targetPillPos;
        const float delta = target - pillPos;
        if (std::abs (delta) < 0.005f)
        {
            pillPos = target;
            stopTimer();
            repaint();
            return;
        }
        // Exponential ease: fast at the start, settles without overshoot.
        const float k = juce::jlimit (0.0f, 1.0f,
                                      (float) (1.0 - std::exp (-dtSeconds * 18.0)));
        pillPos += delta * k;
        repaint();
    }

    void timerCallback() override
    {
        advanceAnimation (1.0 / 60.0);
    }

    /** Content width of one pill: its own label, its own icon slot when the
        provider yields a glyph, plus the painted allowance (16 reduced slot +
        8 of air). A tab without a glyph does not reserve the icon width. */
    float tabWidth (int index) const
    {
        if (index < 0 || index >= tabLabels.size())
            return 0.0f;
        const bool hasGlyph = onTabIcon != nullptr
                           && onTabIcon (index).has_value();
        const int icons = hasGlyph ? 20 : 0;
        return (float) ((int) juce::GlyphArrangement::getStringWidth (
                            fontHint(), tabLabels[index]) + icons + 24);
    }

    float tabLeft (int index) const
    {
        float left = (float) kPad;
        for (int i = 0; i < index && i < tabCount(); ++i)
            left += tabWidth (i);
        return left;
    }

    juce::Rectangle<float> tabRect (int index) const
    {
        return { tabLeft (index), 2.0f, tabWidth (index),
                 (float) getHeight() - 4.0f };
    }

    /** Active-pill rectangle for a (possibly fractional) tab index: the slide
        interpolates both the position and the width between the two tabs'
        own rectangles. */
    juce::Rectangle<float> pillRectForPosition (float position) const
    {
        if (tabCount() <= 0)
            return {};
        const float clamped = juce::jlimit (
            0.0f, (float) (tabCount() - 1), position);
        const int from = (int) std::floor (clamped);
        const int to = juce::jmin (from + 1, tabCount() - 1);
        const float t = clamped - (float) from;
        const auto a = tabRect (from);
        const auto b = tabRect (to);
        return { a.getX() + (b.getX() - a.getX()) * t, a.getY(),
                 a.getWidth() + (b.getWidth() - a.getWidth()) * t,
                 a.getHeight() };
    }

    int tabAt (int x) const
    {
        if (tabCount() <= 0)
            return -1;
        float left = (float) kPad;
        for (int i = 0; i < tabCount(); ++i)
        {
            const float width = tabWidth (i);
            if ((float) x < left + width)
                return i;
            left += width;
        }
        return tabCount() - 1;
    }

    juce::StringArray tabLabels;
    int active = 0;
    float pillPos = 0.0f;
    float targetPillPos = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PillTabBar)
};

} // namespace ebs
