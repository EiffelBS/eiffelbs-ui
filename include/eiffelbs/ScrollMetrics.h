// ScrollMetrics.h
// eiffelbs-ui - one replayable measurement harness for scrolling surfaces:
// driver ticks, repaint requests, paints, paint durations and the gaps
// between them, under ONE protocol for every host.
//
// Copyright (C) 2026 EiffelBS. Licensed under AGPLv3.
//
// WHY THIS EXISTS
// ===============
// A scrolling editor that stutters has at least five places where the frame
// can be lost: the driver tick (a juce::Timer is a thread posting a message,
// not a metronome), the repaint request, the coalescing in the OS peer, the
// paint itself, and the presentation (vsync / swapchain). Measuring only one
// of them - historically a paint counter and an average paint time - produced
// confident, contradictory conclusions twice: counters were reset BEFORE
// being read, and an average hid the p95 that actually dropped the frame.
//
// THE PROTOCOL (same on every surface, every platform)
// =====================================================
// 1. The driver calls recordTick() on every timer tick, BEFORE it asks for
//    the repaint, and recordRepaintRequest() when it asks.
// 2. paint() brackets its body with a PaintScope (or recordPaintBegin/End).
// 3. A reader snapshots with takeSnapshot(): it READS FIRST, then resets.
//    Never reset-then-read; that ordering bug is the reason this object
//    exists as one takeSnapshot() call instead of three separate getters.
// 4. Warm-up is excluded by the caller: reset() at the start of the measured
//    window, takeSnapshot() at its end. `measuredSec` is that window.
//
// What the numbers mean, and do not mean:
// - paints/s is the rate paint() RAN, not the rate frames reached the glass.
//   On Windows (JUCE 8), repaint() defers in BOTH rendering engines: the
//   peer only dispatches deferred areas from its VBlank callback, and
//   performAnyPendingRepaintsNow() bypasses that only in the software
//   renderer (it is a no-op under Direct2D). So a request can be
//   granted a whole frame later: requestToPaintMs exposes exactly that.
// - paintMs is the user paint() body only. Work the peer does around it
//   (context creation, Present) shows up as interPaint gap with empty paint
//   time - that combination is the signature of a presentation-side cap.
// - a steady 30 paints/s with a stable picture is a success; 60/s with a
//   vibrating text is not. The snapshot feeds a human judgement, it does
//   not replace it.
//
// Threading: message thread only, no locks, no allocation per sample beyond
// a bounded ring (the last 1024 samples per series, which is what the
// percentiles describe). Timestamps are milliseconds from
// juce::Time::getMillisecondCounterHiRes() unless the caller passes its own
// clock (the smoke test does, for determinism).

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace ebs
{

class ScrollMetrics
{
public:
    static constexpr std::size_t maxSamples = 1024;

    struct Snapshot
    {
        int ticks = 0;
        int repaintRequests = 0;
        int paints = 0;
        double measuredSec = 0.0;

        double paintMsMean = 0.0;
        double paintMsP50 = 0.0;
        double paintMsP95 = 0.0;
        double paintMsMax = 0.0;

        double interPaintMsMean = 0.0;
        double interPaintMsP50 = 0.0;
        double interPaintMsP95 = 0.0;
        double interPaintMsMax = 0.0;

        double tickMsMean = 0.0;
        double tickMsP95 = 0.0;

        // Latest-request to paint-start, over the paints that had a pending
        // request. Near zero under GDI/WM_PAINT; one frame period under a
        // vsync-deferred peer.
        double requestToPaintMsMean = 0.0;
        double requestToPaintMsP95 = 0.0;

        double ticksPerSec() const noexcept
        {
            return measuredSec > 0.0 ? (double) ticks / measuredSec : 0.0;
        }
        double requestsPerSec() const noexcept
        {
            return measuredSec > 0.0 ? (double) repaintRequests / measuredSec : 0.0;
        }
        double paintsPerSec() const noexcept
        {
            return measuredSec > 0.0 ? (double) paints / measuredSec : 0.0;
        }

        /** One log line, label first. Numbers are rounded to the precision a
            breadcrumb (or a bench CSV row) can use without lying. */
        juce::String toLogLine (const juce::String& label) const
        {
            return label
                 + " ticks/s=" + juce::String (ticksPerSec(), 1)
                 + " requests/s=" + juce::String (requestsPerSec(), 1)
                 + " paints/s=" + juce::String (paintsPerSec(), 1)
                 + " paintMs avg=" + juce::String (paintMsMean, 2)
                 + " p95=" + juce::String (paintMsP95, 2)
                 + " max=" + juce::String (paintMsMax, 2)
                 + " gapMs avg=" + juce::String (interPaintMsMean, 2)
                 + " p95=" + juce::String (interPaintMsP95, 2)
                 + " max=" + juce::String (interPaintMsMax, 2)
                 + " tickMs p95=" + juce::String (tickMsP95, 2)
                 + " reqToPaintMs avg=" + juce::String (requestToPaintMsMean, 2)
                 + " p95=" + juce::String (requestToPaintMsP95, 2);
        }
    };

    // ---- recording (message thread) ---------------------------------------

    void recordTick (double nowMs = -1.0)
    {
        const double now = resolve (nowMs);
        startWindowIfNeeded (now);
        if (lastTickMs_ >= 0.0 && ticks_ > 0)
            tickGaps_.push (now - lastTickMs_);
        lastTickMs_ = now;
        ++ticks_;
    }

    void recordRepaintRequest (double nowMs = -1.0)
    {
        const double now = resolve (nowMs);
        startWindowIfNeeded (now);
        pendingRequestMs_ = now;
        ++repaintRequests_;
    }

    /** Returns the begin stamp; hand it back to recordPaintEnd. Prefer the
        PaintScope RAII below in paint() bodies with early returns. */
    double recordPaintBegin (double nowMs = -1.0)
    {
        const double now = resolve (nowMs);
        startWindowIfNeeded (now);
        if (pendingRequestMs_ >= 0.0)
        {
            requestLatencies_.push (juce::jmax (0.0, now - pendingRequestMs_));
            pendingRequestMs_ = -1.0;
        }
        if (lastPaintBeginMs_ >= 0.0 && paints_ > 0)
            interPaintGaps_.push (juce::jmax (0.0, now - lastPaintBeginMs_));
        lastPaintBeginMs_ = now;
        return now;
    }

    void recordPaintEnd (double beginMs, double nowMs = -1.0)
    {
        const double now = resolve (nowMs);
        paintDurations_.push (juce::jmax (0.0, now - beginMs));
        ++paints_;
    }

    /** RAII bracket for a paint() body: records the duration however the
        body leaves (normal return, early return). */
    class PaintScope
    {
    public:
        explicit PaintScope (ScrollMetrics& m) noexcept
            : metrics_ (m), beginMs_ (m.recordPaintBegin()) {}
        ~PaintScope() { metrics_.recordPaintEnd (beginMs_); }
        PaintScope (const PaintScope&) = delete;
        PaintScope& operator= (const PaintScope&) = delete;

    private:
        ScrollMetrics& metrics_;
        double beginMs_;
    };

    // ---- reading ------------------------------------------------------------

    int getTickCount() const noexcept { return ticks_; }
    int getRepaintRequestCount() const noexcept { return repaintRequests_; }
    int getPaintCount() const noexcept { return paints_; }

    Snapshot snapshot (double nowMs = -1.0) const
    {
        Snapshot s;
        s.ticks = ticks_;
        s.repaintRequests = repaintRequests_;
        s.paints = paints_;
        const double now = resolve (nowMs);
        s.measuredSec = windowStartMs_ >= 0.0
                      ? juce::jmax (0.0, now - windowStartMs_) / 1000.0 : 0.0;

        s.paintMsMean = paintDurations_.mean();
        s.paintMsP50 = paintDurations_.percentile (50.0);
        s.paintMsP95 = paintDurations_.percentile (95.0);
        s.paintMsMax = paintDurations_.max();

        s.interPaintMsMean = interPaintGaps_.mean();
        s.interPaintMsP50 = interPaintGaps_.percentile (50.0);
        s.interPaintMsP95 = interPaintGaps_.percentile (95.0);
        s.interPaintMsMax = interPaintGaps_.max();

        s.tickMsMean = tickGaps_.mean();
        s.tickMsP95 = tickGaps_.percentile (95.0);

        s.requestToPaintMsMean = requestLatencies_.mean();
        s.requestToPaintMsP95 = requestLatencies_.percentile (95.0);
        return s;
    }

    /** Read, then reset - in that order, in one call. The two historical
        "zero" readings in the LyricRoll session were reset-then-read. */
    Snapshot takeSnapshot (double nowMs = -1.0)
    {
        auto s = snapshot (nowMs);
        reset (nowMs);
        return s;
    }

    void reset (double nowMs = -1.0)
    {
        ticks_ = 0;
        repaintRequests_ = 0;
        paints_ = 0;
        paintDurations_.clear();
        interPaintGaps_.clear();
        tickGaps_.clear();
        requestLatencies_.clear();
        lastTickMs_ = -1.0;
        lastPaintBeginMs_ = -1.0;
        pendingRequestMs_ = -1.0;
        windowStartMs_ = resolve (nowMs);
    }

private:
    static double resolve (double nowMs) noexcept
    {
        return nowMs >= 0.0 ? nowMs
                            : juce::Time::getMillisecondCounterHiRes();
    }

    void startWindowIfNeeded (double now) noexcept
    {
        if (windowStartMs_ < 0.0)
            windowStartMs_ = now;
    }

    struct Ring
    {
        void push (double v)
        {
            buffer_[head_] = v;
            head_ = (head_ + 1) % maxSamples;
            ++count_;
        }
        void clear() noexcept { head_ = 0; count_ = 0; }
        std::size_t size() const noexcept
        {
            return (std::size_t) juce::jmin (count_, (int) maxSamples);
        }

        double mean() const
        {
            const auto n = size();
            if (n == 0)
                return 0.0;
            double sum = 0.0;
            for (std::size_t i = 0; i < n; ++i)
                sum += buffer_[i];
            return sum / (double) n;
        }

        double max() const
        {
            const auto n = size();
            double m = 0.0;
            for (std::size_t i = 0; i < n; ++i)
                m = juce::jmax (m, buffer_[i]);
            return m;
        }

        /** Nearest-rank percentile over the stored (recent) samples. */
        double percentile (double pct) const
        {
            const auto n = size();
            if (n == 0)
                return 0.0;
            std::array<double, maxSamples> copy {};
            for (std::size_t i = 0; i < n; ++i)
                copy[i] = buffer_[i];
            std::sort (copy.begin(), copy.begin() + (std::ptrdiff_t) n);
            const auto rank = (std::size_t) std::ceil (pct / 100.0 * (double) n);
            const auto idx = juce::jlimit<std::size_t> (0, n - 1,
                                                        rank == 0 ? 0 : rank - 1);
            return copy[idx];
        }

        std::array<double, maxSamples> buffer_ {};
        std::size_t head_ = 0;
        int count_ = 0;
    };

    Ring paintDurations_, interPaintGaps_, tickGaps_, requestLatencies_;
    int ticks_ = 0;
    int repaintRequests_ = 0;
    int paints_ = 0;
    double windowStartMs_ = -1.0;
    double lastTickMs_ = -1.0;
    double lastPaintBeginMs_ = -1.0;
    double pendingRequestMs_ = -1.0;
};

} // namespace ebs
