// ScrollBench.cpp
// eiffelbs-ui - disposable scrolling prototype + replayable measurement bench.
//
// Copyright (C) 2026 EiffelBS. Licensed under AGPLv3.
//
// One process runs ONE configuration for a few seconds, with a warm-up
// window excluded, then prints one human line (ebs::ScrollMetrics) and one
// CSV-prefixed row. A PowerShell loop drives the matrix; the same commands
// are the protocol on macOS (the bench is cross-platform JUCE).
//
// Configurations (the variables the LyricRoll session kept confounding):
//   --mode centre     single component, fractional view offset moved every
//                     tick so the playhead stays centred (continuous scroll)
//   --mode page       single component, view offset jumps a page at 92% of
//                     the span (the shipped LyricRoll follow strategy)
//   --mode viewport   giant child (sec * pxPerSec wide) inside juce::Viewport,
//                     the viewport is scrolled to centre the playhead
//   --mode lyricroll  the real ebs::LyricRoll in page-follow, as the host
//                     panel drives it
//   --engine gdi|d2d|auto   ComponentPeer rendering engine (Windows: 0 GDI,
//                     1 Direct2D, the JUCE 8 default for top-level windows;
//                     macOS: ignored - one CoreGraphics/CA path)
//   --hz N            driver timer cadence REQUESTED (delivered is measured)
//   --full            full-area repaint per tick instead of playhead bands
//   --flush           performAnyPendingRepaintsNow() after each request
//                     (a no-op under the Windows Direct2D peer - measured)
//   --nocachebg       no cached background layer (viewwindow modes)
//   --secondary       a second identical animated window on the same
//                     message thread (main-window contention probe)
//   --csv PATH        append the CSV row to PATH
//
// The drawing is deliberately boring and identical in spirit to a note roll:
// grid lines, a ruler with text, ~400 note rectangles with a fitted
// syllable, and a sub-pixel playhead. If the minimal component cannot hold
// a cadence, no editor built on the same mechanism will either.

#if defined(_WIN32) && ! defined(NOMINMAX)
 #define NOMINMAX 1
#endif
#if defined(_WIN32)
 #include <Windows.h>
#endif
#if defined(JUCE_MAC)
 #include <CoreGraphics/CoreGraphics.h>
#endif

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <eiffelbs/Theme.h>
#include <eiffelbs/Fonts.h>
#include <eiffelbs/ScrollMetrics.h>
#include <eiffelbs/LyricRoll.h>

#include <cmath>
#include <cstdio>

namespace
{

struct Config
{
    juce::String mode = "page";      // centre | page | viewport | lyricroll
    juce::String engine = "auto";    // gdi | d2d | auto
    int hz = 120;
    double measureSec = 5.0;
    double warmupSec = 1.0;
    double speed = 1.0;              // playhead seconds per real second
    double spanSec = 12.0;           // visible window, viewwindow modes
    bool fullRepaint = false;
    bool flush = false;
    bool cacheBg = true;
    bool secondary = false;
    bool quietSecondary = false;
    int width = 1400;
    int height = 800;
    juce::File csvFile;
};

double displayRefreshHz()
{
#if JUCE_WINDOWS
    DEVMODEW dm{};
    dm.dmSize = sizeof (dm);
    return EnumDisplaySettingsW (nullptr, ENUM_CURRENT_SETTINGS, &dm)
        ? (double) dm.dmDisplayFrequency : 0.0;
#elif JUCE_MAC
    if (auto* mode = CGDisplayCopyDisplayMode (CGMainDisplayID()))
    {
        const double hz = CGDisplayModeGetRefreshRate (mode);
        CGDisplayModeRelease (mode);
        return hz;
    }
    return 0.0;
#else
    return 0.0;
#endif
}

struct BenchNote
{
    double startSec = 0.0;
    double lengthSec = 0.4;
    int pitch = 60;
    juce::String syllable;
};

std::vector<BenchNote> makeNotes (double totalSec)
{
    static const char* words[] = { "who", "says", "not", "the", "night",
                                   "turns", "a", "gain", "and", "still" };
    std::vector<BenchNote> notes;
    int k = 0;
    for (double t = 0.4; t < totalSec - 1.0; t += 0.45, ++k)
    {
        BenchNote n;
        n.startSec = t;
        n.lengthSec = 0.32;
        n.pitch = 55 + (k * 7) % 29;
        n.syllable = words[k % 10];
        notes.push_back (n);
    }
    return notes;
}

// The disposable content component: text + lines + playhead, in a view
// window (offset) or in giant-child coordinates (viewport mode).
class BenchContent final : public juce::Component
{
public:
    static constexpr double totalSec = 180.0;
    static constexpr double pxPerSec = 100.0;   // viewport-child scale

    explicit BenchContent (const Config& cfgIn)
        : cfg (cfgIn), notes (makeNotes (totalSec))
    {
        setOpaque (true);
    }

    ebs::ScrollMetrics metrics;

    void setViewStartSec (double s) { viewStartSec_ = s; bgDirty_ = true; }
    double getViewStartSec() const noexcept { return viewStartSec_; }

    double xForSec (double sec) const noexcept
    {
        if (cfg.mode == "viewport")
            return sec * pxPerSec;
        const auto g = gridBounds();
        return (double) g.getX()
             + (sec - viewStartSec_) / cfg.spanSec * (double) g.getWidth();
    }

    /** Incremental playhead repaint: the band left and the band entered,
        like ebs::LyricRoll::setPlayheadSec, unless fullRepaint is set. */
    void requestPlayhead (double previousSec, double nowSec)
    {
        metrics.recordRepaintRequest();
        if (cfg.fullRepaint || cfg.mode == "viewport")
        {
            repaint();
            return;
        }
        auto band = [this] (double sec)
        {
            const int x = (int) std::floor (xForSec (sec));
            return juce::Rectangle<int> (x - 24, 0, 32, getHeight());
        };
        auto dirty = band (previousSec).getUnion (band (nowSec));
        if (dirty.isEmpty())
            repaint();
        else
            repaint (dirty);
    }

    void paint (juce::Graphics& g) override
    {
        const ebs::ScrollMetrics::PaintScope scope (metrics);
        const auto grid = gridBounds();
        if (grid.isEmpty())
            return;

        const auto clipNow = g.getClipBounds();
        const bool cacheThisPaint = cfg.cacheBg && cfg.mode != "viewport";
        if (cacheThisPaint)
        {
            if (bgDirty_ || bg_.isNull() || bg_.getWidth() != getWidth()
                || bg_.getHeight() != getHeight())
            {
                bg_ = juce::Image (juce::Image::RGB, getWidth(), getHeight(), true);
                juce::Graphics bg (bg_);
                drawBackground (bg, grid, grid);
                bgDirty_ = false;
            }
            const auto clip = g.getClipBounds().getIntersection (bg_.getBounds());
            if (! clip.isEmpty())
                g.drawImage (bg_, clip.getX(), clip.getY(), clip.getWidth(),
                             clip.getHeight(), clip.getX(), clip.getY(),
                             clip.getWidth(), clip.getHeight());
        }
        else
        {
            drawBackground (g, grid, clipNow);
        }

        const auto clip = clipNow;
        // In viewport mode the child's local origin never moves: the visible
        // window is whatever the clip (already translated by the viewport)
        // covers.
        const double winStart = cfg.mode == "viewport"
            ? (double) clip.getX() / pxPerSec : viewStartSec_;
        const double winEnd = cfg.mode == "viewport"
            ? (double) clip.getRight() / pxPerSec
            : viewStartSec_ + cfg.spanSec;
        const int rows = 37;
        const double rowH = (double) grid.getHeight() / rows;

        for (const auto& note : notes)
        {
            if (note.startSec + note.lengthSec <= winStart || note.startSec >= winEnd)
                continue;
            const double x0 = xForSec (note.startSec);
            const double x1 = xForSec (note.startSec + note.lengthSec);
            const int y = grid.getY()
                        + (int) ((83 - note.pitch) * rowH);
            juce::Rectangle<int> b ((int) x0, y, juce::jmax (2, (int) (x1 - x0)),
                                    juce::jmax (6, (int) rowH));
            if (! b.intersects (clip))
                continue;
            g.setColour (ebs::accentSoft());
            g.fillRect (b);
            g.setColour (ebs::accent());
            g.drawRect (b, 1);
            g.setFont (ebs::fontHint());
            g.setColour (ebs::text());
            g.drawFittedText (note.syllable, b, juce::Justification::centred, 1);
        }

        // Sub-pixel playhead with the same short tail as LyricRoll.
        if (playheadSec_ >= winStart && playheadSec_ <= winEnd)
        {
            const float x = (float) xForSec (playheadSec_);
            const float tail = 18.0f;
            for (float t = tail; t > 0.0f; t -= 3.0f)
            {
                g.setColour (ebs::danger().withAlpha (0.18f * (1.0f - t / tail)));
                g.fillRect (juce::Rectangle<float> (x - t, (float) grid.getY(), 3.0f,
                                                    (float) grid.getHeight()));
            }
            g.setColour (ebs::danger().withAlpha (0.85f));
            g.fillRect (juce::Rectangle<float> (x - 0.5f, (float) grid.getY(), 1.4f,
                                                (float) grid.getHeight()));
        }
    }

    void setPlayheadSecValue (double s) noexcept { playheadSec_ = s; }

private:
    juce::Rectangle<int> gridBounds() const noexcept
    {
        return getLocalBounds().withTrimmedTop (18);
    }

    void drawBackground (juce::Graphics& g, juce::Rectangle<int> grid,
                         juce::Rectangle<int> clip) const
    {
        g.fillAll (ebs::bgPanel());
        const int rows = 37;
        const double rowH = (double) grid.getHeight() / rows;
        g.setColour (ebs::grid());
        for (int r = 0; r < rows; ++r)
            g.drawHorizontalLine (grid.getY() + (int) ((r + 1) * rowH),
                                  (float) grid.getX(), (float) grid.getRight());
        const double winStart = cfg.mode == "viewport"
            ? (double) clip.getX() / pxPerSec : viewStartSec_;
        const double winEnd = cfg.mode == "viewport"
            ? (double) clip.getRight() / pxPerSec
            : viewStartSec_ + cfg.spanSec;
        g.setFont (ebs::fontHint());
        g.setColour (ebs::textDim());
        for (int s = (int) std::floor (winStart); s <= (int) std::ceil (winEnd); ++s)
        {
            const int x = (int) xForSec ((double) s);
            if (x < grid.getX() - 40 || x > grid.getRight() + 40)
                continue;
            g.drawVerticalLine (x, (float) grid.getY(), (float) grid.getBottom());
            g.drawText (juce::String (s) + "s", x + 2, 1, 30, 16,
                        juce::Justification::left);
        }
    }

    Config cfg;
    std::vector<BenchNote> notes;
    double viewStartSec_ = 0.0;
    double playheadSec_ = -1.0;
    juce::Image bg_;
    bool bgDirty_ = true;
};

class BenchWindow final : public juce::DocumentWindow, public juce::Timer
{
public:
    explicit BenchWindow (const Config& cfgIn)
        : juce::DocumentWindow ("ScrollBench " + cfgIn.mode,
                                juce::Colours::darkgrey,
                                juce::DocumentWindow::allButtons),
          cfg (cfgIn), content (cfgIn)
    {
        setSize (cfg.width, cfg.height);
        setUsingNativeTitleBar (true);

        if (cfg.mode == "lyricroll")
        {
            buildRoll();
            setContentNonOwned (&roll, false);
        }
        else if (cfg.mode == "viewport")
        {
            viewport.setViewPosition (0, 0);
            viewport.setScrollBarsShown (true, false);
            content.setSize ((int) (BenchContent::totalSec * BenchContent::pxPerSec),
                             cfg.height - 18);
            viewport.setViewedComponent (&content, false);
            setContentNonOwned (&viewport, false);
        }
        else
        {
            setContentNonOwned (&content, false);
        }

        runStartMs_ = juce::Time::getMillisecondCounterHiRes();
        lastTickMs_ = runStartMs_;
        startTimerHz (juce::jmax (1, cfg.hz));
    }

    ~BenchWindow() override { stopTimer(); }

    ebs::ScrollMetrics& activeMetrics() noexcept
    {
        return cfg.mode == "lyricroll" ? roll.getScrollMetrics() : content.metrics;
    }

    int componentCountInWindow() const noexcept
    {
        int n = 1;
        for (int i = 0; i < getNumChildComponents(); ++i)
        {
            ++n;
            const auto* child = getChildComponent (i);
            for (int j = 0; j < child->getNumChildComponents(); ++j)
                ++n;
        }
        return n;
    }

    bool finished = false;

private:
    void buildRoll()
    {
        roll.setTotalSeconds (BenchContent::totalSec);
        roll.setViewSpan (cfg.spanSec);
        std::vector<ebs::LyricRoll::Note> notes;
        for (const auto& src : makeNotes (BenchContent::totalSec))
        {
            ebs::LyricRoll::Note n;
            n.id = (int) notes.size() + 1;
            n.startSec = src.startSec;
            n.lengthSec = src.lengthSec;
            n.pitch = src.pitch;
            n.syllable = src.syllable;
            notes.push_back (n);
        }
        roll.setNotes (notes);
        roll.setReadOnly (true);
    }

    void flushNow()
    {
        if (cfg.flush)
            if (auto* peer = getPeer())
                peer->performAnyPendingRepaintsNow();
    }

    void timerCallback() override
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        const double dtSec = (now - lastTickMs_) / 1000.0;
        lastTickMs_ = now;
        auto& m = activeMetrics();
        m.recordTick (now);

        if (! warmed_ && now - runStartMs_ >= cfg.warmupSec * 1000.0)
        {
            m.reset (now);
            warmed_ = true;
        }

        const double previous = playheadSec_;
        playheadSec_ += juce::jmax (0.0, dtSec) * cfg.speed;
        bool wrapped = false;
        if (playheadSec_ >= BenchContent::totalSec)
        {
            playheadSec_ -= BenchContent::totalSec;
            wrapped = true;
        }

        if (cfg.mode == "lyricroll")
        {
            roll.setPlayheadSec (playheadSec_);
            const double span = roll.viewSpanSec();
            const double vs = roll.viewStartSec();
            if (wrapped || playheadSec_ < vs || playheadSec_ > vs + span * 0.92)
                roll.setViewStart (playheadSec_ - span * 0.02);
            flushNow();
        }
        else if (cfg.mode == "viewport")
        {
            content.setPlayheadSecValue (playheadSec_);
            content.requestPlayhead (previous, playheadSec_);
            const int centrePx = (int) (playheadSec_ * BenchContent::pxPerSec);
            viewport.setViewPosition (juce::jlimit (0,
                (int) (BenchContent::totalSec * BenchContent::pxPerSec) - viewport.getWidth(),
                centrePx - viewport.getWidth() / 2),
                viewport.getViewPositionY());
            flushNow();
        }
        else if (cfg.mode == "centre")
        {
            content.setPlayheadSecValue (playheadSec_);
            const double span = cfg.spanSec;
            double vs = juce::jlimit (0.0, BenchContent::totalSec - span,
                                      playheadSec_ - span * 0.5);
            // Pixel-align like LyricRoll: whole-pixel steps, sub-pixel cursor.
            const int w = content.getWidth();
            if (w > 0)
            {
                const double perPixel = span / (double) w;
                vs = std::round (vs / perPixel) * perPixel;
                vs = juce::jlimit (0.0, BenchContent::totalSec - span, vs);
            }
            if (wrapped || std::abs (vs - content.getViewStartSec()) > 1e-12
                || cfg.fullRepaint)
            {
                content.setViewStartSec (vs);
                content.requestPlayhead (previous, playheadSec_);
                if (! cfg.fullRepaint && ! wrapped)
                    content.repaint();   // the view moved: bands are not enough
            }
            else
            {
                content.requestPlayhead (previous, playheadSec_);
            }
            flushNow();
        }
        else   // page
        {
            content.setPlayheadSecValue (playheadSec_);
            const double span = cfg.spanSec;
            const double vs = content.getViewStartSec();
            if (wrapped || playheadSec_ < vs || playheadSec_ > vs + span * 0.92)
            {
                content.setViewStartSec (playheadSec_ - span * 0.02);
                content.requestPlayhead (previous, playheadSec_);
                content.repaint();       // page turn: everything changed
            }
            else
            {
                content.requestPlayhead (previous, playheadSec_);
            }
            flushNow();
        }

        if (warmed_ && ! finished && cfg.quietSecondary == false
            && now - runStartMs_ >= (cfg.warmupSec + cfg.measureSec) * 1000.0)
        {
            finished = true;
            const auto snap = activeMetrics().takeSnapshot (now);
            printResults (snap, now);
            juce::MessageManager::getInstance()->stopDispatchLoop();
        }
        else if (cfg.quietSecondary && now - runStartMs_
                 >= (cfg.warmupSec + cfg.measureSec + 30.0) * 1000.0)
        {
            stopTimer();
        }
    }

    void printResults (const ebs::ScrollMetrics::Snapshot& s, double nowMs)
    {
        (void) nowMs;
        juce::String engines;
        int engineIndex = -1;
        if (auto* peer = getPeer())
        {
            engines = peer->getAvailableRenderingEngines().joinIntoString (",");
            engineIndex = peer->getCurrentRenderingEngine();
        }
        const juce::String label = "BENCH mode=" + cfg.mode
                                 + " engine=" + juce::String (engineIndex)
                                 + " hz=" + juce::String (cfg.hz)
                                 + " full=" + (cfg.fullRepaint ? "1" : "0")
                                 + " flush=" + (cfg.flush ? "1" : "0")
                                 + " cachebg=" + (cfg.cacheBg ? "1" : "0")
                                 + " secondary=" + (cfg.secondary ? "1" : "0");
        std::printf ("%s\n", s.toLogLine (label).toRawUTF8());

        const juce::String csv = juce::String ("CSV")
            + ",mode=" + cfg.mode
            + ",engineIndex=" + juce::String (engineIndex)
            + ",engines=" + engines
            + ",hz=" + juce::String (cfg.hz)
            + ",full=" + juce::String (cfg.fullRepaint ? 1 : 0)
            + ",flush=" + juce::String (cfg.flush ? 1 : 0)
            + ",cachebg=" + juce::String (cfg.cacheBg ? 1 : 0)
            + ",secondary=" + juce::String (cfg.secondary ? 1 : 0)
            + ",displayHz=" + juce::String (displayRefreshHz(), 1)
            + ",window=" + juce::String (cfg.width) + "x" + juce::String (cfg.height)
            + ",spanSec=" + juce::String (cfg.spanSec, 1)
            + ",notes=400"
            + ",components=" + juce::String (componentCountInWindow())
            + ",ticks=" + juce::String (s.ticks)
            + ",requests=" + juce::String (s.repaintRequests)
            + ",paints=" + juce::String (s.paints)
            + ",sec=" + juce::String (s.measuredSec, 2)
            + ",ticksPerSec=" + juce::String (s.ticksPerSec(), 1)
            + ",requestsPerSec=" + juce::String (s.requestsPerSec(), 1)
            + ",paintsPerSec=" + juce::String (s.paintsPerSec(), 1)
            + ",paintMsMean=" + juce::String (s.paintMsMean, 3)
            + ",paintMsP95=" + juce::String (s.paintMsP95, 3)
            + ",paintMsMax=" + juce::String (s.paintMsMax, 3)
            + ",gapMsMean=" + juce::String (s.interPaintMsMean, 3)
            + ",gapMsP50=" + juce::String (s.interPaintMsP50, 3)
            + ",gapMsP95=" + juce::String (s.interPaintMsP95, 3)
            + ",gapMsMax=" + juce::String (s.interPaintMsMax, 3)
            + ",tickMsP95=" + juce::String (s.tickMsP95, 3)
            + ",reqToPaintMean=" + juce::String (s.requestToPaintMsMean, 3)
            + ",reqToPaintP95=" + juce::String (s.requestToPaintMsP95, 3);
        std::printf ("%s\n", csv.toRawUTF8());
        std::fflush (stdout);
        if (cfg.csvFile != juce::File())
        {
            auto os = cfg.csvFile.createOutputStream();
            if (os != nullptr)
                os->writeString (csv + "\n");
        }
    }

    Config cfg;
    BenchContent content;
    ebs::LyricRoll roll;
    juce::Viewport viewport;
    double runStartMs_ = 0.0;
    double lastTickMs_ = 0.0;
    double playheadSec_ = 0.0;
    bool warmed_ = false;
};

Config parseArgs (const juce::StringArray& args)
{
    Config cfg;
    for (int i = 0; i < args.size(); ++i)
    {
        const auto a = args[i];
        auto next = [&] (const juce::String& fallback)
        {
            return i + 1 < args.size() ? args[++i] : fallback;
        };
        if (a == "--mode") cfg.mode = next (cfg.mode);
        else if (a == "--engine") cfg.engine = next (cfg.engine);
        else if (a == "--hz") cfg.hz = next ("120").getIntValue();
        else if (a == "--seconds") cfg.measureSec = next ("5").getDoubleValue();
        else if (a == "--warmup") cfg.warmupSec = next ("1").getDoubleValue();
        else if (a == "--speed") cfg.speed = next ("1").getDoubleValue();
        else if (a == "--span") cfg.spanSec = next ("12").getDoubleValue();
        else if (a == "--width") cfg.width = next ("1400").getIntValue();
        else if (a == "--height") cfg.height = next ("800").getIntValue();
        else if (a == "--csv") cfg.csvFile = juce::File (next (""));
        else if (a == "--full") cfg.fullRepaint = true;
        else if (a == "--flush") cfg.flush = true;
        else if (a == "--nocachebg") cfg.cacheBg = false;
        else if (a == "--secondary") cfg.secondary = true;
    }
    return cfg;
}

} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    juce::StringArray args;
    for (int i = 1; i < argc; ++i)
        args.add (juce::String::fromUTF8 (argv[i]));

    const auto cfg = parseArgs (args);

    auto window = std::make_unique<BenchWindow> (cfg);
    window->setVisible (true);

    std::unique_ptr<BenchWindow> secondary;
    if (cfg.secondary)
    {
        auto scfg = cfg;
        scfg.quietSecondary = true;
        scfg.secondary = false;
        secondary = std::make_unique<BenchWindow> (scfg);
        secondary->setTopLeftPosition (window->getX() + 60, window->getY() + 60);
        secondary->setVisible (true);
    }

    if (auto* peer = window->getPeer())
    {
        const auto engines = peer->getAvailableRenderingEngines();
        std::printf ("engines=[%s] current=%d displayHz=%.1f\n",
                     engines.joinIntoString (",").toRawUTF8(),
                     peer->getCurrentRenderingEngine(), displayRefreshHz());
        int want = -1;
        if (cfg.engine == "gdi") want = 0;
        else if (cfg.engine == "d2d") want = 1;
        if (want >= 0 && engines.size() > want)
        {
            peer->setCurrentRenderingEngine (want);
            std::printf ("engine set to %d (%s), now %d\n", want,
                         engines[want].toRawUTF8(),
                         peer->getCurrentRenderingEngine());
        }
        std::fflush (stdout);
    }

    juce::MessageManager::getInstance()->runDispatchLoop();
    secondary.reset();
    window.reset();
    return 0;
}
