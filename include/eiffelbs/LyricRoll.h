#pragma once
/*
 * LyricRoll - a reusable note + syllable editor for sung lines.
 *
 * WHY THIS IS SHARED
 * ==================
 * Drawing notes on a time/pitch grid and typing a syllable under each note is
 * not a property of one host: any EiffelBS project that authors a melody with
 * words needs the same geometry (seconds to pixels, MIDI pitch to rows), the
 * same gestures (select, move, resize, rename) and the same compact preview
 * (a strip of syllable cells in time order). It therefore lives here, painted
 * exclusively with ebs primitives, and carries NO host types: a caller adapts
 * its own note model to `LyricRoll::Note` and reads it back after an edit.
 *
 * WHAT IT IS NOT
 * ==============
 * Not a phonemizer and not a validator. The host decides which syllables are
 * legal; this component only edits the text it was given. Not a synth: no
 * audio, no engine, no file access. Not a general MIDI editor: the pitch is a
 * semitone row, there is no velocity, no controller lane and no quantise - a
 * sung syllable has one pitch and one span.
 *
 * THE TWO VIEWS
 * =============
 * PianoRoll is the editor: a pitch gutter, a time ruler, one row per semitone
 * and a rectangle per note showing its syllable and (optionally) its phoneme.
 * SyllableStrip is the preview: no grid, just the syllable cells laid out in
 * time order, for a timeline clip that is too small to carry a full roll.
 * Both views edit the same Note vector, so a host can show a strip in a clip
 * and open the roll in a panel without converting anything.
 */
#include <juce_gui_basics/juce_gui_basics.h>

#include <eiffelbs/Fonts.h>
#include <eiffelbs/PianoGutter.h>
#include <eiffelbs/ScrollMetrics.h>
#include <eiffelbs/Theme.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

namespace ebs
{

class LyricRoll : public juce::Component,
                  public juce::SettableTooltipClient,
                  public juce::TextEditor::Listener
{
public:
    /** The one editable fact: a syllable sung on one pitch for one span.
        `id` is host-owned and is what every callback and hit test reports. */
    struct Note
    {
        int id = 0;
        double startSec = 0.0;
        double lengthSec = 0.25;
        int pitch = 60;             // MIDI semitone
        juce::String syllable;
        juce::String phoneme;       // shown dim under the syllable, optional
        int noteType = 2;           // 1 rest, 2 lyric, 3 slur - host convention
        /** Host-owned flag: this note carries no usable value (an unknown
            word, a phoneme the engine cannot resolve). Painted as an error so
            a broken cell is visible before a render is attempted. */
        bool unresolved = false;
    };

    enum class Mode { PianoRoll, SyllableStrip };

    LyricRoll()
    {
        setTooltip ("Click a note to select, drag to move it, drag its right"
                    " edge to resize, double-click to edit its syllable."
                    " Double-click empty space to add a note (Alt adds a rest),"
                    " Delete to remove."
                    " Right-click for Edit and the note Type."
                    " Arrow keys move the selected note: up/down for pitch,"
                    " left/right in time (Shift = coarser steps)."
                    " T cycles the selected note's type: lyric, slur, rest.");
        setMouseCursor (juce::MouseCursor::CrosshairCursor);
        // The arrow keys are a note gesture here, not a scroll gesture.
        setWantsKeyboardFocus (true);
    }

    // ---- the host contract -------------------------------------------------

    void setNotes (const std::vector<Note>& notes)
    {
        backgroundDirty_ = true;
        notes_ = notes;
        if (selectedId_ != 0 && ! has (selectedId_))
            selectedId_ = 0;
        repaint();
    }

    const std::vector<Note>& getNotes() const noexcept { return notes_; }

    /** Total visible time. 0 means "fit the notes" with a small tail, so a
        host that has not measured its clip yet still gets a usable editor. */
    void setTotalSeconds (double seconds) noexcept
    {
        backgroundDirty_ = true;
        totalSec_ = (std::isfinite (seconds) && seconds > 0.0) ? seconds : 0.0;
        repaint();
    }
    double getTotalSeconds() const noexcept { return spanSeconds(); }

    /** Semitone rows shown in PianoRoll mode. The default covers a singer's
        practical range; a host narrows it for a child voice. */
    void setPitchRange (int low, int high) noexcept
    {
        backgroundDirty_ = true;
        lowPitch_ = juce::jlimit (0, 127, juce::jmin (low, high));
        highPitch_ = juce::jlimit (0, 127, juce::jmax (low, high));
        if (highPitch_ <= lowPitch_)
        {
            lowPitch_ = 48;
            highPitch_ = 84;
        }
        repaint();
    }
    int getLowPitch() const noexcept { return lowPitch_; }
    int getHighPitch() const noexcept { return highPitch_; }

    void setMode (Mode mode) noexcept
    {
        if (mode_ == mode)
            return;
        mode_ = mode;
        repaint();
    }
    Mode getMode() const noexcept { return mode_; }

    void setReadOnly (bool readOnly) noexcept
    {
        readOnly_ = readOnly;
        repaint();
    }
    bool isReadOnly() const noexcept { return readOnly_; }

    /** A host with a STICKY piano gutter next to a scrolling viewport turns
        the inline gutter off; the grid gains the freed width. */
    void setPianoVisible (bool visible) noexcept
    {
        if (pianoVisible_ == visible)
            return;
        pianoVisible_ = visible;
        repaint();
    }
    bool isPianoVisible() const noexcept { return pianoVisible_; }

    /** Colour the pitch rows / keys belonging to a scale. Empty intervals
        clear the highlight. `rootPc` is 0..11 (0 = C). */
    void setScale (int rootPc, const std::vector<int>& intervals) noexcept
    {
        backgroundDirty_ = true;
        scaleRoot_ = ((rootPc % 12) + 12) % 12;
        scaleIntervals_ = intervals;
        repaint();
    }

    /** Cycle the selected note's upstream type 2 (lyric) -> 3 (slur) ->
        1 (rest) -> 2. Hosts can also bind this to their own control; the
        component itself binds T so the gesture exists in every consumer. */
    void cycleSelectedNoteType()
    {
        if (readOnly_ || selectedId_ == 0)
            return;
        auto* note = findMutable (selectedId_);
        if (note == nullptr)
            return;
        note->noteType = note->noteType == 2 ? 3
                       : note->noteType == 3 ? 1 : 2;
        if (onNoteChanged)
            onNoteChanged (*note);
        repaint();
    }

    void setSelectedId (int id) noexcept
    {
        if (selectedId_ == id)
            return;
        selectedId_ = has (id) ? id : 0;
        repaint();
    }
    int getSelectedId() const noexcept { return selectedId_; }

    /** Total milliseconds spent inside paint() since the last reset: with
        the count, a host can tell "expensive paint" from "paint never
        called". */
    double takePaintMs() const noexcept { return paintMsTotal_; }
    void resetPaintMs() noexcept { paintMsTotal_ = 0.0; }

    /** How many times this component has painted; a host measuring the
        cost of a 60 Hz cursor reads it and resets it. */
    int takePaintCount() const noexcept { return paintCount_; }
    /** How many repaints the playhead ASKED for: the number the peer
        actually granted is takePaintCount(). */
    int takeRepaintRequests() const noexcept { return repaintRequests_; }
    void resetRepaintRequests() noexcept { repaintRequests_ = 0; }

    int resetPaintCount() noexcept
    {
        const int was = paintCount_;
        paintCount_ = 0;
        return was;
    }

    /** The shared scroll harness (ebs::ScrollMetrics): every playhead
        repaint request and every paint() lands here, with durations and
        inter-paint gaps, so a host log line can report paintMs p95 and the
        request-to-paint latency instead of an average alone. Additive: the
        counters above keep their exact historic meaning. */
    ScrollMetrics& getScrollMetrics() noexcept { return scrollMetrics_; }
    const ScrollMetrics& getScrollMetrics() const noexcept { return scrollMetrics_; }

    /** An optional playhead, driven by the host's transport. No timer here.

        The repaint is INCREMENTAL: a 60 Hz cursor that repaints the whole
        roll (and re-rasterises every syllable) drops frames, and a scrolling
        view then shows torn, unreadable text. Only the two thin bands the
        cursor left and entered, plus the notes it was and is over, are
        repainted. */
    void setPlayheadSec (double seconds) noexcept
    {
        ++repaintRequests_;
        scrollMetrics_.recordRepaintRequest();
        const double previous = playheadSec_;
        playheadSec_ = (std::isfinite (seconds) && seconds >= 0.0)
                           ? seconds : -1.0;
        if (! std::isfinite (playheadSec_) || playheadSec_ == previous)
        {
            repaint();
            return;
        }
        const auto band = [this] (double at)
        {
            if (! std::isfinite (at) || at < 0.0)
                return juce::Rectangle<int>();
            const auto gi = gridBounds();
            const float xf = gi.getX()
                           + (float) ((at - viewStartSec_) / viewSpanSec())
                             * (float) gi.getWidth();
            const int x = (int) std::floor (xf);
            // The band must cover the cursor's TAIL as well as its line: a
            // trail wider than the repainted strip is never cleaned, and the
            // screen fills with the columns of every position it passed.
            const int tail = 22;
            return juce::Rectangle<int> (x - tail, 0, tail + 8, getHeight());
        };
        auto dirty = band (previous).getUnion (band (playheadSec_));
        const auto around = [this] (double at)
        {
            if (! std::isfinite (at) || at < 0.0)
                return juce::Rectangle<int>();
            for (const auto& note : notes_)
                if (at >= note.startSec && at < note.startSec + note.lengthSec)
                    return noteBounds (note.id).expanded (2);
            return juce::Rectangle<int>();
        };
        dirty = dirty.getUnion (around (previous));
        dirty = dirty.getUnion (around (playheadSec_));
        if (dirty.isEmpty())
            repaint();
        else
            repaint (dirty);
    }

    int nextNoteId() const noexcept
    {
        int next = 1;
        for (const auto& n : notes_)
            next = juce::jmax (next, n.id + 1);
        return next;
    }

    // Callbacks are optional; a host that only paints leaves them unset.
    std::function<void (const Note& note)> onNoteChanged;
    std::function<void (int id)> onNoteSelected;
    std::function<void (int id)> onNoteRemoved;
    std::function<void (const Note& note)> onNoteAdded;

    // ---- geometry (also the test seam) ------------------------------------
    // Exposed so a host can place popovers and a smoke test can prove the
    // seconds/pitch mapping without synthesising mouse events.

    static constexpr int gutterWidth = 52;   // piano keys live here
    int pianoWidth() const noexcept { return pianoVisible_ ? gutterWidth : 0; }
    static constexpr int rulerHeight = 18;
    static constexpr int stripHeight = 34;

    juce::Rectangle<int> gridBounds() const noexcept
    {
        if (mode_ == Mode::SyllableStrip)
            return getLocalBounds().withTrimmedTop (rulerHeight / 2);
        return getLocalBounds().withTrimmedLeft (pianoWidth())
                              .withTrimmedTop (rulerHeight);
    }

    /** The VISIBLE window, the way OpenVoxTuner paints its roll: the
        component keeps the viewport's size and the drawing is offset, instead
        of a huge child being scrolled by a Viewport. A Viewport can only move
        by whole pixels and repaints its whole visible area per scroll, which
        made a centred playhead stutter no matter how cheap the drawing was. */
    void setViewStart (double startSec)
    {
        const double limit = juce::jmax (0.0, spanSeconds() - viewSpanSec());
        double next = juce::jlimit (0.0, limit, startSec);
        // ALIGN the window to whole pixels: the syllables then stand still
        // relative to the grid, and the playhead - drawn from its own
        // fractional time - still glides. Kept because the alternative was
        // judged no better and this one is calm with the text.
        if (const int w = gridBounds().getWidth(); w > 0)
        {
            const double perPixel = viewSpanSec() / (double) w;
            next = std::round (next / perPixel) * perPixel;
            next = juce::jlimit (0.0, limit, next);
        }
        if (std::abs (next - viewStartSec_) < 1e-12)
            return;
        viewStartSec_ = next;
        backgroundDirty_ = true;
        scrollMetrics_.recordRepaintRequest();
        repaint();
    }

    void setViewSpan (double spanSec)
    {
        const double next = juce::jlimit (0.05, juce::jmax (0.05, spanSeconds()),
                                          spanSec);
        if (std::abs (next - viewSpanSec_) < 1e-9)
            return;
        viewSpanSec_ = next;
        backgroundDirty_ = true;
        repaint();
    }

    double viewStartSec() const noexcept { return viewStartSec_; }
    double viewSpanSec() const noexcept
    {
        return viewSpanSec_ > 0.0 ? viewSpanSec_ : spanSeconds();
    }

    double spanSeconds() const noexcept
    {
        if (totalSec_ > 0.0)
            return totalSec_;
        double end = 2.0;
        for (const auto& n : notes_)
            end = juce::jmax (end, n.startSec + n.lengthSec + 0.5);
        return end;
    }

    double secondsAtX (int x) const noexcept
    {
        const auto grid = gridBounds();
        if (grid.getWidth() <= 0)
            return 0.0;
        const double fraction = juce::jlimit (
            0.0, 1.0, (double) (x - grid.getX()) / (double) grid.getWidth());
        return juce::jlimit (0.0, spanSeconds(),
                             viewStartSec_ + fraction * viewSpanSec());
    }

    int xAtSeconds (double seconds) const noexcept
    {
        const auto grid = gridBounds();
        if (grid.getWidth() <= 0 || spanSeconds() <= 0.0)
            return grid.getX();
        return grid.getX() + juce::roundToInt (
            juce::jlimit (0.0, 1.0,
                          (seconds - viewStartSec_) / viewSpanSec())
            * (double) grid.getWidth());
    }

    int pitchAtY (int y) const noexcept
    {
        const auto grid = gridBounds();
        const int rows = highPitch_ - lowPitch_ + 1;
        if (grid.getHeight() <= 0 || rows <= 0)
            return lowPitch_;
        // Round, not floor: yAtPitch lands on the TOP of a row, so flooring
        // here would report the row above for every pitch except the highest
        // one. Rounding is the exact inverse of that mapping.
        const double row = (double) (y - grid.getY())
                         / (double) grid.getHeight() * (double) rows;
        return juce::jlimit (lowPitch_, highPitch_,
                             highPitch_ - juce::roundToInt (row));
    }

    int yAtPitch (int pitch) const noexcept
    {
        const auto grid = gridBounds();
        const int rows = highPitch_ - lowPitch_ + 1;
        if (grid.getHeight() <= 0 || rows <= 0)
            return grid.getY();
        return grid.getY() + (int) std::floor (
            (double) (highPitch_ - pitch) / (double) rows
            * (double) grid.getHeight());
    }

    /** The full rectangle of a note by id; empty when the id is unknown. */
    juce::Rectangle<int> noteBounds (int id) const noexcept
    {
        const auto* note = find (id);
        if (note == nullptr)
            return {};

        if (mode_ == Mode::SyllableStrip)
        {
            const auto grid = gridBounds();
            const int x0 = xAtSeconds (note->startSec);
            const int x1 = xAtSeconds (note->startSec + note->lengthSec);
            return { x0, grid.getY(), juce::jmax (2, x1 - x0),
                     juce::jmax (8, grid.getHeight()) };
        }

        const auto grid = gridBounds();
        const int rows = highPitch_ - lowPitch_ + 1;
        const int rowH = rows > 0 ? grid.getHeight() / rows : 0;
        const int x0 = xAtSeconds (note->startSec);
        const int x1 = xAtSeconds (note->startSec + note->lengthSec);
        return { x0, yAtPitch (note->pitch),
                 juce::jmax (2, x1 - x0), juce::jmax (6, rowH) };
    }

    /** Hit test returning the note index in `getNotes()`, or -1. */
    int noteIndexAt (juce::Point<int> point) const noexcept
    {
        for (int i = (int) notes_.size() - 1; i >= 0; --i)
            if (noteBounds (notes_[(size_t) i].id).contains (point))
                return i;
        return -1;
    }

    // ---- painting ----------------------------------------------------------

    /** Everything that does NOT move while the transport runs: the pitch rows,
        the scale wash, the grid and the ruler. Rasterising that on every frame
        cost about 31 ms per paint - measured, not guessed - so at 60 Hz the
        message thread coalesced the paints and the cursor stuttered. It is
        built ONCE into an image and blitted afterwards. */
    void drawBackground (juce::Graphics& g)
    {
        g.fillAll (ebs::bgPanel());
        const auto grid = gridBounds();
        if (grid.isEmpty())
            return;

        if (mode_ == Mode::SyllableStrip)
        {
            drawStrip (g, grid);
            return;
        }

        const int rows = highPitch_ - lowPitch_ + 1;
        const double rowH = rows > 0
            ? (double) grid.getHeight() / (double) rows : 1.0;
        if (pianoVisible_)
            ebs::PianoGutter::drawVertical (
                g, { 0, grid.getY(), pianoWidth(), grid.getHeight() },
                lowPitch_, highPitch_, rowH, scaleRoot_, scaleIntervals_);
        if (! scaleIntervals_.empty())
            for (int pitch = lowPitch_; pitch <= highPitch_; ++pitch)
            {
                int pc = ((pitch % 12) + 12) % 12;
                int offset = pc - scaleRoot_;
                if (offset < 0) offset += 12;
                if (std::find (scaleIntervals_.begin(), scaleIntervals_.end(),
                               offset) == scaleIntervals_.end())
                    continue;
                g.setColour (ebs::accent().withAlpha (0.07f));
                g.fillRect (grid.getX(), yAtPitch (pitch),
                            grid.getWidth(), (int) rowH + 1);
            }
        g.setColour (ebs::grid());
        for (int pitch = lowPitch_; pitch <= highPitch_; ++pitch)
            g.drawHorizontalLine (yAtPitch (pitch) + (int) rowH,
                                  grid.getX(), grid.getRight());
        g.setColour (ebs::scaleLine());
        for (int pitch = lowPitch_; pitch <= highPitch_; ++pitch)
            if (pitch % 12 == 0)
                g.drawHorizontalLine (yAtPitch (pitch) + (int) rowH,
                                      grid.getX(), grid.getRight());

        g.setFont (ebs::fontHint());
        g.setColour (ebs::textDim());
        const int step = juce::jmax (1, (int) std::ceil (viewSpanSec() / 8.0));
        for (int s2 = (int) std::floor (viewStartSec());
             s2 <= (int) std::ceil (viewStartSec_ + viewSpanSec()); s2 += step)
        {
            const int x = xAtSeconds ((double) s2);
            g.drawVerticalLine (x, 0, grid.getY());
            // The same graduation carried down the grid, fainter than the
            // pitch rows: without it the seconds of the ruler have to be
            // mapped onto the notes by eye.
            g.setColour (ebs::grid().withAlpha (0.55f));
            g.drawVerticalLine (x, grid.getY(), grid.getBottom());
            g.setColour (ebs::textDim());
            const auto label = juce::String (s2) + "s";
            // Width from the TEXT, never the piano gutter: with the gutter
            // hidden pianoWidth() is 0 and a 12px box elides every label
            // to "..." - the bug OT's LyricRoll (pianoVisible=false) showed.
            const int labelW = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), label) + 4;
            g.drawText (label, x + 2, 1, labelW, rulerHeight - 2,
                        juce::Justification::left);
        }
    }

    /** Mark the cached background stale (size, scale, rows or span changed). */
    void invalidateBackground() { backgroundDirty_ = true; repaint(); }

    void paint (juce::Graphics& g) override
    {
        const ScrollMetrics::PaintScope scrollPaintScope (scrollMetrics_);
        ++paintCount_;
        const double paintStart = juce::Time::getMillisecondCounterHiRes();
        struct PaintTimer {
            double started; double& total;
            ~PaintTimer() { total += juce::Time::getMillisecondCounterHiRes() - started; }
        } paintTimer { paintStart, paintMsTotal_ };
        const auto grid = gridBounds();
        if (grid.isEmpty())
            return;

        // Reuse the image allocation when only the CONTENT went stale (a
        // centre-follow scroll marks it dirty every frame): allocating a
        // fresh component-sized image per paint is pure overhead there.
        // drawBackground fillAll()s first, so redrawing into the existing
        // image covers every stale pixel.
        const bool recreated = background_.isNull()
                            || background_.getWidth() != getWidth()
                            || background_.getHeight() != getHeight();
        if (recreated)
            background_ = juce::Image (juce::Image::RGB, getWidth(),
                                       getHeight(), true);
        if (backgroundDirty_ || recreated)
        {
            juce::Graphics bg (background_);
            drawBackground (bg);
            backgroundDirty_ = false;
        }
        {
            // Copy only what is being repainted. The layer spans the whole
            // zoomed roll; blitting all of it every frame was the remaining
            // ~16 ms, which is why the paints stayed at half the tick rate.
            const auto clip = g.getClipBounds().getIntersection (
                background_.getBounds());
            if (! clip.isEmpty())
                g.drawImage (background_,
                             clip.getX(), clip.getY(),
                             clip.getWidth(), clip.getHeight(),
                             clip.getX(), clip.getY(),
                             clip.getWidth(), clip.getHeight());
        }

        if (mode_ == Mode::SyllableStrip)
            return;

        // CULL, then draw. Without this the component SHAPED every syllable on
        // every frame even when the band being repainted held one note: at
        // 60 Hz on a long take that is what made a scrolling roll both stutter
        // and render torn text.
        const auto clip = g.getClipBounds();
        const double windowStart = viewStartSec_;
        const double windowEnd = viewStartSec_ + viewSpanSec();
        for (const auto& note : notes_)
        {
            // Outside the window entirely: gone. Clamping its position to the
            // edge (which is what xAtSeconds does) left a one-pixel coloured
            // sliver stuck to the border instead of scrolling away.
            if (note.startSec + note.lengthSec <= windowStart
                || note.startSec >= windowEnd)
                continue;
            if (! noteBounds (note.id).intersects (clip))
                continue;
            drawNote (g, note);
        }

        drawPlayhead (g, grid);
    }

    // ---- component overrides ----------------------------------------------

    void mouseDown (const juce::MouseEvent& event) override
    {
        // Take the keyboard HERE: inside a Viewport the arrows otherwise scroll
        // the row, so this component never sees them and a selected note could
        // not be nudged at all.
        grabKeyboardFocus();
        const int index = noteIndexAt (event.getPosition());
        // Right-click: one note menu for edit and its upstream type. The type
        // was previously reachable only through a host button, which made a
        // per-note decision look like a global mode.
        if (index >= 0 && event.mods.isPopupMenu())
        {
            setSelectedId (notes_[(size_t) index].id);
            if (onNoteSelected)
                onNoteSelected (selectedId_);
            showNoteMenu (notes_[(size_t) index]);
            return;
        }
        if (index >= 0)
        {
            setSelectedId (notes_[(size_t) index].id);
            if (onNoteSelected)
                onNoteSelected (selectedId_);
            if (! readOnly_)
            {
                const auto bounds = noteBounds (selectedId_);
                // 8 px of grab zone, but never more than a third of a narrow
                // note: otherwise a short syllable could only be resized and
                // never moved.
                const int zone = juce::jlimit (3, 8, bounds.getWidth() / 3);
                drag_ = { selectedId_, index,
                          event.position,
                          event.position.x >= bounds.getRight() - zone,
                          notes_[(size_t) index] };
            }
            return;
        }
        drag_ = {};
        setSelectedId (0);
        if (onNoteSelected)
            onNoteSelected (0);
    }

    /** Magnetic edge: when a moving note comes within `tol` seconds of another
        note's start or end, its START snaps onto that edge (or its END does,
        whichever is closer). Returns the corrected start. Kept public so a
        test can exercise the rule without simulating a mouse drag. */
    double snappedMoveStart (double start, double length, double tol,
                             int ignoreId) const
    {
        double bestDelta = 0.0;
        bool found = false;
        for (const auto& other : notes_)
        {
            if (other.id == ignoreId)
                continue;
            for (const double edge : { other.startSec,
                                       other.startSec + other.lengthSec })
            {
                // Two candidate alignments per edge: our start on it, or our
                // end on it. The closest one inside the tolerance wins, so a
                // user dragging either edge gets the same feel.
                for (const double delta : { edge - start,
                                            edge - (start + length) })
                    if (std::abs (delta) <= tol
                        && (! found || std::abs (delta) < std::abs (bestDelta)))
                    {
                        bestDelta = delta;
                        found = true;
                    }
            }
        }
        return found ? start + bestDelta : start;
    }

    double snappedEnd (double start, double end, double tol,
                       int ignoreId) const
    {
        double bestDelta = 0.0;
        bool found = false;
        for (const auto& other : notes_)
        {
            if (other.id == ignoreId)
                continue;
            for (const double edge : { other.startSec,
                                       other.startSec + other.lengthSec })
            {
                const double delta = edge - end;
                if (std::abs (delta) <= tol
                    && (! found || std::abs (delta) < std::abs (bestDelta)))
                {
                    bestDelta = delta;
                    found = true;
                }
            }
        }
        return found ? juce::jmax (start + 0.05, end + bestDelta) : end;
    }

    /** The resize edge must ANNOUNCE itself: a drag zone nobody can see is a
        feature nobody finds. */
    void mouseWheelMove (const juce::MouseEvent& event,
                         const juce::MouseWheelDetails& wheel) override
    {
        // The component IS the viewport now, so the wheel pans it here.
        if (std::abs (wheel.deltaX) > std::abs (wheel.deltaY)
            || event.mods.isShiftDown())
            setViewStart (viewStartSec_
                          - (double) wheel.deltaX * viewSpanSec() * 0.5);
        else
            setViewStart (viewStartSec_
                          - (double) wheel.deltaY * viewSpanSec() * 0.5);
    }

    void mouseMove (const juce::MouseEvent& event) override
    {
        if (readOnly_)
            return;
        const int index = noteIndexAt (event.getPosition());
        bool onEdge = false;
        if (index >= 0)
        {
            const auto bounds = noteBounds (notes_[(size_t) index].id);
            const int zone = juce::jlimit (3, 8, bounds.getWidth() / 3);
            onEdge = event.position.x >= bounds.getRight() - zone;
        }
        setMouseCursor (onEdge ? juce::MouseCursor::LeftRightResizeCursor
                               : juce::MouseCursor::CrosshairCursor);
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        setMouseCursor (juce::MouseCursor::CrosshairCursor);
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (drag_.id == 0 || ! event.mouseWasDraggedSinceMouseDown())
            return;
        auto& note = notes_[(size_t) drag_.index];
        if (drag_.id != note.id)
            return;

        const auto deltaX = event.position.x - drag_.start.x;
        const auto deltaY = event.position.y - drag_.start.y;
        // Magnetic edges, unless Shift asks for a free move. 6 px of pull is
        // felt as "it clicked into place" and is small enough to ignore.
        const auto grid0 = gridBounds();
        const double snapTol = (! event.mods.isShiftDown()
                                && grid0.getWidth() > 0)
            ? 6.0 * spanSeconds() / (double) grid0.getWidth() : 0.0;
        if (drag_.resizeEdge)
        {
            const double span = spanSeconds();
            const auto grid = gridBounds();
            const double deltaSec = grid.getWidth() > 0
                ? (double) deltaX / (double) grid.getWidth() * span : 0.0;
            note.lengthSec = juce::jlimit (
                0.05, juce::jmax (0.05, span - note.startSec),
                drag_.original.lengthSec + deltaSec);
            if (snapTol > 0.0)
                note.lengthSec = snappedEnd (note.startSec,
                                             note.startSec + note.lengthSec,
                                             snapTol, note.id) - note.startSec;
        }
        else
        {
            const auto grid = gridBounds();
            const int rows = highPitch_ - lowPitch_ + 1;
            const double span = spanSeconds();
            const double deltaSec = grid.getWidth() > 0
                ? (double) deltaX / (double) grid.getWidth() * span : 0.0;
            note.startSec = juce::jlimit (
                0.0, juce::jmax (0.0, span - note.lengthSec),
                drag_.original.startSec + deltaSec);
            if (snapTol > 0.0)
                note.startSec = juce::jlimit (
                    0.0, juce::jmax (0.0, span - note.lengthSec),
                    snappedMoveStart (note.startSec, note.lengthSec, snapTol,
                                      note.id));
            if (grid.getHeight() > 0 && rows > 0)
            {
                const int shift = juce::roundToInt (
                    -deltaY / ((double) grid.getHeight() / (double) rows));
                note.pitch = juce::jlimit (
                    lowPitch_, highPitch_, drag_.original.pitch + shift);
            }
        }
        repaint();
        if (onNoteChanged)
            onNoteChanged (note);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (drag_.id != 0 && onNoteChanged)
            onNoteChanged (notes_[(size_t) drag_.index]);
        drag_ = {};
    }

    void mouseDoubleClick (const juce::MouseEvent& event) override
    {
        if (readOnly_)
            return;
        int index = noteIndexAt (event.getPosition());
        if (index < 0)
        {
            Note note;
            note.id = nextNoteId();
            note.startSec = secondsAtX (event.getPosition().x);
            note.pitch = pitchAtY (event.getPosition().y);
            // A configured modifier creates a REST (the "Disabled" type)
            // straight away: typing a silence should not cost a second gesture
            // through the menu.
            if (restModifier_.isAnyModifierKeyDown()
                && event.mods.isAltDown() == restModifier_.isAltDown()
                && event.mods.isCtrlDown() == restModifier_.isCtrlDown()
                && event.mods.isShiftDown() == restModifier_.isShiftDown()
                && event.mods.isCommandDown() == restModifier_.isCommandDown())
                note.noteType = 1;
            note.lengthSec = juce::jmin (0.5,
                juce::jmax (0.05, spanSeconds() - note.startSec));
            notes_.push_back (note);
            index = (int) notes_.size() - 1;
            setSelectedId (note.id);
            if (onNoteAdded)
                onNoteAdded (note);
        }
        else
            setSelectedId (notes_[(size_t) index].id);

        editedIndex_ = index;
        editor_ = std::make_unique<juce::TextEditor>();
        editor_->setText (notes_[(size_t) index].syllable);
        editor_->setSelectAllWhenFocused (true);
        editor_->addListener (this);
        const auto bounds = noteBounds (selectedId_);
        editor_->setBounds (bounds.expanded (2));
        addAndMakeVisible (*editor_);
        editor_->grabKeyboardFocus();
    }

    void resized() override
    {
        backgroundDirty_ = true;
        if (editor_ != nullptr)
        {
            const auto bounds = noteBounds (selectedId_);
            editor_->setBounds (bounds.expanded (2));
        }
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        // The host may own these keys: its Settings page rebinds them, so the
        // component cannot decide by itself what "the pitch-up key" is.
        if (onKey != nullptr && onKey (key))
            return true;
        if (readOnly_ || selectedId_ == 0)
            return false;
        if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
        {
            const int id = selectedId_;
            notes_.erase (std::remove_if (notes_.begin(), notes_.end(),
                [id] (const Note& n) { return n.id == id; }), notes_.end());
            setSelectedId (0);
            if (onNoteRemoved)
                onNoteRemoved (id);
            repaint();
            return true;
        }
        if (key == juce::KeyPress ('T')
            || key == juce::KeyPress ('t'))
        {
            cycleSelectedNoteType();
            return true;
        }
        // Arrow keys nudge the SELECTED note: up/down for pitch (the gesture
        // this roll is used for), left/right in time. Shift makes the time
        // step ten times coarser so a note can be placed on a beat.
        auto* note = findMutable (selectedId_);
        if (note == nullptr)
            return false;
        const bool coarse = key.getModifiers().isShiftDown();
        bool moved = false;
        if (key == juce::KeyPress::upKey)
        {
            if (note->pitch < 127) { ++note->pitch; moved = true; }
        }
        else if (key == juce::KeyPress::downKey)
        {
            if (note->pitch > 0) { --note->pitch; moved = true; }
        }
        else if (key == juce::KeyPress::leftKey)
        {
            const double step = coarse ? 0.2 : 0.02;
            note->startSec = juce::jmax (0.0, note->startSec - step);
            moved = true;
        }
        else if (key == juce::KeyPress::rightKey)
        {
            const double step = coarse ? 0.2 : 0.02;
            note->startSec += step;
            moved = true;
        }
        if (! moved)
            return false;
        if (onNoteChanged)
            onNoteChanged (*note);
        repaint();
        return true;
    }

    // TextEditor::Listener - the inline syllable edit commits on Enter and
    // cancels on Escape. A focus loss also commits, so clicking away never
    // silently loses what the user just typed.
    void textEditorReturnKeyPressed (juce::TextEditor& editor) override
    {
        commitEditor (editor);
    }
    void textEditorFocusLost (juce::TextEditor& editor) override
    {
        commitEditor (editor);
    }
    void textEditorEscapeKeyPressed (juce::TextEditor& editor) override
    {
        if (editedIndex_ >= 0 && editedIndex_ < (int) notes_.size())
            editor.setText (notes_[(size_t) editedIndex_].syllable, false);
        closeEditor (editor);
    }

private:
    struct Drag
    {
        int id = 0;
        int index = -1;
        juce::Point<float> start;
        bool resizeEdge = false;
        Note original;
    };

    bool has (int id) const noexcept
    {
        return find (id) != nullptr;
    }

    const Note* find (int id) const noexcept
    {
        for (const auto& note : notes_)
            if (note.id == id)
                return &note;
        return nullptr;
    }

    Note* findMutable (int id) noexcept
    {
        for (auto& note : notes_)
            if (note.id == id)
                return &note;
        return nullptr;
    }

    void commitEditor (juce::TextEditor& editor)
    {
        if (editedIndex_ >= 0 && editedIndex_ < (int) notes_.size())
        {
            auto& note = notes_[(size_t) editedIndex_];
            const auto typed = editor.getText().trim();
            if (typed != note.syllable)
            {
                note.syllable = typed;
                if (onNoteChanged)
                    onNoteChanged (note);
            }
        }
        closeEditor (editor);
    }

    void closeEditor (juce::TextEditor& editor)
    {
        editor.removeListener (this);
        editor_ = nullptr;   // the inline editor is owned by this component
        editedIndex_ = -1;
        repaint();
    }

public:
    /** The note menu. Type names are the SINGER's words, not the upstream
        integers: a rest is "Disabled", a lyric is "Normal", and a slur is
        "Linked" (the same word carried onto this pitch). */
    /** Let the HOST interpret a key first: its Settings page owns the bindings. */
    std::function<bool (const juce::KeyPress&)> onKey;

    /** The modifier that turns a double-click into a REST. Host-owned: the
        gesture is a configurable binding, not a hard-coded Alt. */
    void setRestGestureModifier (juce::ModifierKeys keys) noexcept
    {
        restModifier_ = keys;
    }
    juce::ModifierKeys getRestGestureModifier() const noexcept
    {
        return restModifier_;
    }

    /** Nudge the selected note by semitones (used by the host's shortcuts). */
    bool nudgeSelectedPitch (int semitones)
    {
        if (readOnly_)
            return false;
        auto* note = findMutable (selectedId_);
        if (note == nullptr)
            return false;
        const int next = juce::jlimit (0, 127, note->pitch + semitones);
        if (next == note->pitch)
            return true;
        note->pitch = next;
        if (onNoteChanged)
            onNoteChanged (*note);
        repaint();
        return true;
    }

    /** Move the selected note in time (used by the host's shortcuts). */
    bool nudgeSelectedTime (double seconds)
    {
        if (readOnly_)
            return false;
        auto* note = findMutable (selectedId_);
        if (note == nullptr)
            return false;
        note->startSec = juce::jmax (0.0, note->startSec + seconds);
        if (onNoteChanged)
            onNoteChanged (*note);
        repaint();
        return true;
    }

    void showNoteMenu (const Note& note)
    {
        juce::PopupMenu menu;
        menu.addItem (1, "Edit");
        menu.addSeparator();
        // A CATEGORY (section header), not a submenu: the author asked for the
        // "Cleanup" shape of the gear menu, where the heading labels the rows
        // below it in the same popup.
        menu.addSectionHeader ("Type");
        menu.addItem (2, "Disabled", true, note.noteType == 1);
        menu.addItem (3, "Normal", true, note.noteType == 2);
        menu.addItem (4, "Linked (variation)", true, note.noteType == 3);
        menu.showMenuAsync (juce::PopupMenu::Options(),
                            [this, id = note.id] (int choice)
        {
            if (choice == 1) { beginEditFor (id); return; }
            if (choice >= 2 && choice <= 4)
                setNoteType (id, choice == 2 ? 1 : choice == 3 ? 2 : 3);
        });
    }

    /** Open the inline syllable editor on a note, the same editor a
        double-click opens. */
    void beginEditFor (int id)
    {
        if (readOnly_)
            return;
        int index = -1;
        for (size_t i = 0; i < notes_.size(); ++i)
            if (notes_[i].id == id)
                index = (int) i;
        if (index < 0)
            return;
        setSelectedId (id);
        editedIndex_ = index;
        editor_ = std::make_unique<juce::TextEditor>();
        editor_->setText (notes_[(size_t) index].syllable);
        editor_->setSelectAllWhenFocused (true);
        editor_->addListener (this);
        editor_->setBounds (noteBounds (id).expanded (2));
        addAndMakeVisible (*editor_);
        editor_->grabKeyboardFocus();
    }

    /** Flag one cell as "no valid value yet" without rebuilding the whole
        grid: the host resolves words continuously, and a full setNotes() would
        clear the selection and fight an in-progress drag. */
    void setNoteUnresolved (int id, bool unresolved)
    {
        auto* note = findMutable (id);
        if (note == nullptr || note->unresolved == unresolved)
            return;
        note->unresolved = unresolved;
        repaint (noteBounds (id).expanded (2));
    }

    /** Programmatic type change, so a host (and the smoke test) can apply the
        same decision the menu offers. */
    void setNoteType (int id, int type)
    {
        auto* note = findMutable (id);
        if (readOnly_ || note == nullptr)
            return;
        const int clamped = juce::jlimit (1, 3, type);
        if (note->noteType == clamped)
            return;
        note->noteType = clamped;
        if (onNoteChanged)
            onNoteChanged (*note);
        repaint();
    }

private:
    void drawNote (juce::Graphics& g, const Note& note) const
    {
        const auto bounds = noteBounds (note.id);
        if (bounds.isEmpty())
            return;
        const bool selected = note.id == selectedId_;
        const bool rest = note.noteType == 1;
        const bool slur = note.noteType == 3;
        // The note the playhead is ON: a small lift on the fill and a bright
        // outline, so following a playback with the eye needs no searching.
        const bool sounding = playheadSec_ >= note.startSec
                           && playheadSec_ < note.startSec + note.lengthSec;
        // A slur is the SAME syllable on a new pitch: amber so it reads as
        // "continues here", not as a new lyric and not as a rest.
        // `unresolved` is the host saying "this cell has no valid value yet"
        // (an unknown word, a missing phoneme). It outranks the other states
        // so a broken cell can never hide behind a slur or a selection.
        const auto fill = note.unresolved ? ebs::danger().withAlpha (0.55f)
                         : rest ? ebs::vizBg()
                         : slur ? ebs::warning().withAlpha (0.55f)
                         : (selected ? ebs::accent() : ebs::accentSoft());
        // Selection used to change the FILL of a normal note only, so a slur or
        // a disabled note gave no feedback at all. It is drawn as a ring on top
        // of every type instead, which cannot be confused with a state colour.
        const auto edge = note.unresolved ? ebs::danger()
                         : slur ? ebs::warning()
                         : ebs::accent();

        g.setColour (sounding ? fill.brighter (0.45f)
                              : (selected ? fill.brighter (0.25f) : fill));
        g.fillRect (bounds);
        g.setColour (edge);
        g.drawRect (bounds, 1);
        if (sounding)
        {
            g.setColour (ebs::danger());          // the playhead's own colour
            g.drawRect (bounds.reduced (1), 2);
        }
        if (selected && ! sounding)
        {
            g.setColour (ebs::text());
            g.drawRect (bounds.reduced (1), 2);
        }
        // A visible grip on the right edge: this is what makes "drag the edge
        // to make the note longer" discoverable at all.
        if (! rest && bounds.getWidth() > 8)
        {
            g.setColour (ebs::text().withAlpha (selected ? 0.85f : 0.45f));
            g.fillRect (bounds.getRight() - 3, bounds.getY() + 2,
                        2, juce::jmax (2, bounds.getHeight() - 4));
        }
        if (drag_.resizeEdge && selected)
        {
            g.setColour (ebs::text());
            g.drawVerticalLine (bounds.getRight() - 1,
                                bounds.getY(), bounds.getBottom());
        }

        g.setFont (ebs::fontHint());
        g.setColour (rest ? ebs::textDim() : ebs::text());
        g.drawFittedText (note.syllable, bounds, juce::Justification::centred, 1);
        if (! note.phoneme.isEmpty() && bounds.getHeight() >= 24)
        {
            g.setFont (ebs::fontHint().withHeight (
                juce::jmax (8.0f, ebs::fontHint().getHeight() - 2.0f)));
            g.setColour (ebs::textDim());
            g.drawFittedText (note.phoneme,
                              bounds.withTrimmedTop (bounds.getHeight() / 2),
                              juce::Justification::centred, 1);
        }
    }

    void drawStrip (juce::Graphics& g, juce::Rectangle<int> grid) const
    {
        const int y = grid.getY();
        const int h = juce::jmin (grid.getHeight(), stripHeight);
        g.setColour (ebs::vizBg());
        g.fillRect (grid.getX(), y, grid.getWidth(), h);
        g.setColour (ebs::grid());
        for (double s = 0.0; s <= spanSeconds(); s += 1.0)
            g.drawVerticalLine (xAtSeconds (s), y, y + h);

        for (const auto& note : notes_)
        {
            const auto bounds = noteBounds (note.id).withHeight (h);
            g.setColour (note.id == selectedId_ ? ebs::accent()
                                                : ebs::accentSoft());
            g.fillRect (bounds);
            g.setColour (note.id == selectedId_ ? ebs::text()
                                                : ebs::accent());
            g.drawRect (bounds, 1);
            g.setFont (ebs::fontHint());
            g.drawFittedText (note.syllable, bounds,
                              juce::Justification::centred, 1);
        }
        drawPlayhead (g, grid.withHeight (h));
    }

    void drawPlayhead (juce::Graphics& g, juce::Rectangle<int> grid) const
    {
        if (playheadSec_ < 0.0 || playheadSec_ < viewStartSec_
            || playheadSec_ > viewStartSec_ + viewSpanSec())
            return;
        // SUB-PIXEL. A whole-pixel line moves in 1-px steps, and at a typical
        // 50 px/s that is a step every 20 ms: the cursor visibly stutters even
        // though the clock is smooth. Drawn as a thin rectangle at a
        // fractional x, the motion is continuous.
        const auto gridF = grid.toFloat();
        const float x = gridF.getX()
                      + (float) ((playheadSec_ - viewStartSec_) / viewSpanSec())
                        * gridF.getWidth();
        const float tail = juce::jmin (18.0f, gridF.getWidth() * 0.02f);
        for (float t = tail; t > 0.0f; t -= 3.0f)
        {
            const float alpha = 0.18f * (1.0f - t / tail);
            g.setColour (ebs::danger().withAlpha (alpha));
            g.fillRect (juce::Rectangle<float> (x - t, gridF.getY(), 3.0f,
                                                gridF.getHeight()));
        }
        g.setColour (ebs::danger().withAlpha (0.85f));
        g.fillRect (juce::Rectangle<float> (x - 0.5f, gridF.getY(),
                                            1.4f, gridF.getHeight()));
    }

    std::vector<Note> notes_;
    double totalSec_ = 0.0;
    double playheadSec_ = -1.0;
    double viewStartSec_ = 0.0;
    double viewSpanSec_ = 0.0;     // 0 = the whole clip
    int paintCount_ = 0;
    int repaintRequests_ = 0;
    double paintMsTotal_ = 0.0;
    ScrollMetrics scrollMetrics_;
    juce::Image background_;      // static layer, blitted per frame
    bool backgroundDirty_ = true;
    int lowPitch_ = 48;
    int highPitch_ = 84;
    int selectedId_ = 0;
    juce::ModifierKeys restModifier_ { juce::ModifierKeys::altModifier };
    int editedIndex_ = -1;
    Mode mode_ = Mode::PianoRoll;
    bool readOnly_ = false;
    bool pianoVisible_ = true;
    int scaleRoot_ = 0;
    std::vector<int> scaleIntervals_;
    Drag drag_;
    std::unique_ptr<juce::TextEditor> editor_;
};

} // namespace ebs
