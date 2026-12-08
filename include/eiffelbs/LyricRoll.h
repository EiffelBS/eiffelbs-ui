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
    };

    enum class Mode { PianoRoll, SyllableStrip };

    LyricRoll()
    {
        setTooltip ("Click a note to select, drag to move it, drag its right"
                    " edge to resize, double-click to edit its syllable."
                    " Double-click empty space to add a note, Delete to remove."
                    " T cycles the selected note's type: lyric, slur, rest.");
        setMouseCursor (juce::MouseCursor::CrosshairCursor);
    }

    // ---- the host contract -------------------------------------------------

    void setNotes (const std::vector<Note>& notes)
    {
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
        totalSec_ = (std::isfinite (seconds) && seconds > 0.0) ? seconds : 0.0;
        repaint();
    }
    double getTotalSeconds() const noexcept { return spanSeconds(); }

    /** Semitone rows shown in PianoRoll mode. The default covers a singer's
        practical range; a host narrows it for a child voice. */
    void setPitchRange (int low, int high) noexcept
    {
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

    /** An optional playhead, driven by the host's transport. No timer here. */
    void setPlayheadSec (double seconds) noexcept
    {
        playheadSec_ = (std::isfinite (seconds) && seconds >= 0.0)
                           ? seconds : -1.0;
        repaint();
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
    static constexpr int rulerHeight = 18;
    static constexpr int stripHeight = 34;

    juce::Rectangle<int> gridBounds() const noexcept
    {
        if (mode_ == Mode::SyllableStrip)
            return getLocalBounds().withTrimmedTop (rulerHeight / 2);
        return getLocalBounds().withTrimmedLeft (gutterWidth)
                              .withTrimmedTop (rulerHeight);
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
        return juce::jlimit (0.0, spanSeconds(),
                             (double) (x - grid.getX())
                             / (double) grid.getWidth() * spanSeconds());
    }

    int xAtSeconds (double seconds) const noexcept
    {
        const auto grid = gridBounds();
        if (grid.getWidth() <= 0 || spanSeconds() <= 0.0)
            return grid.getX();
        return grid.getX() + juce::roundToInt (
            juce::jlimit (0.0, 1.0, seconds / spanSeconds())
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

    void paint (juce::Graphics& g) override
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

        // Pitch rows, with a stronger line on C so a singer can find the note
        // without a separate key-signature concept in this component.
        const int rows = highPitch_ - lowPitch_ + 1;
        const double rowH = rows > 0 ? (double) grid.getHeight() / (double) rows : 1.0;
        drawPianoKeys (g, grid, rowH);
        g.setColour (ebs::grid());
        for (int pitch = lowPitch_; pitch <= highPitch_; ++pitch)
        {
            const int y = yAtPitch (pitch) + (int) rowH;
            g.drawHorizontalLine (y, grid.getX(), grid.getRight());
        }
        g.setColour (ebs::scaleLine());
        for (int pitch = lowPitch_; pitch <= highPitch_; ++pitch)
            if (pitch % 12 == 0)
                g.drawHorizontalLine (yAtPitch (pitch) + (int) rowH,
                                      grid.getX(), grid.getRight());

        // Time ruler and gutter labels. Both are dim: the notes are the
        // subject, the scale is only there to read them.
        g.setFont (ebs::fontHint());
        g.setColour (ebs::textDim());
        const int step = juce::jmax (1, (int) std::ceil (spanSeconds() / 8.0));
        for (int s = 0; s <= (int) std::ceil (spanSeconds()); s += step)
        {
            const int x = xAtSeconds ((double) s);
            g.drawVerticalLine (x, 0, grid.getY());
            g.drawText (juce::String (s) + "s", x + 2, 1,
                        juce::jmax (12, gutterWidth), rulerHeight - 2,
                        juce::Justification::left);
        }
        for (const auto& note : notes_)
            drawNote (g, note);

        drawPlayhead (g, grid);
    }

    // ---- component overrides ----------------------------------------------

    void mouseDown (const juce::MouseEvent& event) override
    {
        const int index = noteIndexAt (event.getPosition());
        if (index >= 0)
        {
            setSelectedId (notes_[(size_t) index].id);
            if (onNoteSelected)
                onNoteSelected (selectedId_);
            if (! readOnly_)
            {
                const auto bounds = noteBounds (selectedId_);
                drag_ = { selectedId_, index,
                          event.position,
                          event.position.x >= bounds.getRight() - 5,
                          notes_[(size_t) index] };
            }
            return;
        }
        drag_ = {};
        setSelectedId (0);
        if (onNoteSelected)
            onNoteSelected (0);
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
        if (drag_.resizeEdge)
        {
            const double span = spanSeconds();
            const auto grid = gridBounds();
            const double deltaSec = grid.getWidth() > 0
                ? (double) deltaX / (double) grid.getWidth() * span : 0.0;
            note.lengthSec = juce::jlimit (
                0.05, juce::jmax (0.05, span - note.startSec),
                drag_.original.lengthSec + deltaSec);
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
        if (editor_ != nullptr)
        {
            const auto bounds = noteBounds (selectedId_);
            editor_->setBounds (bounds.expanded (2));
        }
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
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
        return false;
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

    /** Vertical piano gutter. The geometry is the one OpenVoxTuner's
        PianoKeyboard uses: white keys share the space between neighbouring
        white-key centres, black keys are shorter rounded shapes centred on
        the boundary, drawn on top with a shadow. Fixed viz colours keep the
        keys identical in both app themes. */
    void drawPianoKeys (juce::Graphics& g, const juce::Rectangle<int>& grid,
                        double rowH) const
    {
        const juce::Colour whiteKey (0xffffffff);
        const juce::Colour blackKey (0xff1a1a1a);
        const juce::Colour border (0xff333333);
        const juce::Colour text (0xff000000);
        static const char* names[12] = {
            "C", "C#", "D", "D#", "E", "F",
            "F#", "G", "G#", "A", "A#", "B" };
        const auto isBlack = [] (int pitch)
        {
            const int pc = ((pitch % 12) + 12) % 12;
            return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
        };
        const float whiteW = (float) gutterWidth;
        const float blackW = whiteW * 0.65f;
        const float top = (float) grid.getY();
        const float bottom = (float) grid.getBottom();

        juce::Array<int> whites;
        juce::Array<float> centres;
        for (int pitch = highPitch_; pitch >= lowPitch_; --pitch)
            if (! isBlack (pitch))
            {
                whites.add (pitch);
                centres.add ((float) (yAtPitch (pitch) + rowH * 0.5));
            }
        juce::Array<juce::Rectangle<float>> whiteRects;
        juce::HashMap<int, int> whiteIndex;
        for (int i = 0; i < whites.size(); ++i)
        {
            const float mid = centres.getUnchecked (i);
            const float y0 = i == 0 ? top
                : 0.5f * (centres.getUnchecked (i - 1) + mid);
            const float y1 = i == whites.size() - 1 ? bottom
                : 0.5f * (mid + centres.getUnchecked (i + 1));
            const juce::Rectangle<float> rect (
                0.0f, y0, whiteW, juce::jmax (1.0f, y1 - y0));
            whiteIndex.set (whites.getUnchecked (i), i);
            whiteRects.add (rect);
            g.setColour (whiteKey);
            g.fillRect (rect);
            g.setColour (border);
            g.drawRect (rect, 1.0f);
            if (rect.getHeight() >= 20.0f)
            {
                const int pitch = whites.getUnchecked (i);
                const int pc = ((pitch % 12) + 12) % 12;
                const juce::String label = pc == 0
                    ? juce::String (names[pc]) + " " + juce::String (pitch / 12 - 1)
                    : juce::String (names[pc]);
                g.setColour (text.withAlpha (0.8f));
                g.setFont (ebs::fontHint());
                g.drawText (label,
                    1.0f, rect.getY() + rect.getHeight() * 0.5f - 7.0f,
                    whiteW - 8.0f, 14.0f, juce::Justification::centredRight);
            }
        }

        for (int pitch = highPitch_; pitch >= lowPitch_; --pitch)
        {
            if (! isBlack (pitch)) continue;
            int above = pitch + 1;
            while (above <= highPitch_ && isBlack (above)) ++above;
            int below = pitch - 1;
            while (below >= lowPitch_ && isBlack (below)) --below;
            if (! whiteIndex.contains (above) || ! whiteIndex.contains (below))
                continue;
            const auto& upper = whiteRects.getUnchecked (whiteIndex[above]);
            const auto& lower = whiteRects.getUnchecked (whiteIndex[below]);
            float keyH = juce::jmin (upper.getHeight(), lower.getHeight()) * 0.65f;
            keyH = juce::jmax (2.0f, keyH);
            float keyTop = lower.getY() - keyH * 0.5f;
            keyTop = juce::jlimit (top, bottom - keyH, keyTop);
            const juce::Rectangle<float> rect (0.0f, keyTop, blackW, keyH);
            g.setColour (juce::Colours::black.withAlpha (0.6f));
            g.fillRect (rect.translated (2.0f, 2.0f));
            juce::ColourGradient grad (blackKey.brighter (0.2f), 0.0f, keyTop,
                                       blackKey.darker (0.3f), blackW, keyTop,
                                       false);
            g.setGradientFill (grad);
            g.fillRoundedRectangle (rect, 2.0f);
            g.setColour (border.darker());
            g.drawRoundedRectangle (rect, 2.0f, 1.0f);
        }
    }

    void drawNote (juce::Graphics& g, const Note& note) const
    {
        const auto bounds = noteBounds (note.id);
        if (bounds.isEmpty())
            return;
        const bool selected = note.id == selectedId_;
        const bool rest = note.noteType == 1;
        const bool slur = note.noteType == 3;
        // A slur is the SAME syllable on a new pitch: amber so it reads as
        // "continues here", not as a new lyric and not as a rest.
        const auto fill = rest ? ebs::vizBg()
                         : slur ? ebs::warning().withAlpha (0.55f)
                         : (selected ? ebs::accent() : ebs::accentSoft());
        const auto edge = slur ? ebs::warning()
                         : (selected ? ebs::text() : ebs::accent());

        g.setColour (fill);
        g.fillRect (bounds);
        g.setColour (edge);
        g.drawRect (bounds, 1);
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
        if (playheadSec_ < 0.0 || playheadSec_ > spanSeconds())
            return;
        const int x = xAtSeconds (playheadSec_);
        g.setColour (ebs::danger().withAlpha (0.8f));
        g.drawVerticalLine (x, grid.getY(), grid.getBottom());
    }

    std::vector<Note> notes_;
    double totalSec_ = 0.0;
    double playheadSec_ = -1.0;
    int lowPitch_ = 48;
    int highPitch_ = 84;
    int selectedId_ = 0;
    int editedIndex_ = -1;
    Mode mode_ = Mode::PianoRoll;
    bool readOnly_ = false;
    Drag drag_;
    std::unique_ptr<juce::TextEditor> editor_;
};

} // namespace ebs
