#pragma once
/*
 * WaveformRegionSelector - a FREE range selection laid over the shared
 * ebs::Waveform.
 *
 * Why not reuse the voice-reference overlay: that one is a fixed-duration
 * WINDOW (10-30 s) that re-centres on a click outside it - a voice reference
 * is a window the engine wants, while a sample is an ARBITRARY zone of the
 * render. Here a drag defines both edges freely, a drag inside the band
 * moves it, a drag on an edge resizes that edge, a plain click seeks (the
 * TTS waveform's gesture) and a double click clears.
 *
 * The waveform stays passive (`setInterceptsMouseClicks(false, true)`); this
 * overlay owns the gesture and paints the band, so a host that only wants
 * click-to-seek simply does not attach a selector. The total length comes
 * from the host (`setTotalSeconds`), never from the thumbnail's load state:
 * the gesture must work the frame the render lands, not one block later.
 */
#include <juce_gui_basics/juce_gui_basics.h>
#include <eiffelbs/Waveform.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

namespace ebs
{

class WaveformRegionSelector : public juce::Component,
                               public juce::SettableTooltipClient
{
public:
    WaveformRegionSelector()
    {
        // The GENERIC wording, because what a zone is FOR belongs to the
        // host: it is filed into a library (the output frames), dragged out
        // (the stores) or used to prepare a treatment (the Voice tab). The
        // default says only what the GESTURE does; a host that files the
        // zone into a library says so itself.
        setTooltip ("Drag to select a zone. Drag inside to move it, an edge"
                    " to resize it, click to seek, double-click to clear.");
        setMouseCursor (juce::MouseCursor::CrosshairCursor);
    }

    ~WaveformRegionSelector() override { detach(); }

    /** Become a child of `wave`, covering it. The waveform stops taking the
        mouse: this component owns the gesture. */
    void attach (ebs::Waveform& wave)
    {
        detach();
        waveRef = &wave;
        wave.setInterceptsMouseClicks (false, true);
        wave.addAndMakeVisible (*this);
        setBounds (wave.getLocalBounds());
        toFront (false);
    }

    /** Zoom the attached waveform to a finalised zone, with the same 15%
        padding (clamped 0.05..2 s) the pad inspector uses. Off by default;
        a cleared zone restores the full view. The 15% is kept here in the
        SHARED selector so every host (Take, Samples, Stem, Import) gets the
        same framing without repeating the arithmetic. */
    void setAutoZoomToSelection (bool shouldZoom) noexcept
    {
        autoZoom = shouldZoom;
    }

    bool isAutoZoomToSelection() const noexcept { return autoZoom; }

    void detach()
    {
        if (waveRef != nullptr)
        {
            waveRef->removeChildComponent (this);
            waveRef = nullptr;
        }
    }

    /** The source length the gesture maps against. 0 = no selection
        possible (nothing loaded): every gesture is ignored. */
    /** Hide the selector's OWN label strip (the zone readout above the band).
        An Output frame already writes the zone on its own row, so the strip's
        "Drag to select a zone" hint would sit over the waveform (SFX render
        proof, 2026-10-29). The band and the gestures are untouched. */
    void setLabelStripVisible (bool visible) noexcept
    {
        if (labelStripVisible == visible)
            return;
        labelStripVisible = visible;
        repaint();
    }

    void setTotalSeconds (double seconds) noexcept
    {
        const double next = (std::isfinite (seconds) && seconds > 0.0)
                                ? seconds : 0.0;
        if (juce::exactlyEqual (next, totalSec))
            return;
        totalSec = next;
        if (totalSec <= 0.0)
        {
            hasSel = false;
            startSel = endSel = 0.0;
            snapTimes.clear();
        }
        else
        {
            startSel = juce::jlimit (0.0, totalSec, startSel);
            endSel = juce::jlimit (startSel, totalSec, endSel);
            hasSel = endSel - startSel > minimumSelectionSeconds();
        }
        repaint();
    }

    /** Times (seconds, any order) the zone edges land on when a drag ENDS,
        within `maxDistanceSec`: the host feeds the same attack times it
        draws as markers on the waveform, and every zone gesture snaps
        consistently. A move snaps the start and shifts the end (span
        preserved); resize and create snap each edge independently.
        Cleared automatically when the total length drops to 0 (a new
        file). Empty = no snapping, the default. */
    void setSnapTimes (std::vector<double> times, double maxDistanceSec = 0.25)
    {
        snapTimes.clear();
        snapTimes.reserve (times.size());
        for (const double t : times)
            if (std::isfinite (t) && t >= 0.0)
                snapTimes.push_back (t);
        std::sort (snapTimes.begin(), snapTimes.end());
        snapMaxDistanceSec = juce::jmax (0.0, maxDistanceSec);
    }

    void clearSnapTimes() { snapTimes.clear(); }
    bool hasSnapTimes() const noexcept { return ! snapTimes.empty(); }

    int snapTimeCountForTest() const noexcept { return (int) snapTimes.size(); }
    /** Run the same landing a drag end runs, without a mouse event. */
    void applySelectionSnapForTest (bool preserveSpan)
    {
        applySelectionSnap (preserveSpan);
        repaint();
    }

    double totalSeconds() const noexcept { return totalSec; }
    bool hasSelection() const noexcept { return hasSel; }
    double selectionStartSeconds() const noexcept { return startSel; }
    double selectionEndSeconds() const noexcept { return endSel; }
    double selectionDurationSeconds() const noexcept
    {
        return hasSel ? juce::jmax (0.0, endSel - startSel) : 0.0;
    }

    /** Programmatic selection (an import preview, a fresh render). Never
        notifies: the host already knows what it set. */
    void setSelection (double startSeconds, double endSeconds)
    {
        if (totalSec <= 0.0)
            return;
        const double lo = juce::jlimit (0.0, totalSec, juce::jmin (startSeconds, endSeconds));
        const double hi = juce::jlimit (0.0, totalSec, juce::jmax (startSeconds, endSeconds));
        if (hi - lo <= minimumSelectionSeconds())
        {
            clearSelection (false);
            return;
        }
        startSel = lo;
        endSel = hi;
        hasSel = true;
        repaint();
    }

    void clearSelection (bool notify = true)
    {
        if (! hasSel && startSel == 0.0 && endSel == 0.0)
            return;
        hasSel = false;
        startSel = endSel = 0.0;
        repaint();
        if (notify && onSelectionCleared != nullptr)
            onSelectionCleared();
    }

    /** A drag finalised a range (start/end in seconds). */
    std::function<void (double, double)> onSelectionChanged;
    /** A plain click: seek the transport there (TTS waveform behaviour). */
    std::function<void (double)> onSeek;
    bool labelStripVisible = true;
    std::function<void()> onSelectionCleared;
    /** Optional veto: return false and the gesture is ignored. */
    std::function<bool()> selectionAllowed;

    // === Component =========================================================
    void paint (juce::Graphics& g) override
    {
        if (totalSec <= 0.0)
            return;
        const auto b = getLocalBounds().toFloat();
        // With the selector's OWN strip hidden (every Output frame and the
        // Voice/SFX zones), the band must cover the WHOLE waveform - both
        // stereo channels. Reserving the strip height left it on the bottom
        // channel only (author report 2026-10-29).
        const float top = labelStripVisible
                              ? (float) ebs::Waveform::kLabelStripHeight
                              : 0.0f;
        const float h = b.getHeight() - top;
        if (h <= 0.0f)
            return;

        const float x0 = xFor (startSel);
        const float x1 = xFor (endSel);
        if (hasSel)
        {
            g.setColour (ebs::bgDark().withAlpha (0.55f));
            g.fillRect (0.0f, top, x0, h);
            g.fillRect (x1, top, b.getWidth() - x1, h);
            g.setColour (ebs::accent().withAlpha (0.12f));
            g.fillRect (x0, top, x1 - x0, h);
            g.setColour (ebs::accent());
            g.drawRect (juce::Rectangle<float> (x0, top, x1 - x0, h), 1.5f);
            g.fillRect (juce::Rectangle<float> (x0 - 1.5f, top, 3.0f, h));
            g.fillRect (juce::Rectangle<float> (x1 - 1.5f, top, 3.0f, h));

            if (labelStripVisible)
            {
            auto label = juce::String (startSel, 2) + " - " + juce::String (endSel, 2)
                       + " s  (" + juce::String (endSel - startSel, 2) + " s)";
            const auto font = ebs::fontHint();
            const int tw = (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, label)) + 10;
            int x = (int) x0 + 4;
            if (x + tw > getWidth() - 2)
                x = juce::jmax (2, getWidth() - tw - 2);
            const juce::Rectangle<int> tag (x, (int) top + 2, tw, 14);
            g.setColour (ebs::bgPanel().withAlpha (0.92f));
            g.fillRoundedRectangle (tag.toFloat(), 2.0f);
            g.setColour (ebs::accent());
            g.setFont (font);
            g.drawText (label, tag.reduced (4, 0),
                        juce::Justification::centredLeft, true);
            }
        }
        else
        {
            if (labelStripVisible)
            {
                g.setColour (ebs::accent().withAlpha (0.55f));
                g.setFont (ebs::fontHint());
                g.drawText ("Drag on the waveform to select a zone", 6,
                            (int) top + 2,
                        getWidth() - 12, 14,
                        juce::Justification::centredLeft, true);
            }
        }
    }

    void resized() override
    {
        // The overlay is a child of the waveform: follow it.
        if (waveRef != nullptr)
            setBounds (waveRef->getLocalBounds());
        repaint();
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        drag = Drag::none;
        if (! allowed() || getWidth() <= 0)
            return;
        const double sec = secondsAt (e.position.x);
        downX = e.position.x;
        downSec = sec;
        savedStart = startSel;
        savedEnd = endSel;
        savedHadSelection = hasSel;
        dragDistance = 0.0f;

        const float edge = 6.0f;
        if (hasSel && std::abs (e.position.x - xFor (startSel)) <= edge)
        {
            drag = Drag::resizeStart;
            return;
        }
        if (hasSel && std::abs (e.position.x - xFor (endSel)) <= edge)
        {
            drag = Drag::resizeEnd;
            return;
        }
        if (hasSel && sec > startSel && sec < endSel)
        {
            drag = Drag::move;
            moveStart = startSel;
            moveEnd = endSel;
            return;
        }
        drag = Drag::create;
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (drag == Drag::none || ! allowed())
            return;
        dragDistance = juce::jmax (dragDistance,
                                   (float) e.getDistanceFromDragStart());
        const double sec = secondsAt (e.position.x);
        const double minLen = minimumSelectionSeconds();

        if (drag == Drag::create)
        {
            const double a = juce::jmin (downSec, sec);
            const double b = juce::jmax (downSec, sec);
            setSelection (a, b);
            return;
        }
        if (drag == Drag::resizeStart)
        {
            const double next = juce::jlimit (0.0, endSel - minLen, sec);
            startSel = juce::jmin (next, endSel - minLen);
            hasSel = true;
            repaint();
            return;
        }
        if (drag == Drag::resizeEnd)
        {
            const double next = juce::jlimit (startSel + minLen, totalSec, sec);
            endSel = juce::jmax (next, startSel + minLen);
            hasSel = true;
            repaint();
            return;
        }
        // move
        const double span = moveEnd - moveStart;
        const double delta = sec - downSec;
        double nextStart = juce::jlimit (0.0, juce::jmax (0.0, totalSec - span),
                                         moveStart + delta);
        startSel = nextStart;
        endSel = nextStart + span;
        hasSel = true;
        repaint();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (drag == Drag::none)
            return;
        const auto wasDrag = drag;
        drag = Drag::none;
        if (! allowed())
            return;

        if (wasDrag == Drag::create && dragDistance < 3.0f)
        {
            // A click seeks and leaves the previous zone alone (a selection
            // lost to a playhead move would be a nasty surprise).
            startSel = savedStart;
            endSel = savedEnd;
            hasSel = savedHadSelection;
            repaint();
            if (onSeek != nullptr)
                onSeek (secondsAt (e.position.x));
            return;
        }
        if (! hasSel || endSel - startSel <= minimumSelectionSeconds())
        {
            clearSelection (false);
            if (autoZoom && waveRef != nullptr)
                waveRef->clearViewRange();
            if (onSelectionCleared != nullptr)
                onSelectionCleared();
            return;
        }
        applySelectionSnap (wasDrag == Drag::move);
        repaint();
        applySelectionZoom();
        if (onSelectionChanged != nullptr)
            onSelectionChanged (startSel, endSel);
    }

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        clearSelection (true);
        if (autoZoom && waveRef != nullptr)
            waveRef->clearViewRange();
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        auto cursor = juce::MouseCursor::CrosshairCursor;
        if (hasSel && getWidth() > 0)
        {
            const float edge = 6.0f;
            if (std::abs (e.position.x - xFor (startSel)) <= edge
                || std::abs (e.position.x - xFor (endSel)) <= edge)
                cursor = juce::MouseCursor::LeftRightResizeCursor;
            else if (secondsAt (e.position.x) > startSel
                     && secondsAt (e.position.x) < endSel)
                cursor = juce::MouseCursor::DraggingHandCursor;
        }
        if (getMouseCursor() != cursor)
            setMouseCursor (cursor);
    }

private:
    enum class Drag { none, create, move, resizeStart, resizeEnd };

    bool allowed() const noexcept
    {
        if (totalSec <= 0.0 || (selectionAllowed && ! selectionAllowed()))
            return false;
        return true;
    }

    static constexpr double minimumSelectionSeconds() noexcept { return 0.05; }

    /** Land the zone edges on the nearest snap times (see setSnapTimes). */
    void applySelectionSnap (bool preserveSpan)
    {
        if (! hasSel || snapTimes.empty() || snapMaxDistanceSec <= 0.0
            || totalSec <= 0.0)
            return;
        auto nearestWithin = [&] (double t) -> double
        {
            const auto it = std::lower_bound (snapTimes.begin(), snapTimes.end(), t);
            double best = -1.0;
            double bestDistance = snapMaxDistanceSec;
            if (it != snapTimes.end())
            {
                const double d = std::abs (*it - t);
                if (d <= bestDistance) { bestDistance = d; best = *it; }
            }
            if (it != snapTimes.begin())
            {
                const double candidate = *(it - 1);
                const double d = std::abs (candidate - t);
                if (d <= bestDistance) { bestDistance = d; best = candidate; }
            }
            return best;
        };
        if (preserveSpan)
        {
            const double snapped = nearestWithin (startSel);
            if (snapped < 0.0)
                return;
            const double span = endSel - startSel;
            double start = snapped;
            double end = snapped + span;
            if (start < 0.0) { start = 0.0; end = span; }
            if (end > totalSec) { end = totalSec; start = totalSec - span; }
            startSel = start;
            endSel = end;
            return;
        }
        double first = startSel;
        double second = endSel;
        if (const double snapped = nearestWithin (first); snapped >= 0.0)
            first = snapped;
        if (const double snapped = nearestWithin (second); snapped >= 0.0)
            second = snapped;
        first = juce::jlimit (0.0, totalSec, first);
        second = juce::jlimit (first + minimumSelectionSeconds(), totalSec, second);
        if (second - first > minimumSelectionSeconds())
        {
            startSel = first;
            endSel = second;
        }
    }

    void applySelectionZoom()
    {
        if (! autoZoom || waveRef == nullptr || ! hasSel)
            return;
        const double span = endSel - startSel;
        if (span <= 0.0)
            return;
        const double pad = juce::jlimit (0.05, 2.0, span * 0.15);
        waveRef->setViewRange (juce::jmax (0.0, startSel - pad),
                               juce::jmin (totalSec, endSel + pad));
    }

    double secondsAt (float x) const noexcept
    {
        if (getWidth() <= 0)
            return 0.0;
        const auto range = viewRange();
        return juce::jlimit (range.first, range.second,
                             range.first + (double) x / (double) getWidth()
                                            * (range.second - range.first));
    }

    float xFor (double seconds) const noexcept
    {
        const auto range = viewRange();
        if (range.second <= range.first)
            return 0.0f;
        const double frac = juce::jlimit (0.0, 1.0,
            (seconds - range.first) / (range.second - range.first));
        return (float) ((double) getWidth() * frac);
    }

    /** The seconds the visible waveform spans. With an auto-zoom applied the
        selector must map gestures to the VIEW, not the whole file, or the band
        drifts away from the trace after a zoom. */
    std::pair<double, double> viewRange() const noexcept
    {
        if (waveRef != nullptr && waveRef->hasViewRange())
            return { waveRef->viewStartSeconds(),
                     waveRef->viewEndSeconds() };
        return { 0.0, totalSec };
    }

    ebs::Waveform* waveRef = nullptr;
    bool autoZoom = false;
    double totalSec = 0.0;
    double startSel = 0.0;
    double endSel = 0.0;
    bool hasSel = false;

    Drag drag = Drag::none;
    float downX = 0.0f;
    float dragDistance = 0.0f;
    double downSec = 0.0;
    double savedStart = 0.0;
    double savedEnd = 0.0;
    bool savedHadSelection = false;
    double moveStart = 0.0;
    double moveEnd = 0.0;
    /** Landing times for zone drags, sorted - see setSnapTimes. */
    std::vector<double> snapTimes;
    double snapMaxDistanceSec = 0.25;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WaveformRegionSelector)
};

} // namespace ebs
