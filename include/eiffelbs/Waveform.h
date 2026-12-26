// Waveform.h
// eiffelbs-ui - shared waveform preview with time labels and a selection
// band (EiffelBS design system).
//
// Copyright (C) 2026 EiffelBS. Licensed under AGPLv3.
//
// A compact audio preview that answers three questions at a glance: how long
// is it, where am I in it, and which part is selected. It replaces an
// an in-house component whose API could not tell "no audio" from
// "still loading" and could not tell "the transport finished" from "it is
// still at zero" - both were one double with a sentinel, and both had to be
// worked around by the hosts. Here they are explicit.
//
// STATES
//   ReadyState::Empty     no source, or the source has no decodable audio
//   ReadyState::Loading   source set, thumbnail still decoding
//   ReadyState::Ready     thumbnail holds the file
//   PlayheadState         Stopped / Playing / Finished
//
// The playhead is a POSITION plus a STATE, not a position that doubles as one:
// a finished preview and one that never started both sit at 0.0, and a host
// that reads the number alone cannot tell them apart.
//
// TIME LABELS
//   current time top-left, total top-right, m:ss (h:mm:ss past an hour). The
//   current-time label is hidden below a width where "0:32 / 3:07" on one
//   small widget is noise: a mini-player shows the total, a wide take shows
//   both. setCurrentTimeVisible (Auto | On | Off) overrides the rule.
//   A mini showing only the total can show the REMAINING instead
//   (setTotalLabelMode): stopped it reads the total, playing it counts
//   down (total - playhead, "-" prefixed, the DAW convention), so one
//   number answers "how much is left".
//
// SELECTION
//   A band [start, end) in seconds, drawn over the waveform. Drag inside it to
//   MOVE it; drag either EDGE (a few px) to RESIZE that side; double-click to
//   clear it; click outside it to seek. The edges are real affordances, not a
//   decoration: the voice-cloning window needs a 30-second window the user can
//   drag around and shorten from either end.
//   onSelectionChanged fires when the drag ENDS, not on every pixel - a host
//   that needs the live value polls selectionStart()/selectionEnd().
//
// MARKERS
//   Optional thin vertical lines at given times, each with a strength in
//   0..1 that drives its opacity. This is the shared overlay layer for
//   points a host computed OFF the widget - attack/transient marks are the
//   first consumer, a beat grid can reuse the same layer with its own
//   colour. Marks are aggregated per pixel column while painting (the
//   strongest mark of a column wins), so a dense file at full view-out
//   paints one line per pixel instead of thousands of overlapping ones.
//   Marks belong to the current source: setSource() clears them, so a host
//   can never show the previous file's attacks on the new file.
//
// SNAP TIMES
//   Optional times the selection edges land on when a drag ENDS (within a
//   configurable distance, default 0.25 s): the host feeds the same attack
//   times it draws as markers and every selection gesture in every host
//   snaps consistently, without each host re-implementing the landing. A
//   MOVE drag snaps the start edge and shifts the end by the same delta
//   (span preserved); resize/create snap each edge independently. Empty
//   means no snapping - the default, so existing hosts are untouched.
//
// The thumbnail cache is OWNED by the component by default. A host showing
// many rows (a take list) may inject one cache with setCache so the rows share
// a bounded slot pool instead of each keeping its own.

// NOT IN THE UMBRELLA eiffelbs.h, ON PURPOSE. This header pulls
// <juce_audio_utils> for juce::AudioThumbnail, so it compiles the whole
// juce_audio_devices module inside every TU that includes the umbrella. In a
// plugin tree whose TUs include <windows.h> without NOMINMAX (the ARA SDK and
// the VST3 plugin-client chain), that drags in JUCE calls to std::min WITHOUT
// parentheses which the Windows min/max macros expand into std::(...) and MSVC
// fails (C2589 + C2059). Include this header directly and link
// juce::juce_audio_utils. See the note at the top of eiffelbs.h.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

#include "eiffelbs/Theme.h"
#include "eiffelbs/Fonts.h"

namespace ebs
{

    class Waveform : public juce::Component,
                     public juce::SettableTooltipClient,
                     private juce::Timer
    {
    public:
        enum class ReadyState { Empty, Loading, Ready };
        enum class PlayheadState { Stopped, Playing, Finished };

        /** What the top-right label shows. Total is the default everywhere;
            Remaining is for the minis that show that number alone: stopped
            it reads the total, otherwise it counts down. */
        enum class TotalLabelMode { Total, Remaining };

        /** Below this width the current-time label is hidden in Auto mode:
         * "0:32" and "3:07" on a 120 px mini-player is noise, the total is the
         * only number that fits and the only one a reader wants there. */
        static constexpr int kAutoCurrentTimeMinWidth = 140;

        /** How close to a selection edge (px) a drag must be to resize it
         * rather than move the band. */
        static constexpr int kEdgeGrabPx = 5;

        /** The top strip the time labels occupy. A host that lays an
         * overlay over this widget - a selection window, a zoom map -
         * reserves this height in its own paint so the numbers stay
         * visible: a parent paints UNDER its children, so the labels
         * cannot be drawn over an overlay the host adds on top. */
        static constexpr int kLabelStripHeight = 16;

        /** `sharedCache` is optional: a host showing many rows passes the one
            cache so the rows share a bounded slot pool. nullptr = this widget
            owns its cache, and the cache's lifetime is then the widget's own
            (which is what makes destruction order safe - a function-local
            static cache dies in whatever order the C++ runtime picks, and
            JUCE's leak detector notices).

            The cache is fixed for the widget's life: AudioThumbnail takes it
            by reference at construction and offers no setter, so a cache that
            could be swapped under a live thumbnail would be a cache whose
            entries outlive the object that owns them. */
        Waveform (juce::AudioThumbnailCache* sharedCache = nullptr)
            : cache (sharedCache != nullptr ? sharedCache : &ownCache),
              thumbnail (kThumbnailSamples, formats(), *cache)
        {
            setOpaque (false);
        }

        ~Waveform() override { stopTimer(); }

        // === Source =========================================================

        /** Whether the widget paints its own background block.

            ON by default: on a page the widget is a distinct panel and the fill
            is what makes it read as one. OFF is for a parent that already owns
            the surface (a card, a well), where a block of `bgPanel` under the
            trace is the page colour in the wrong place. */
        void setBackgroundVisible (bool shouldShow)
        {
            if (backgroundVisible == shouldShow)
                return;
            backgroundVisible = shouldShow;
            repaint();
        }

        bool isBackgroundVisible() const noexcept { return backgroundVisible; }

        /** The audio to show. An empty file, or one with no decodable audio,
            answers ReadyState::Empty - which is NOT Loading: a take with no
            audio will never finish loading, and a component that cannot tell
            the two apart paints a "coming" line forever. */
        void setSource (const juce::File& f)
        {
            file = f;
            playhead = -1.0;
            smoothPlayheadSec = -1.0;
            smoothRate = 0.0;
            state = PlayheadState::Stopped;
            selection = {};
            visibleStartSec = 0.0;
            visibleEndSec = 0.0;
            markers.clear();
            snapTimes.clear();
            envelopeDirty = true;
            ready = file.existsAsFile() ? ReadyState::Loading : ReadyState::Empty;
            if (file.existsAsFile())
            {
                thumbnail.setSource (new juce::FileInputSource (file));
                if (thumbnail.isFullyLoaded())
                    ready = ReadyState::Ready;
                else
                    startTimerHz (kLoadPollHz);
            }
            repaint();
        }

        juce::File sourceFile() const { return file; }

        ReadyState readyState() const noexcept { return ready; }
        double totalSeconds() const noexcept
        {
            return ready == ReadyState::Ready ? thumbnail.getTotalLength() : 0.0;
        }

        // === Look ===========================================================

        /** Colour of the unplayed waveform. */
        void setAccent (juce::Colour c)
        {
            if (accent == c) return;
            accent = c;
            envelopeDirty = true;
            repaint();
        }

        /** Where the PLAYED fill starts (seconds). 0 is the old behaviour;
            a host that starts playback mid-file (a zone, a seek) sets this so
            the green fill begins at the playhead instead of at the beginning
            (author report 2026-10-28). */
        void setFillStart (double seconds) noexcept
        {
            fillStartSec = juce::jmax (0.0, seconds);
            repaint();
        }

        /** Colour of the already-played part and of the playhead line. */
        void setPlayedColour (juce::Colour c)
        {
            if (played == c) return;
            played = c;
            envelopeDirty = true;
            repaint();
        }

        /** The selection band's fill (translucent) and its edge handles. */
        void setSelectionColours (juce::Colour fill, juce::Colour edge)
        {
            selectionFill = fill;
            selectionEdge = edge;
            repaint();
        }

        /** Auto: hide the current-time label when the widget is narrow.
         * On/Off: force it. The total-time label is always shown - it is the
         * one number every size of widget can afford. */
        void setCurrentTimeVisible (bool autoOn) noexcept
        {
            showCurrent = autoOn ? 1 : 0;
        }
        void setCurrentTimeForced (bool on) noexcept
        {
            showCurrent = on ? 2 : -2;
        }

        /** Total (default): the label reads the file length. Remaining:
            stopped it still reads the length, but a live transport counts
            down (length - playhead, "-" prefixed). One call, at most one
            repaint, only when the mode actually changes. */
        void setTotalLabelMode (TotalLabelMode m) noexcept
        {
            if (totalMode == m)
                return;
            totalMode = m;
            repaint();
        }

        // === Playhead =======================================================

        /** Where the transport is, in SECONDS into the file. -1 hides it.
            Finished is a state, not a position: a host that has no transport
            yet can leave the playhead at -1 and the label at 0:00 without
            lying about the take. */
        void setPlayhead (double seconds, PlayheadState s)
        {
            const double clamped = seconds < 0.0 ? 0.0
                                                 : juce::jmin (seconds,
                                                               totalSeconds());
            if (std::fabs (playhead - clamped) > kPlayheadEpsilon
                || state != s)
            {
                // Smoothing samples: a host feeding this at 8-30 Hz (or from
                // a block-stepped transport clock) would otherwise step the
                // green edge by whole host ticks - very visible on short
                // files, where the widget spans few seconds. Measure the
                // rate from successive accepted samples and extrapolate in
                // paint (see displayedPlayhead); seeks and loop backs
                // resync instead of extrapolating stale motion.
                const double nowMs = juce::Time::getMillisecondCounterHiRes();
                if (s != PlayheadState::Playing)
                {
                    smoothRate = 0.0;
                }
                else if (smoothPlayheadSec >= 0.0)
                {
                    const double advance = clamped - smoothPlayheadSec;
                    const double dtSec = (nowMs - smoothStampMs) / 1000.0;
                    if (advance > 0.0 && advance < 0.25
                        && dtSec > 0.001 && dtSec <= 0.25)
                        smoothRate = juce::jlimit (0.0, 4.0, advance / dtSec) * 0.125
                                   + smoothRate * 0.875;
                    else
                        smoothRate = 0.0;
                }
                smoothPlayheadSec = clamped;
                smoothStampMs = nowMs;
                playhead = clamped;
                state = s;
                repaint();
            }
        }

        double playheadSeconds() const noexcept { return playhead; }
        PlayheadState playheadState() const noexcept { return state; }

        // === Display gain envelope ==========================================
        /** Optional per-file-second amplitude multiplier for the TRACE. The
            waveform is rendered column by column, so a fade curve or a gain
            changes the trace's shape instead of covering it. The host calls
            refreshGainEnvelope() after the values it captures have changed. */
        void setGainEnvelope (std::function<float (double)> envelope)
        {
            gainEnvelope = std::move (envelope);
            envelopeDirty = true;
            repaint();
        }

        void clearGainEnvelope()
        {
            if (gainEnvelope == nullptr)
                return;
            gainEnvelope = nullptr;
            envelopeDirty = true;
            repaint();
        }

        void setBaseGain (float gain)
        {
            const auto next = juce::jlimit (0.0f, 2.0f, gain);
            if (std::abs (baseGain - next) < 1.0e-5f)
                return;
            baseGain = next;
            envelopeDirty = true;
            repaint();
        }

        void refreshGainEnvelope()
        {
            envelopeDirty = true;
            repaint();
        }

        // === Direction ======================================================
        /** Show the file right-to-left. File seconds and selections stay in
            FILE order; only the x mapping and the trace are mirrored. */
        void setReversed (bool shouldReverse)
        {
            if (reversed == shouldReverse)
                return;
            reversed = shouldReverse;
            envelopeDirty = true;
            updateSelectionBounds();
            repaint();
        }

        bool isReversed() const noexcept { return reversed; }

        // === Selection zoom ==================================================
        /** Zoom the view to a user selection when the gesture ENDS. Off by
            default: hosts that need the whole file in view keep the current
            behaviour. When on, a cleared selection restores the full view.
            This is the same padding the pad inspector uses: 15% of the span,
            clamped to 0.05..2 s so a tiny zone still has visible context. */
        void setAutoZoomToSelection (bool shouldZoom)
        {
            autoZoomToSelection = shouldZoom;
        }

        bool isAutoZoomToSelection() const noexcept
        {
            return autoZoomToSelection;
        }

        // === View range =====================================================
        /** Show only [start, end] of the file, in seconds. A host that zooms
            to a selected zone uses this; the selection itself is still stored
            in FILE seconds. Invalid/reversed ranges clear the zoom. */
        void setViewRange (double start, double end)
        {
            const double total = totalSeconds();
            if (total <= 0.0 || start < 0.0 || end <= start)
            {
                clearViewRange();
                return;
            }
            visibleStartSec = juce::jlimit (0.0, total, start);
            const double wantedEnd = juce::jmax (end, visibleStartSec + 1.0e-6);
            visibleEndSec = juce::jlimit (visibleStartSec, total, wantedEnd);
            envelopeDirty = true;
            if (visibleEndSec <= visibleStartSec)
                clearViewRange();
            updateSelectionBounds();
            repaint();
        }

        void clearViewRange()
        {
            if (visibleEndSec <= visibleStartSec)
                return;
            visibleStartSec = 0.0;
            visibleEndSec = 0.0;
            envelopeDirty = true;
            updateSelectionBounds();
            repaint();
        }

        bool hasViewRange() const noexcept
        {
            return visibleEndSec > visibleStartSec + 1.0e-9;
        }

        double viewStartSeconds() const noexcept
        {
            const double total = totalSeconds();
            return hasViewRange() ? juce::jlimit (0.0, total, visibleStartSec)
                                  : 0.0;
        }

        double viewEndSeconds() const noexcept
        {
            const double total = totalSeconds();
            return hasViewRange() ? juce::jlimit (0.0, total, visibleEndSec)
                                  : total;
        }

        /** Seconds -> x with the CURRENT zoom, for an overlay that draws on
            top of this widget. */
        int xForSeconds (double seconds) const noexcept
        {
            return secondsToX (seconds);
        }

        /** x -> file seconds with the current zoom. */
        double secondsForX (int x) const noexcept
        {
            return xToSeconds (x);
        }

        // === Selection ======================================================

        /** The band in seconds. Clamped to the file; a reversed or empty range
            clears it. Fires onSelectionChanged when the change comes from the
            user, not from this call - a programmatic set must not look like a
            gesture. */
        void setSelection (double start, double end)
        {
            const double total = totalSeconds();
            if (total <= 0.0 || start < 0.0 || end <= start || end > total)
            {
                if (selection)
                    clearSelection();
                return;
            }
            selection = { start, end };
            updateSelectionBounds();
            repaint();
        }

        /** Allow a press on empty waveform space to START a new selection
            by dragging. Off by default: existing hosts use the press to seek. */
        void setSelectionCreationEnabled (bool on) noexcept
        {
            selectionCreationEnabled = on;
        }

        void clearSelection()
        {
            if (! selection)
                return;
            selection = {};
            if (autoZoomToSelection)
                clearViewRange();
            updateSelectionBounds();
            repaint();
            if (onSelectionChanged != nullptr)
                onSelectionChanged (0.0, 0.0);
        }

        bool hasSelection() const noexcept { return selection.has_value(); }
        double selectionStart() const noexcept
        {
            return selection ? selection->first : 0.0;
        }
        double selectionEnd() const noexcept
        {
            return selection ? selection->second : 0.0;
        }

        // === Markers ======================================================
        /** Replace the overlay marks: (time in seconds, strength 0..1)
            pairs, in any order. Times are FILE seconds, like the
            selection; the current zoom/view range only affects where they
            paint. Strength drives opacity (0.35..1.0) so a strong attack
            reads stronger than a borderline one without a second colour. */
        void setMarkers (std::vector<std::pair<double, float>> marks)
        {
            markers.clear();
            markers.reserve (marks.size());
            for (auto& mark : marks)
            {
                if (! std::isfinite (mark.first) || mark.first < 0.0)
                    continue;
                mark.second = juce::jlimit (0.0f, 1.0f, mark.second);
                markers.push_back (mark);
            }
            std::sort (markers.begin(), markers.end(),
                       [] (const auto& a, const auto& b) { return a.first < b.first; });
            repaint();
        }

        void clearMarkers()
        {
            if (markers.empty())
                return;
            markers.clear();
            repaint();
        }

        bool hasMarkers() const noexcept { return ! markers.empty(); }

        /** Colour of every mark line. Distinct from the playhead green and
            the selection accent on purpose: an attack layer and a beat
            layer must never be confusable at a glance. */
        void setMarkerColour (juce::Colour c)
        {
            if (markerColour == c)
                return;
            markerColour = c;
            repaint();
        }

        void setMarkersVisible (bool shouldShow) noexcept
        {
            if (markersVisible == shouldShow)
                return;
            markersVisible = shouldShow;
            repaint();
        }

        bool areMarkersVisible() const noexcept { return markersVisible; }

        /** First mark strictly after `seconds` (a small dead zone around
            the given time, so sitting ON a mark advances). -1 = none. */
        double nextMarkerTime (double seconds) const noexcept
        {
            for (const auto& mark : markers)
                if (mark.first > seconds + 0.005)
                    return mark.first;
            return -1.0;
        }

        /** Last mark strictly before `seconds`. -1 = none. */
        double previousMarkerTime (double seconds) const noexcept
        {
            double found = -1.0;
            for (const auto& mark : markers)
            {
                if (mark.first >= seconds - 0.005)
                    break;
                found = mark.first;
            }
            return found;
        }

        // === Snap times ===================================================
        /** Times (seconds, any order) the selection edges land on when a
            drag ends, within `maxDistanceSec`. Typically the same attack
            times fed to setMarkers. A move preserves the span; resize and
            create snap each edge on its own. */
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

        // === Cache ==========================================================

        // The cache is a CONSTRUCTOR argument, not a setter: see the ctor.
        // A host that wants to share one pool builds the widgets with the same
        // cache object and owns it for as long as they live.

        // === Callbacks ======================================================

        /** A seek request, in seconds. Fires on click and at the end of a drag
            that started outside the band. */
        std::function<void (double seconds)> onSeek;

        /** The band changed by the user, in seconds. (0,0) = cleared. */
        std::function<void (double start, double end)> onSelectionChanged;

        /** Pointer entered/left the waveform (host overlays use it to show
            their own handles only while hovered). */
        std::function<void (bool)> onHoverChanged;

        // === Test hooks ======================================================

        juce::Rectangle<int> selectionRectForTest() const noexcept
        {
            return selectionBounds;
        }
        double xToSecondsForTest (int x) const noexcept
        {
            return xToSeconds (x);
        }
        /** The drag anchor must survive a sub-pixel pointer position: a previous
            int anchor quietly truncated every drag step and the selection edge
            drifted away from the pointer. */
        void setDragXForTest (float x) noexcept { dragStartX = x; }
        float dragXForTest() const noexcept { return dragStartX; }
        /** Pixel columns the last paint drew marks into (aggregation proof:
            a dense mark list at full view-out must collapse to <= width). */
        int markerColumnsForTest() const noexcept { return lastMarkerColumns; }
        int snapTimeCountForTest() const noexcept { return (int) snapTimes.size(); }
        /** Run the same landing a drag end runs, without a mouse event. */
        void applySelectionSnapForTest (bool preserveSpan)
        {
            applySelectionSnap (preserveSpan);
            updateSelectionBounds();
            repaint();
        }

    private:
        static constexpr int kThumbnailSamples = 512;
        static constexpr int kLoadPollHz = 8;
        static constexpr double kPlayheadEpsilon = 0.01;

        // A single format registry for every widget, and a default cache the
        // component owns (so destruction order is the component's own, not the
        // C++ runtime's idea of a good time).
        static juce::AudioFormatManager& formats()
        {
            static juce::AudioFormatManager mgr;
            static const bool once = []
                { mgr.registerBasicFormats(); return true; } ();
            juce::ignoreUnused (once);
            return mgr;
        }

        void timerCallback() override
        {
            if (thumbnail.isFullyLoaded())
            {
                stopTimer();
                ready = ReadyState::Ready;
                repaint();
            }
        }

        // === Geometry =======================================================

        juce::Rectangle<int> paintArea() const noexcept
        {
            return getLocalBounds().reduced (1);
        }

        /** x (widget-local) -> seconds into the file. 0 when there is no file. */
        double xToSeconds (int x) const noexcept
        {
            const auto area = paintArea();
            const double first = viewStartSeconds();
            const double last = viewEndSeconds();
            if (last <= first || area.getWidth() <= 0)
                return 0.0;
            const double frac = juce::jlimit (0.0, 1.0,
                (double) (x - area.getX()) / (double) area.getWidth());
            return reversed ? last - frac * (last - first)
                            : first + frac * (last - first);
        }

        /** seconds -> x (widget-local). */
        int secondsToX (double seconds) const noexcept
        {
            const auto area = paintArea();
            const double first = viewStartSeconds();
            const double last = viewEndSeconds();
            if (last <= first)
                return area.getX();
            const double frac = juce::jlimit (
                0.0, 1.0, (seconds - first) / (last - first));
            return area.getX() + (int) std::round (
                area.getWidth() * (reversed ? 1.0 - frac : frac));
        }

        /** seconds -> x, fractional: the playhead edge placement. */
        float secondsToXFloat (double seconds) const noexcept
        {
            const auto area = paintArea();
            const double first = viewStartSeconds();
            const double last = viewEndSeconds();
            if (last <= first)
                return (float) area.getX();
            const double frac = juce::jlimit (0.0, 1.0,
                (seconds - first) / (last - first));
            return (float) area.getX()
                 + (float) area.getWidth()
                     * (float) (reversed ? 1.0 - frac : frac);
        }

    private:
        /** The playhead as painted: extrapolated from the last accepted
            sample at the measured rate, capped at 50 ms of horizon and at
            the file end. Exactly `playhead` unless Playing with samples. */
        double displayedPlayhead() const noexcept
        {
            if (state != PlayheadState::Playing || smoothPlayheadSec < 0.0)
                return playhead;
            const double horizonSec = juce::jmin (0.05,
                (juce::Time::getMillisecondCounterHiRes() - smoothStampMs) / 1000.0);
            return juce::jlimit (0.0, totalSeconds(),
                                  smoothPlayheadSec + smoothRate * horizonSec);
        }

    public:
        // === Paint ==========================================================

        void paint (juce::Graphics& g) override
        {
            // The widget paints its own page-coloured block by default: right on
            // a page, wrong inside a CARD, where a block of the page colour reads
            // as a foreign rectangle under the trace. A parent that owns the
            // surface turns it off and lets its own fill show through (measured
            // on the OpenTimbre Voice tab, 2026-11-02).
            if (backgroundVisible)
                g.fillAll (ebs::bgPanel());
            const auto area = paintArea();
            const double total = totalSeconds();

            if (ready == ReadyState::Ready && total > 0.0)
            {
                // The selection band UNDER the waveform, then the waveform,
                // then the played part: three layers, each clipped to its own
                // geometry, so nothing is ever drawn over a region it does not
                // describe.
                if (selection)
                {
                    const auto band = selectionBounds;
                    g.setColour (selectionFill);
                    g.fillRect (band);
                    g.setColour (selectionEdge);
                    g.fillRect (band.getX(), band.getY(), 2, band.getHeight());
                    g.fillRect (band.getRight() - 2, band.getY(), 2,
                                band.getHeight());
                }

                const double viewFirst = viewStartSeconds();
                const double viewLast = viewEndSeconds();
                if (gainEnvelope != nullptr && envelopeDirty)
                {
                    // The accent render clears envelopeDirty, so both traces
                    // must be dropped here: otherwise the played trace keeps
                    // the previous view/envelope and only partially recolours.
                    envelopeImage = {};
                    envelopePlayedImage = {};
                }
                if (gainEnvelope != nullptr)
                {
                    drawEnvelopeTrace (g, area, accent, false);
                }
                else
                {
                    g.saveState();
                    if (reversed)
                        g.addTransform (juce::AffineTransform::scale (-1.0f, 1.0f)
                            .translated ((float) (area.getX() + area.getRight()),
                                         0.0f));
                    g.setColour (accent);
                    thumbnail.drawChannels (g, area, viewFirst, viewLast,
                                            kThumbnailGain * baseGain);
                    g.restoreState();
                }

                // The marks layer sits over the trace but UNDER the played
                // span and playhead below, so the transport still reads on
                // top of a dense attack field.
                if (markersVisible && ! markers.empty())
                    paintMarkers (g, area, viewFirst, viewLast);

                if (state != PlayheadState::Stopped && playhead >= 0.0)
                {
                    const double t = juce::jlimit (0.0, total, displayedPlayhead());
                    const double from = juce::jlimit (viewFirst, viewLast,
                                                      fillStartSec);
                    const int startX = secondsToX (from);
                    // SUB-PIXEL edge (the LyricRoll lesson): at wide-widget
                    // zooms an integer boundary steps 1 px every few paints,
                    // which reads as crans on the green edge and on the line.
                    // JUCE clips are integer rects, so the fully-covered span
                    // is drawn clipped as before and the ONE partial column
                    // at the playhead edge is drawn again at its true
                    // coverage alpha over the accent trace. The line itself
                    // is a thin fractional rect centred on the edge.
                    const float edgeX = secondsToXFloat (t);
                    const float lo = juce::jmin ((float) startX, edgeX);
                    const float hi = juce::jmax ((float) startX, edgeX);
                    const int fullL = (int) std::ceil (lo);
                    const int fullR = (int) std::floor (hi);
                    auto drawPlayedSpan = [&] (juce::Rectangle<int> clip,
                                               juce::Colour colour)
                    {
                        if (clip.isEmpty())
                            return;
                        g.saveState();
                        g.reduceClipRegion (clip);
                        if (gainEnvelope != nullptr)
                        {
                            drawEnvelopeTrace (g, area, colour, true);
                        }
                        else
                        {
                            if (reversed)
                                g.addTransform (juce::AffineTransform::scale (
                                    -1.0f, 1.0f).translated (
                                        (float) (area.getX() + area.getRight()),
                                        0.0f));
                            g.setColour (colour);
                            thumbnail.drawChannels (g, area, viewFirst,
                                                    viewLast,
                                                    kThumbnailGain * baseGain);
                        }
                        g.restoreState();
                    };
                    if (t > from)
                    {
                        drawPlayedSpan (juce::Rectangle<int> (
                                            fullL, area.getY(),
                                            fullR - fullL, area.getHeight()),
                                        played);
                        // The partial column sits at the playhead edge: the
                        // right side normally, the left when reversed (the
                        // fill start stays integer by construction).
                        if (edgeX > (float) startX)
                        {
                            const int col = (int) std::floor (hi);
                            const float coverage = hi - (float) col;
                            if (coverage > 0.001f)
                                drawPlayedSpan (juce::Rectangle<int> (
                                                    col, area.getY(), 1,
                                                    area.getHeight()),
                                                played.withMultipliedAlpha (coverage));
                        }
                        else if (edgeX < (float) startX)
                        {
                            const int col = (int) std::floor (lo);
                            const float coverage = (float) (col + 1) - lo;
                            if (coverage > 0.001f)
                                drawPlayedSpan (juce::Rectangle<int> (
                                                    col, area.getY(), 1,
                                                    area.getHeight()),
                                                played.withMultipliedAlpha (coverage));
                        }
                    }
                    g.setColour (played);
                    g.fillRect (juce::Rectangle<float> (edgeX - 0.5f,
                                                        (float) area.getY(), 1.4f,
                                                        (float) area.getHeight()));
                }
            }
            else if (ready == ReadyState::Loading)
            {
                // A median line is the honest "something is coming" - the same
                // shape as a flat take, which is what a partially decoded
                // thumbnail looks like before its first block lands.
                g.setColour (accent.withAlpha (0.4f));
                const int y = (int) (area.getY() + area.getHeight() * 0.5);
                g.drawHorizontalLine (y, 2.0f, (float) area.getRight() - 2.0f);
            }
            // Empty: flat background, on purpose. A line here would promise an
            // audio that does not exist.

            paintTimeLabels (g);
        }

        void paintTimeLabels (juce::Graphics& g)
        {
            const auto area = paintArea();
            const double total = totalSeconds();

            // Current time: hidden in Auto when the widget is too narrow for
            // both numbers to mean anything.
            const bool wantCurrent = showCurrent == 2
                || (showCurrent == 1 && getWidth() >= kAutoCurrentTimeMinWidth);
            const double shownPlayhead = displayedPlayhead();
            if (wantCurrent)
            {
                const double shown = state == PlayheadState::Stopped
                                         && playhead < 0.0 ? 0.0 : shownPlayhead;
                paintLabel (g, formatTime (shown), area.getX() + 4, true);
            }
            if (total > 0.0)
            {
                // Remaining mode: a live transport counts down (length -
                // playhead, "-" prefixed so a shrinking number never reads
                // as a shrinking file); stopped it reads the length, which
                // IS the remaining. Total mode always reads the length.
                const bool counting = totalMode == TotalLabelMode::Remaining
                                   && state != PlayheadState::Stopped
                                   && playhead >= 0.0;
                const juce::String text = counting
                    ? juce::String ("-")
                      + formatTime (juce::jmax (0.0, total - shownPlayhead))
                    : formatTime (total);
                paintLabel (g, text, area.getRight() - 4, false);
            }
        }

    public:
        /** m:ss, or h:mm:ss past an hour. Public: a host that shows the same
            number in a label wants the same formatting, not a second copy of
            it. */
        static juce::String formatTime (double seconds)
        {
            const int s = (int) std::floor (juce::jmax (0.0, seconds));
            const int h = s / 3600;
            if (h > 0)
                return juce::String (h) + ":"
                     + juce::String (s / 60 % 60).paddedLeft ('0', 2) + ":"
                     + juce::String (s % 60).paddedLeft ('0', 2);
            return juce::String (s / 60) + ":"
                 + juce::String (s % 60).paddedLeft ('0', 2);
        }

    private:
        void applySelectionZoom()
        {
            if (! autoZoomToSelection || ! selection)
                return;
            const double total = totalSeconds();
            const double span = selection->second - selection->first;
            if (total <= 0.0 || span <= 0.0)
                return;
            const double pad = juce::jlimit (0.05, 2.0, span * 0.15);
            setViewRange (juce::jmax (0.0, selection->first - pad),
                          juce::jmin (total, selection->second + pad));
        }

        /** Draw the marks aggregated per pixel column: at a zoomed-out
            view several marks share a column and only the strongest
            paints, which is exactly the "one tick per pixel" behaviour a
            dense transient field needs. */
        void paintMarkers (juce::Graphics& g, const juce::Rectangle<int>& area,
                           double viewFirst, double viewLast)
        {
            lastMarkerColumns = 0;
            int columnX = 0;
            float columnStrength = 0.0f;
            bool haveColumn = false;
            auto flush = [&]()
            {
                if (! haveColumn)
                    return;
                const float alpha = 0.35f + 0.65f * columnStrength;
                g.setColour (markerColour.withAlpha (alpha));
                g.fillRect (columnX, area.getY(), 1, area.getHeight());
                ++lastMarkerColumns;
                haveColumn = false;
            };
            for (const auto& mark : markers)
            {
                if (mark.first < viewFirst || mark.first > viewLast)
                    continue;
                const int x = secondsToX (mark.first);
                if (haveColumn && x == columnX)
                {
                    columnStrength = juce::jmax (columnStrength, mark.second);
                    continue;
                }
                flush();
                columnX = x;
                columnStrength = mark.second;
                haveColumn = true;
            }
            flush();
        }

        void drawEnvelopeTrace (juce::Graphics& g, juce::Rectangle<int> area,
                                juce::Colour colour, bool played)
        {
            const int width = area.getWidth();
            const int height = area.getHeight();
            if (width <= 0 || height <= 0 || gainEnvelope == nullptr)
                return;
            auto& image = played ? envelopePlayedImage : envelopeImage;
            if (envelopeDirty || image.isNull()
                || envelopeWidth != width || envelopeHeight != height)
            {
                image = juce::Image (juce::Image::ARGB, width, height, true);
                juce::Graphics imageGraphics (image);
                const double first = viewStartSeconds();
                const double last = viewEndSeconds();
                for (int x = 0; x < width; ++x)
                {
                    const int displayX = reversed ? width - 1 - x : x;
                    const double t0 = first + (double) displayX / (double) width
                                             * (last - first);
                    const double t1 = first + (double) (displayX + 1)
                                             / (double) width
                                             * (last - first);
                    const float gain = juce::jlimit (
                        0.0f, 2.5f,
                        gainEnvelope ((t0 + t1) * 0.5) * baseGain);
                    if (gain <= 0.0005f)
                        continue;
                    imageGraphics.setColour (colour);
                    thumbnail.drawChannels (
                        imageGraphics,
                        juce::Rectangle<int> (x, 0, 2, height),
                        t0, t1, kThumbnailGain * gain);
                }
                envelopeWidth = width;
                envelopeHeight = height;
                envelopeDirty = thumbnail.getProportionComplete() < 1.0;
            }
            g.drawImageAt (image, area.getX(), area.getY());
        }

        void paintLabel (juce::Graphics& g, const juce::String& text,
                         int x, bool left) const
        {
            g.setFont (ebs::fontHint());
            const int w = (int) std::ceil (
                juce::GlyphArrangement::getStringWidth (ebs::fontHint(), text)) + 10;
            const int h = 14;
            auto box = juce::Rectangle<int> (x, 2, w, h);
            if (! left)
                box.setX (x - w);
            // A translucent panel, so the number stays legible over a loud
            // waveform without claiming a surface of its own.
            g.setColour (ebs::bgDark().withAlpha (0.72f));
            g.fillRoundedRectangle (box.toFloat(), 4.0f);
            g.setColour (ebs::textDim());
            g.drawText (text, box, juce::Justification::centred, true);
        }

        // === Gestures =======================================================

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (ready != ReadyState::Ready || totalSeconds() <= 0.0)
                return;
            const auto edge = edgeAt (e.position);
            if (edge != 0)
            {
                drag = Drag::resize;
                resizeEdge = edge;
                dragStartX = e.position.x;
            }
            else if (selection && selectionBounds.contains (
                                        (int) e.position.x,
                                        (int) e.position.y))
            {
                drag = Drag::move;
                dragStartX = e.position.x;
            }
            else if (selectionCreationEnabled)
            {
                drag = Drag::create;
                createPrevious = selection;
                createAnchorSec = xToSeconds ((int) e.position.x);
                selection = { createAnchorSec, createAnchorSec };
                updateSelectionBounds();
                repaint();
            }
            else
            {
                drag = Drag::seek;
                if (onSeek != nullptr)
                    onSeek (xToSeconds ((int) e.position.x));
            }
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (drag == Drag::none)
                return;
            if (drag == Drag::seek)
            {
                if (onSeek != nullptr)
                    onSeek (xToSeconds ((int) e.position.x));
                return;
            }
            if (drag == Drag::create)
            {
                const double at = xToSeconds ((int) e.position.x);
                selection = { juce::jmin (createAnchorSec, at),
                              juce::jmax (createAnchorSec, at) };
                updateSelectionBounds();
                repaint();
                return;
            }
            const double total = totalSeconds();
            if (total <= 0.0 || ! selection)
                return;
            const double secPerPx = (viewEndSeconds() - viewStartSeconds())
                                  / (double) juce::jmax (1,
                                                         paintArea().getWidth());
            const double delta = (double) (e.position.x - dragStartX) * secPerPx
                               * (reversed ? -1.0 : 1.0);
            dragStartX = e.position.x;

            if (drag == Drag::move)
            {
                double start = selection->first + delta;
                double end = selection->second + delta;
                const double span = selection->second - selection->first;
                if (start < 0.0) { start = 0.0; end = span; }
                if (end > total) { end = total; start = total - span; }
                selection = { start, end };
            }
            else
            {
                const bool leftEdgeIsFirst = (resizeEdge < 0) != reversed;
                if (leftEdgeIsFirst)
                {
                    double start = juce::jlimit (0.0, selection->second,
                                                 selection->first + delta);
                    selection = { start, selection->second };
                }
                else
                {
                    double end = juce::jlimit (selection->first, total,
                                               selection->second + delta);
                    selection = { selection->first, end };
                }
            }
            updateSelectionBounds();
            repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (drag == Drag::none)
                return;
            const Drag what = drag;
            drag = Drag::none;
            // A selection gesture reports ONCE, at the end: a host rebuilding a
            // take list on every pixel of a drag is a host that drops rows.
            if (what == Drag::create)
            {
                if (selection
                    && selection->second > selection->first + 1.0e-4)
                {
                    applySelectionSnap (false);
                    updateSelectionBounds();
                    repaint();
                    applySelectionZoom();
                    if (onSelectionChanged != nullptr)
                        onSelectionChanged (selection->first,
                                            selection->second);
                }
                else
                {
                    // A plain click is not a selection: restore what the host
                    // showed before it.
                    selection = createPrevious;
                    updateSelectionBounds();
                    repaint();
                }
                createPrevious.reset();
                return;
            }
            if (what == Drag::move || what == Drag::resize)
            {
                applySelectionSnap (what == Drag::move);
                updateSelectionBounds();
                repaint();
                applySelectionZoom();
                if (onSelectionChanged != nullptr)
                    onSelectionChanged (selection->first, selection->second);
            }
        }

        /** Land the selection edges on the nearest snap times (see
            setSnapTimes). No-op without a selection or snap times. */
        void applySelectionSnap (bool preserveSpan)
        {
            if (! selection || snapTimes.empty() || snapMaxDistanceSec <= 0.0)
                return;
            const double total = totalSeconds();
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
                const double snapped = nearestWithin (selection->first);
                if (snapped < 0.0)
                    return;
                const double span = selection->second - selection->first;
                double start = snapped;
                double end = snapped + span;
                if (start < 0.0) { start = 0.0; end = span; }
                if (total > 0.0 && end > total) { end = total; start = total - span; }
                selection = { start, end };
                return;
            }
            double first = selection->first;
            double second = selection->second;
            if (const double snapped = nearestWithin (first); snapped >= 0.0)
                first = snapped;
            if (const double snapped = nearestWithin (second); snapped >= 0.0)
                second = snapped;
            if (second > first)
                selection = { first, second };
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (selection)
                clearSelection();
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            if (! hovered)
            {
                hovered = true;
                if (onHoverChanged != nullptr)
                    onHoverChanged (true);
            }
            const auto edge = edgeAt (e.position);
            if (edge != 0)
                setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            else if (selection && selectionBounds.contains ((int) e.position.x,
                                                            (int) e.position.y))
                setMouseCursor (juce::MouseCursor::DraggingHandCursor);
            else
                setMouseCursor (selectionCreationEnabled
                                    ? juce::MouseCursor::CrosshairCursor
                                    : juce::MouseCursor::PointingHandCursor);
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (! hovered)
                return;
            hovered = false;
            if (onHoverChanged != nullptr)
                onHoverChanged (false);
        }

        /** -1 = left edge, 1 = right edge, 0 = not on an edge. */
        int edgeAt (juce::Point<float> p) const noexcept
        {
            if (! selection)
                return 0;
            const auto b = selectionBounds;
            const int x = (int) p.x, y = (int) p.y;
            if (y < b.getY() || y >= b.getBottom())
                return 0;
            if (std::abs (x - b.getX()) <= kEdgeGrabPx)
                return -1;
            if (std::abs (x - b.getRight()) <= kEdgeGrabPx)
                return 1;
            return 0;
        }

        void resized() override
        {
            updateSelectionBounds();
            SettableTooltipClient::setTooltip (
                onSeek != nullptr
                    ? "Click to seek; drag the selection to move it, drag an "
                      "edge to resize it, double-click to clear it"
                    : juce::String());
        }

        void updateSelectionBounds()
        {
            selectionBounds = {};
            if (! selection)
                return;
            const int x0 = secondsToX (selection->first);
            const int x1 = secondsToX (selection->second);
            const auto area = paintArea();
            selectionBounds = { juce::jmin (x0, x1), area.getY(),
                                juce::jmax (2, std::abs (x1 - x0)),
                                area.getHeight() };
        }

        enum class Drag { none, seek, move, resize, create };

        // ownCache is declared FIRST and cache SECOND: the thumbnail
        // is built from *cache, so both must exist before it, and
        // reverse declaration order then destroys the thumbnail first
        // and the cache last - the one ordering a thumbnail and its
        // cache may have. Declaring the thumbnail first (as a first
        // draft did) built it against an UNCONSTRUCTED cache, and the
        // first setSource() read it: a crash on load. The ordering is
        // the code, not a comment.
        juce::AudioThumbnailCache ownCache { 8 };
        juce::AudioThumbnailCache* cache = &ownCache;
        juce::AudioThumbnail thumbnail;
        juce::File file;
        ReadyState ready = ReadyState::Empty;
        PlayheadState state = PlayheadState::Stopped;
        /** Painted as a background block unless a parent owns the surface. */
        bool backgroundVisible = true;
        double visibleStartSec = 0.0;
        double visibleEndSec = 0.0;
        bool reversed = false;
        bool autoZoomToSelection = false;
        std::function<float (double)> gainEnvelope;
        float baseGain = 1.0f;
        juce::Image envelopeImage;
        juce::Image envelopePlayedImage;
        bool envelopeDirty = true;
        int envelopeWidth = 0;
        int envelopeHeight = 0;
        double playhead = -1.0;
        // Extrapolation state for displayedPlayhead (see setPlayhead).
        double smoothPlayheadSec = -1.0;
        double smoothStampMs = 0.0;
        double smoothRate = 0.0;
        juce::Colour accent { ebs::accent() };
        double fillStartSec = 0.0;   // played fill begins here
        /** The played part. A GREEN, not a brighter accent: the accent is a
            host choice (blue for a current take, grey for an old one) and the
            played part has to read as "played" in both, which a brighter grey
            does not. */
        juce::Colour played { juce::Colour::fromRGB (86, 196, 118) };
        juce::Colour selectionFill { ebs::accent().withAlpha (0.20f) };
        juce::Colour selectionEdge { ebs::accent() };
        int showCurrent = 1;              // 1 = Auto, 2 = forced on, <0 = off
        TotalLabelMode totalMode = TotalLabelMode::Total;
        static constexpr float kThumbnailGain = 0.9f;
        std::optional<std::pair<double, double>> selection;
        juce::Rectangle<int> selectionBounds;
        Drag drag = Drag::none;
        // Sub-pixel, on purpose: mouseDrag integrates (x - dragStartX) between
        // EVENTS, so an int here throws away the fraction on every step. On a
        // slow drag (or a zoomed view, where one pixel is many milliseconds)
        // the selection edge then drifts away from the pointer instead of
        // tracking it. Keep the float so consecutive deltas sum to the exact
        // pointer travel.
        float dragStartX = 0.0f;
        int resizeEdge = 0;
        double createAnchorSec = 0.0;
        std::optional<std::pair<double, double>> createPrevious;
        bool selectionCreationEnabled = false;
        bool hovered = false;
        /** Overlay marks (time, strength), sorted by time - see setMarkers. */
        std::vector<std::pair<double, float>> markers;
        /** Landing times for selection drags, sorted - see setSnapTimes. */
        std::vector<double> snapTimes;
        double snapMaxDistanceSec = 0.25;
        /** Amber by default: neither the accent nor the played green, and
            the colour a beat layer would not choose. */
        juce::Colour markerColour { juce::Colour::fromRGB (255, 176, 66) };
        bool markersVisible = true;
        mutable int lastMarkerColumns = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Waveform)
    };

} // namespace ebs
