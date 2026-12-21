// StatusBar.h
// eiffelbs-ui - global bottom status bar + floating log window.
//
// Copyright (C) 2026 EiffelBS. Licensed under AGPLv3.
// Adapted from an in-house status bar (original copyright
// (C) 2026 EiffelBS).
//
// GLOBAL bottom status bar (~24 px, full width, OUTSIDE every frame):
// shows the LAST log line (left-truncated, dim) plus a discreet line
// counter. Clicking it opens a small NON-BLOCKING resizable floating
// "Log" window with the full history (read-only TextEditor), using the
// single-live-instance doctrine: self-delete on close paths, no modal
// state.
//
// Thread safety: logLine() can be called from ANY thread - it hops to the
// message thread through MessageManager::callAsync before touching state.
//
// ACTIVITY SLOTS (v0.5.0 concept, consumer request 2026-08-27): textual
// progress ("Generating... 12 s elapsed") relied on a fragile replace-
// by-prefix heuristic. Structured signals replace it: beginActivity()
// claims a slot rendered as [spinner + label + elapsed s][bar slot], and
// setQueue() renders the processing-queue position as a small "done/total"
// bar. Log lines then carry EVENTS only; progress lives in the slots.
//
// LOG WINDOW (v0.12.7) - APPEND-ONLY, ALIVE, TRUNCATION VISIBLE. Three
// defects made the app's only text diagnostic surface untrustworthy:
//
// 1. APPEND-ONLY. logLine() used to REPLACE a recent entry whose text
//    before its first digit matched the new line. That heuristic only ever
//    served the elapsed-seconds heartbeat, and it was never removed when the
//    activity slots took the heartbeat over - so it stayed live with nothing
//    left to feed it, silently overwriting unrelated lines a dozen entries
//    up ("Import: converted 4 stems" then "Import: error: unreadable audio":
//    the success line vanished, because both share the prefix "Import: ").
//    A log that eats lines is worse than a short log; the heuristic is gone.
// 2. ALIVE. logLine() never touched the OPEN window (it ended on repaint of
//    the bar), and refreshLogText() only ran from showLogWindow(): the window
//    showed a FROZEN SNAPSHOT until the user clicked the bar again. Lines are
//    now appended into the live window, coalesced onto the message thread.
// 3. VISIBLE TRUNCATION. The cap was 500 with the loss counted but never
//    shown (counterColourId is deliberately "reserved (counter removed)" -
//    the bar carries no counter any more, so the window is where the loss
//    must be announced). The cap is configurable (default 5000) and the
//    window states how many earlier lines it no longer holds.
//
// SCROLL POLICY: the view follows the newest line ONLY while it was already
// showing it. Scrolling up to read keeps the reading position - through new
// arrivals AND through the renumbering a front-drop causes.
//
// WINDOW BUTTONS: juce::DialogWindow's constructor hard-wires its base
// DocumentWindow to closeButton, and DocumentWindow only advertises
// minimise/maximise when those bits are requested. setUsingNativeTitleBar
// gives the native frame but does NOT ask for the buttons: without
// setTitleBarButtonsRequired the log window is born with an X and nothing
// else. Every other window of the app makes that call; this one did not.
//
// COMPONENT CHOICE: the window's content is an ebs::LogView built on
// juce::CodeEditorComponent, not a juce::TextEditor. TextEditor has no
// incremental insert (every update is a full setText(), quadratic over a long
// history) and exposes no scroll position, so "is the reader still at the
// bottom?" could only be guessed from the caret. CodeEditorComponent edits a
// juce::CodeDocument in place, reports the visible line range, keeps
// selection + Ctrl+C, and lays out only the lines on screen.
//
// INDETERMINATE SEGMENTS (v0.12.5): the bar slot is always reserved, so a
// task that cannot measure itself (no ratio fed) gets an ebs::BusyIndicator
// strip there instead of a bare "[Ns]". With two live claims - a generation
// that reports a percentage next to a job that does not - the bar shows
// which one is actually running instead of leaving a single shared spinner
// to speak for both.
//
// MULTIPLE CONCURRENT CLAIMS (v0.7.0, consumer report 2026-08-30): a long
// task (TTS generation) used to lose its indication the moment another
// task claimed the single slot - the new claim SUPERSEDED the old one and
// its finish() cleared the bar while the first task was still running.
// Claims are now independent: each beginActivity() adds a segment
// ([Ns][ratio bar?]), the spinner ensemble stays up while ANY claim is
// live, and a finish()/destruction removes ONLY its own segment. There is
// deliberately NO supersede anymore: ownership is plain RAII per token,
// same doctrine as the queue slot.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
// The Log window's content is a juce::CodeEditorComponent over a
// juce::CodeDocument (see the LOG WINDOW note): only a CodeDocument can be
// appended to in place, and only CodeEditorComponent reports the visible
// line range the scroll policy needs.
//
// The MODULE header, not the two sub-headers: juce_CodeDocument.h and
// juce_CodeEditorComponent.h carry no include guard of their own (they are
// only ever reached through juce_gui_extra.h), so including them directly
// redefines both classes in any TU that also pulls the module in.
#include <juce_gui_extra/juce_gui_extra.h>
#include <array>
#include <cmath>
#include <limits>
#include <utility>
#include <atomic>
#include <deque>
#include <map>
#include <memory>
#include <vector>

#include "eiffelbs/Theme.h"
#include "eiffelbs/Fonts.h"
#include "eiffelbs/LookAndFeel.h"   // resolved(): theme-level colour hook
#include "eiffelbs/TextSanitize.h"  // sanitizeForShaping(): C0/C1 guard
#include "eiffelbs/BusyIndicator.h" // per-claim strip (no progress to show)

namespace ebs
{

class StatusBar;

/** Floating full-history window (single instance, self-deleting). */
class LogWindow : public juce::DialogWindow
{
public:
    LogWindow() : juce::DialogWindow ("Log", bgDark(),
                                      /*escapeCloses*/ true)
    {
        // OS-native title bar, consistent with the rest of the app
        // (SettingsWindow/ModelsManagementWindow and the editor hook set
        // setUsingNativeTitleBar(true)); the JUCE-drawn bar was the odd
        // one out (macOS port wave, 2026-09-14).
        setUsingNativeTitleBar (true);
        // v0.12.7: juce::DialogWindow's constructor passes
        // DocumentWindow::closeButton - and NOTHING else - to the base
        // DocumentWindow, and DocumentWindow::getDesktopWindowStyleFlags()
        // only adds the minimise/maximise bits when they are REQUIRED. The
        // native frame above gives the window its title bar but never asks
        // for the buttons, so this window was born with an X and nothing
        // else. Requesting allButtons is the one line every other window of
        // the app already makes.
        setTitleBarButtonsRequired (juce::DocumentWindow::allButtons, true);
        // NB: DialogWindow has NO resizable ctor arg (that 4th bool is
        // addToDesktop) - resizability is enabled in showLogWindow().
    }

    ~LogWindow() override
    {
        if (liveWindow == this)
            liveWindow = nullptr;
    }

    void closeButtonPressed() override
    {
        juce::MessageManager::callAsync (
            [safe = juce::Component::SafePointer<LogWindow> (this)] () mutable
            {
                if (safe != nullptr)
                    safe.deleteAndZero();
            });
    }

    static LogWindow* liveWindow;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LogWindow)
};

inline LogWindow* LogWindow::liveWindow = nullptr;

/** The Log window's read-only text surface.

    A WRAPPING, line-oriented view with a real SELECTION. Long lines are
    folded at the window width, so the log never grows a horizontal
    scrollbar: a reader can always see the START of every line, which a
    horizontally-scrolled code grid takes away at exactly the moment a long
    engine error matters.

    Why not the obvious components:
      - juce::CodeEditorComponent (this view's predecessor) never wraps and
        scrolls in both directions by design - it is a code grid;
      - juce::TextEditor wraps and can be read-only, but it keeps a CARET and
        exposes no line-scrolling (the tail-follow / "keep the reader's line"
        policy below needs one).

    Selection is over DISPLAY rows, because that is what is on screen: drag to
    select, double-click for the logical line, Ctrl+C (or the right-click
    menu) to copy. A wrapped line copies back WITHOUT the fold, so a copied
    paragraph is the paragraph the engine printed, not one line per row.

    Line indices here are DISPLAY rows: a wrapped line occupies several of
    them. That is what the scroll anchoring counts, and why the policy below
    still holds when the window is narrow enough to wrap everything. */
class LogText : public juce::Component,
                private juce::ScrollBar::Listener
{
public:
    LogText()
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        scrollBar.setRangeLimits (0.0, 1.0);
        scrollBar.setCurrentRange (0.0, 1.0);
        scrollBar.setAutoHide (false);
        scrollBar.addListener (this);
        addAndMakeVisible (scrollBar);
    }

    ~LogText() override { scrollBar.removeListener (this); }

    /** Log text is read at a glance, not studied: 12.5 px keeps a full
        window of lines readable without the oversized body type the code
        grid used to draw (13 px monospace at 100 % looked like a heading). */
    static constexpr float kFontHeight = 12.5f;

    juce::Font font() const { return createFont (kFontHeight); }

    // --- content ---------------------------------------------------------
    void setLines (const std::vector<juce::String>& lines)
    {
        logical = lines;
        clearSelection();
        rewrapAll();
        setFirstRow (0);
    }

    void appendLines (const std::vector<juce::String>& lines)
    {
        if (lines.empty())
            return;
        for (const auto& l : lines)
        {
            logical.push_back (l);
            wrapOne (l, (int) logical.size() - 1);
        }
        updateScrollBar();
        repaint();
    }

    /** Drop the `n` OLDEST logical lines (the history cap). Display rows go
        with them, so the caller's "slide up by n" arithmetic stays true. A
        selection cannot survive a renumbering, so it is dropped. */
    void dropFromFront (int n)
    {
        if (n <= 0)
            return;
        n = juce::jmin (n, (int) logical.size());
        logical.erase (logical.begin(), logical.begin() + n);
        clearSelection();
        rewrapAll();
    }

    juce::String getAllText() const
    {
        juce::String out;
        for (const auto& l : logical)
            out << l << "\n";
        return out;
    }

    int logicalLineCount() const { return (int) logical.size(); }

    // --- selection -------------------------------------------------------
    bool hasSelection() const
    {
        if (! anchor.isValid() || ! cursor.isValid())
            return false;
        return anchor.row != cursor.row || anchor.ch != cursor.ch;
    }

    /** The selected text. Rows that belong to the SAME logical line are
        joined without a newline, so a wrapped paragraph copies whole. */
    juce::String getSelectedText() const
    {
        if (! hasSelection())
            return {};
        const auto [a, b] = ordered();
        juce::String out;
        for (int r = a.row; r <= b.row && r < (int) rows.size(); ++r)
        {
            int from = 0, to = 0;
            selectionSpan (r, from, to);
            out << rows[(size_t) r].substring (from, to);
            if (r < b.row && r + 1 < (int) rowLogical.size()
                && rowLogical[(size_t) (r + 1)] != rowLogical[(size_t) r])
                out << "\n";
        }
        return out;
    }

    void clearSelection()
    {
        anchor = {};
        cursor = {};
        repaint();
    }

    /** Test hook: select from one display position to another. */
    void selectForTest (int rowA, int chA, int rowB, int chB)
    {
        anchor = { rowA, chA };
        cursor = { rowB, chB };
        repaint();
    }

    // --- scrolling (the surface LogView drives) --------------------------
    int  getFirstLineOnScreen() const { return firstRow; }
    int  getNumLinesOnScreen() const  { return visibleRows(); }
    int  getNumLines() const          { return (int) rows.size(); }

    void scrollToLine (int row) { setFirstRow (row); }
    /** Kept for the caller's vocabulary: this view has no caret, so "to the
        end" IS "the last row is on screen". */
    void moveCaretToEnd (bool) { setFirstRow (getNumLines()); }
    void scrollToKeepCaretOnScreen() { setFirstRow (getNumLines()); }
    bool isHighlightActive() const { return hasSelection(); }

    // --- painting / input ------------------------------------------------
    void paint (juce::Graphics& g) override
    {
        g.fillAll (bgDark());
        const int rh = rowHeight();
        if (rh <= 0)
            return;
        g.setFont (font());
        int y = 0;
        for (int i = firstRow; i < (int) rows.size() && y < getHeight();
             ++i, y += rh)
        {
            const auto& rowText = rows[(size_t) i];
            int from = 0, to = 0;
            if (hasSelection() && selectionSpan (i, from, to) && to > from)
            {
                const auto pre = juce::GlyphArrangement::getStringWidth (font(),
                    rowText.substring (0, from));
                const auto sel = juce::GlyphArrangement::getStringWidth (font(),
                    rowText.substring (from, to));
                g.setColour (accentSoft().withAlpha (0.35f));
                g.fillRect (juce::Rectangle<float> (
                    (float) textLeft() + pre, (float) y,
                    juce::jmax (2.0f, sel), (float) rh));
            }
            g.setColour (text());
            g.drawText (rowText, textLeft(), y, textWidth(), rh,
                        juce::Justification::centredLeft, false);
        }
    }

    void resized() override
    {
        scrollBar.setBounds (getWidth() - kScrollWidth, 0, kScrollWidth,
                             getHeight());
        // A narrower window folds MORE rows, so the anchor is remembered as a
        // row and restored after the rewrap: resizing must not throw the
        // reader back to the top of a long log.
        const int was = firstRow;
        clearSelection();          // row indices just changed meaning
        rewrapAll();
        setFirstRow (was);
    }

    void mouseWheelMove (const juce::MouseEvent&,
                         const juce::MouseWheelDetails& d) override
    {
        setFirstRow (firstRow - juce::roundToInt (d.deltaY * 6.0f));
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            showMenu (e.getScreenPosition());
            return;
        }
        grabKeyboardFocus();
        anchor = hitTest (e.position);
        cursor = anchor;
        dragging = true;
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragging)
            return;
        cursor = hitTest (e.position);
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override { dragging = false; }

    /** Double-click selects the whole LOGICAL line - the fold rows of one
        wrapped line are one line to the reader, so they must be one line to
        the selection too. */
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        const auto p = hitTest (e.position);
        if (! p.isValid() || p.row >= (int) rowLogical.size())
            return;
        const int lg = rowLogical[(size_t) p.row];
        int first = p.row, last = p.row;
        while (first > 0 && rowLogical[(size_t) (first - 1)] == lg)
            --first;
        while (last + 1 < (int) rowLogical.size()
               && rowLogical[(size_t) (last + 1)] == lg)
            ++last;
        anchor = { first, 0 };
        cursor = { last, rows[(size_t) last].length() };
        repaint();
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        // KEY CODE, not the text character: with Ctrl held the character is
        // not 'c' (it is 0 or a control code), which is why Ctrl+C did
        // nothing and only the context menu copied.
        if (key.getModifiers().isCommandDown()
            && (key.getKeyCode() == 'C' || key.getKeyCode() == 'c'))
        {
            copySelection();
            return true;
        }
        if (key.getKeyCode() == juce::KeyPress::escapeKey)
        {
            clearSelection();
            return true;
        }
        if (key.getModifiers().isCommandDown()
            && (key.getKeyCode() == 'A' || key.getKeyCode() == 'a'))
        {
            anchor = { 0, 0 };
            if (! rows.empty())
                cursor = { (int) rows.size() - 1,
                           rows.back().length() };
            repaint();
            return true;
        }
        return false;
    }

private:
    struct Pos
    {
        int row = -1;
        int ch  = 0;
        bool isValid() const { return row >= 0; }
    };

    static constexpr int kScrollWidth = 12;

    std::pair<Pos, Pos> ordered() const
    {
        auto a = anchor, b = cursor;
        if (b.row < a.row || (b.row == a.row && b.ch < a.ch))
            std::swap (a, b);
        return { a, b };
    }

    /** The character span this row contributes to the selection. */
    bool selectionSpan (int row, int& from, int& to) const
    {
        if (! hasSelection())
            return false;
        const auto [a, b] = ordered();
        if (row < a.row || row > b.row)
            return false;
        const int len = rows[(size_t) row].length();
        from = juce::jlimit (0, len, row == a.row ? a.ch : 0);
        to   = juce::jlimit (0, len, row == b.row ? b.ch : len);
        return true;
    }

    Pos hitTest (juce::Point<float> p) const
    {
        if (rows.empty())
            return {};
        const int rh = rowHeight();
        int row = firstRow + (int) std::floor (p.y / (float) rh);
        row = juce::jlimit (0, (int) rows.size() - 1, row);
        const auto& rowText = rows[(size_t) row];
        const auto f = font();
        int best = 0;
        int bestD = std::numeric_limits<int>::max();
        int w = 0;
        for (int i = 0; i <= rowText.length(); ++i)
        {
            const int d = std::abs (textLeft() + w - juce::roundToInt (p.x));
            if (d < bestD)
            {
                bestD = d;
                best  = i;
            }
            if (i < rowText.length())
                w += juce::roundToInt (
                    juce::GlyphArrangement::getStringWidth (f, rowText.substring (i, i + 1)));
        }
        return { row, best };
    }

    void copySelection()
    {
        const auto text = getSelectedText();
        if (text.isNotEmpty())
            juce::SystemClipboard::copyTextToClipboard (text);
    }

    /** The menu is a DESKTOP popup placed AT THE POINTER.

        Anchoring it on the component (`withTargetComponent`) made JUCE parent
        it inside the Log window, where it opened BEHIND the text it was meant
        to act on. A screen-area target creates a separate popup window, which
        is both the correct z-order and the place the reader is looking. */
    void showMenu (juce::Point<int> screenPos)
    {
        juce::PopupMenu menu;
        menu.addItem (1, "Copy", hasSelection());
        menu.addItem (2, "Copy all");
        menu.showMenuAsync (juce::PopupMenu::Options()
                                .withTargetScreenArea (
                                    juce::Rectangle<int> (screenPos.x, screenPos.y,
                                                          1, 1)),
            [safe = juce::Component::SafePointer<LogText> (this)] (int choice)
            {
                if (safe == nullptr)
                    return;
                if (choice == 1)
                    safe->copySelection();
                else if (choice == 2)
                    juce::SystemClipboard::copyTextToClipboard (safe->getAllText());
            });
    }

    int rowHeight() const
    {
        return juce::jmax (10, juce::roundToInt (font().getHeight()) + 3);
    }
    int textLeft() const   { return 8; }
    int textWidth() const
    {
        return juce::jmax (60, getWidth() - kScrollWidth - 2 * textLeft());
    }
    int visibleRows() const
    {
        return juce::jmax (1, getHeight() / rowHeight());
    }

    void setFirstRow (int row)
    {
        const int last = juce::jmax (0, getNumLines() - 1);
        firstRow = juce::jlimit (0, last, row);
        updateScrollBar();
        repaint();
    }

    void updateScrollBar()
    {
        const auto total = (double) juce::jmax (1, getNumLines());
        scrollBar.setRangeLimits (0.0, total);
        scrollBar.setCurrentRange ((double) firstRow,
                                   (double) juce::jmin (visibleRows(),
                                                        getNumLines()),
                                   juce::dontSendNotification);
    }

    void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override
    {
        const int row = (int) std::floor (newRangeStart);
        if (row != firstRow)
        {
            firstRow = juce::jmax (0, row);
            repaint();
        }
    }

    void rewrapAll()
    {
        rows.clear();
        rowLogical.clear();
        for (int i = 0; i < (int) logical.size(); ++i)
            wrapOne (logical[(size_t) i], i);
        updateScrollBar();
        repaint();
    }

    /** Fold ONE logical line into display rows at the current width.

        Fast path first: a line that already fits is one row and costs a
        single measurement - which is the overwhelming majority of log lines,
        so the fold never becomes a per-paint cost. Only an over-long line is
        walked character by character, breaking at the last space seen (and
        hard-splitting a word wider than the view). */
    void wrapOne (const juce::String& line, int logicalIndex)
    {
        auto push = [this, logicalIndex] (const juce::String& row)
        {
            rows.push_back (row);
            rowLogical.push_back (logicalIndex);
        };

        if (line.isEmpty())
        {
            push ({});
            return;
        }
        const auto f = font();
        const int maxW = textWidth();
        if (juce::roundToInt (juce::GlyphArrangement::getStringWidth (f, line)) <= maxW)
        {
            push (line);
            return;
        }
        juce::String current;
        int lastSpace = -1;
        int w = 0;
        for (int i = 0; i < line.length(); ++i)
        {
            const auto ch = line[i];
            const juce::String one = juce::String::charToString (ch);
            current += one;
            w += juce::roundToInt (juce::GlyphArrangement::getStringWidth (f, one));
            if (ch == ' ')
                lastSpace = current.length() - 1;
            if (current.length() > 1 && w > maxW)
            {
                if (lastSpace > 0)
                {
                    push (current.substring (0, lastSpace));
                    current = current.substring (lastSpace + 1);
                }
                else
                {
                    push (current.dropLastCharacters (1));
                    current = current.getLastCharacters (1);
                }
                lastSpace = -1;
                w = juce::roundToInt (juce::GlyphArrangement::getStringWidth (f, current));
            }
        }
        push (current);
    }

    std::vector<juce::String> logical;   // the history, one entry per log line
    std::vector<juce::String> rows;      // the same text, folded for this width
    std::vector<int>          rowLogical;  // row -> its logical line
    Pos anchor, cursor;
    bool dragging = false;
    int firstRow = 0;
    juce::ScrollBar scrollBar { false };  // vertical only: the view wraps
};

/** Content of the Log window: a truncation notice above a read-only view of
    the live history. Public (not nested) so the smoke test can exercise the
    append / drop / scroll policy with no desktop window at all.

    Incremental on BOTH ends: a full rebuild per update would be quadratic
    over a long session, and the whole point of raising the history cap is to
    make long sessions readable. */
class LogView : public juce::Component
{
public:
    LogView()
    {
        notice.setFont (createFont (11.0f));
        notice.setColour (juce::Label::textColourId, textDim());
        notice.setJustificationType (juce::Justification::centredLeft);
        notice.setInterceptsMouseClicks (false, false);
        notice.setVisible (false);
        addAndMakeVisible (notice);
        addAndMakeVisible (editor);
    }

    /** Announce how much of the history this window can no longer show ("" =
        nothing dropped). A hidden limit is worse than a visible one. */
    void setNotice (const juce::String& text)
    {
        if (notice.getText() == text)
            return;
        notice.setText (text, juce::dontSendNotification);
        notice.setVisible (text.isNotEmpty());
        resized();
    }

    /** Rebuild from scratch: first open, or an explicit "show me the log"
        while the window was already up - which lands on the newest line, the
        behaviour a click on the bar has always had. */
    void reset (const std::vector<juce::String>& lines)
    {
        editor.setLines (lines);
        showTail();
    }

    /** ONE live update: the `droppedFromFront` oldest lines that fell off the
        history cap, then the `lines` just logged.

        Scroll policy: the tail is followed ONLY when the view was already
        showing it. A reader who scrolled up keeps the line they were on -
        through new arrivals, and through the renumbering a front-drop causes
        (the view scrolls with the content, so the SAME text stays under
        their eyes). */
    void sync (const std::vector<juce::String>& lines, int droppedFromFront)
    {
        const auto follow       = isShowingTail();
        const auto wasFirstLine = editor.getFirstLineOnScreen();

        if (droppedFromFront > 0)
        {
            editor.dropFromFront (droppedFromFront);
            // Dropping from the front slides every remaining line UP by
            // `droppedFromFront`: scrolling by the same amount keeps the
            // SAME text at the top of the view (and clamps to the start when
            // the reader was inside the range that just went away).
            if (! follow)
                editor.scrollToLine (juce::jmax (0, wasFirstLine - droppedFromFront));
        }

        editor.appendLines (lines);

        if (follow)
            showTail();
    }

    /** True when the newest line is the last one on screen. */
    bool isShowingTail() const
    {
        const auto numLines = editor.getNumLines();
        return numLines <= 1
            || editor.getFirstLineOnScreen() + editor.getNumLinesOnScreen()
                   >= numLines - 1;
    }

    /** Park the view on the newest line. */
    void showTail() { editor.moveCaretToEnd (false); }

    // --- inspection (smoke test, and consumers embedding the view) -------
    juce::String getLogText() const            { return editor.getAllText(); }
    int         getLogLineCount() const        { return editor.logicalLineCount(); }
    LogText&       getEditor()                 { return editor; }
    const LogText& getEditor() const           { return editor; }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (bgDark());
        if (notice.isVisible())
        {
            g.setColour (panelBorder().withAlpha (0.6f));
            g.fillRect (0, kNoticeHeight - 1, getWidth(), 1);
        }
    }

    void resized() override
    {
        auto area = getLocalBounds();
        if (notice.isVisible())
            notice.setBounds (area.removeFromTop (kNoticeHeight));
        editor.setBounds (area);
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LogView)

private:
    static constexpr int kNoticeHeight = 18;

    LogText     editor;
    juce::Label notice;
};

#define EBS_STATUS_BAR_KEYED_METERS 1

class StatusBar : public juce::Component,
                  public juce::SettableTooltipClient,
                  private juce::Timer
{
public:
    /** Opaque RAII claim on ONE activity segment. Move-only; destruction
        releases. Any thread (hops to the message thread). Claims are
        INDEPENDENT (v0.7.0): a newer beginActivity() never supersedes an
        older one - each finish() removes only its own segment, so a late
        finish() can never clear another task's slot and two concurrent
        tasks both stay visible. */
    class ProgressActivity
    {
    public:
        ProgressActivity() = default;
        ProgressActivity (ProgressActivity&& o) noexcept
            : bar (std::move (o.bar)), token (o.token) { o.token = 0; }
        ProgressActivity& operator= (ProgressActivity&& o) noexcept
        {
            if (this != &o)
            {
                release();
                bar   = std::move (o.bar);
                token = o.token;
                o.token = 0;
            }
            return *this;
        }
        ~ProgressActivity() { release(); }

        /** Determinate ratio 0..1; a negative value returns the segment to
            the indeterminate BusyIndicator strip (v0.12.5). Call only when
            the task can MEASURE itself - until then the segment shows the
            strip, never a made-up ratio. No textual label exists in the
            segment (consumer feedback 2026-08-27: the log line beside it
            already tells WHAT is running). */
        void progress (float ratio01);

        /** Release the slots now (the destructor calls this too). */
        void finish();

        explicit operator bool() const noexcept { return token != 0; }

    private:
        friend class StatusBar;
        ProgressActivity (StatusBar* b, juce::uint32 t) : bar (b), token (t) {}
        void release();
        juce::Component::SafePointer<StatusBar> bar;
        juce::uint32 token = 0;
        JUCE_DECLARE_NON_COPYABLE (ProgressActivity)
    };

    /** Claim an activity segment (ANY thread): spinner + per-claim elapsed
        seconds, plus a bar in the per-claim slot - an ebs::BusyIndicator
        strip until progress() feeds a ratio >= 0, the determinate mini
        bar after. Concurrent claims stack as independent segments. */
    ProgressActivity beginActivity();

    /** Queue slot (ANY thread): "done/total" mini-bar; total <= 0 hides.
        The CALLER owns the lifecycle: JobQueue posts the 1-based index of
        the task that is running and posts (0, 0) the moment the burst
        drains, which hides the slot immediately.
        burstStart: when valid, the slot also renders the TOTAL elapsed
        time since the queue processing began (second counter, user
        request 2026-08-28) - the per-generation elapsed lives in the
        activity slot. */
    void setQueue (int done, int total, juce::Time burstStart = juce::Time());

    // ------------------------------------------------------------------
    // RESOURCE METERS (idea #7, right-aligned zone): the CONSUMER owns the
    // platform probes and pushes readings; the lib renders label + status
    // fill bar and collapses meters on narrow panels. User decisions
    // (2026-08-28): right side of the bar, VRAM visible by default, a
    // RIGHT-CLICK on any meter opens the add/remove menu (consumer-built,
    // like onQueueClicked - only the consumer knows what its platform can
    // actually probe).
    enum class MeterId { vram, sharedGpu, gpu, cpu, ram };   // priority order

    struct MeterReading
    {
        float ratio01 = -1.0f;   // 0..1 fills the bar; < 0 = no fill
        juce::String valueText;  // e.g. "3.4/8.0 GB" or "12 %"
        /** Optional detailed hover text (for example a disk's free/of/used
            breakdown). Empty falls back to "label: valueText". */
        juce::String tooltip;
    };

    /** Show/hide one meter (ANY thread). Default set: VRAM only. The
        consumer persists the choice (ui-state.json) - the lib does not. */
    void setMeterVisible (MeterId id, bool visible)
    {
        hop ([id, visible] (StatusBar& s)
        {
            s.meterVisible[(size_t) id] = visible;
            s.repaint();
        });
    }

    /** Push a sample (ANY thread, ~1 Hz from the consumer's probes).
        Only VISIBLE meters need sampling. Repaints immediately - the
        meters are the only thing ticking while the bar is idle. */
    void updateMeter (MeterId id, const MeterReading& r)
    {
        hop ([id, r] (StatusBar& s)
        {
            // Meter values are drawn through the same HarfBuzz shaper as
            // the log line: strip unshapable controls at the edge (a C1
            // byte from a misdecoded probe string crashed paint).
            auto sanitized = r;
            sanitized.valueText = sanitizeForShaping (r.valueText);
            sanitized.tooltip = sanitizeForShaping (r.tooltip);
            s.meterReadings[(int) id] = sanitized;
            s.repaint();
        });
    }

    // --- keyed meter cells (eiffelbs-ui 0.93.37) --------------------------
    // Runtime-discovered resources (for example disk volumes) cannot use the
    // fixed MeterId enum: their number and names vary per machine. A keyed
    // cell joins the same meter zone after the fixed cells, ordered by key,
    // and follows the same compact/collapse rules. The consumer owns the
    // labels and persists the chosen keys.
    /** Register/update the label and visibility of a keyed cell. Keeps any
        reading already pushed under the same key. */
    void setKeyedMeter (const juce::String& key, const juce::String& label, bool visible)
    {
        hop ([key, label, visible] (StatusBar& s)
        {
            auto& cell = s.keyedMeters[key];
            cell.label = sanitizeForShaping (label);
            cell.visible = visible;
            s.repaint();
        });
    }

    /** Push a sample for a keyed cell (ANY thread, like updateMeter). Creates
        the cell hidden if setKeyedMeter was not called first. */
    void updateKeyedMeter (const juce::String& key, const juce::String& label,
                           const MeterReading& r)
    {
        hop ([key, label, r] (StatusBar& s)
        {
            auto& cell = s.keyedMeters[key];
            cell.label = sanitizeForShaping (label);
            auto sanitized = r;
            sanitized.valueText = sanitizeForShaping (r.valueText);
            sanitized.tooltip = sanitizeForShaping (r.tooltip);
            cell.reading = sanitized;
            s.repaint();
        });
    }

    /** Forget a keyed cell (a volume was unmounted). Its persisted key stays
        with the consumer, so a returning volume can be shown again. */
    void removeKeyedMeter (const juce::String& key)
    {
        hop ([key] (StatusBar& s)
        {
            if (s.keyedMeters.erase (key) > 0)
                s.repaint();
        });
    }

    /** Compact view (user request 2026-08-28): label + bar only, no
        value text. The consumer persists the choice. */
    void setMetersCompact (bool compact)
    {
        hop ([compact] (StatusBar& s)
        {
            s.metersCompact = compact;
            s.repaint();
        });
    }

    /** Right-click on the meter zone (screen position). The consumer
        builds the add/remove menu; unset -> the right-click does
        nothing (left-click anywhere still opens the log). */
    std::function<void (juce::Point<int> screenPos)> onMetersMenu;

    /** Invoked when the user clicks the visible queue slot (passing the
        click's SCREEN position). Consumers may show a menu there (e.g.
        remove a pending job); when unset, every click opens the log. */
    std::function<void (juce::Point<int> screenPos)> onQueueClicked;

    /** Host action icon drawn to the LEFT of the meters zone (and clear of
        the window resize grip when no meters are shown). Clicking it invokes
        this callback instead of opening the log. */
    std::function<void()> onActionButton;
    juce::String actionButtonTooltip { "Release GPU memory (unload models)" };
    /** JUCE-standard colour hooks. Resolution order: Component::setColour()
     *  override > ebs::LookAndFeel::widgetThemeColour() hook > built-in
     *  palette default. See IconButton::ColourIds for the full contract. */
    enum ColourIds
    {
        backgroundColourId = 0x1e4b0111,  ///< bar surface fill
        dividerColourId    = 0x1e4b0112,  ///< 1 px top separator line
        textColourId       = 0x1e4b0113,  ///< last-log-line + slot text
        counterColourId    = 0x1e4b0114,  ///< reserved (counter removed)
        errorTextColourId  = 0x1e4b0115   ///< last line after logErrorLine()
    };

    StatusBar()
    {
        setOpaque (true);
        setInterceptsMouseClicks (true, false);
        setTooltip ("Click to open the full log");
    }

    /** ANY thread: append ONE line - never rewrite an older one - and mirror
        it into the Log window when one is open.

        v0.12.7: the replace-by-prefix heuristic is GONE. It only ever served
        the "Generating... N s elapsed" heartbeat (superseded by the activity
        slots) and stayed live with nothing left to feed it, so any two lines
        sharing their text before the first digit silently replaced each
        other a dozen entries up.

        Cross-thread calls are COALESCED: a producer streaming a burst queues
        under a lock and wakes the message thread ONCE, so the window takes a
        single append instead of one per line. */
    void logLine (const juce::String& line)
    {
        logLineInternal (line, false);
    }

    /** Error-severity twin of logLine(): the line is recorded and mirrored
        exactly like a normal one, but while it is the bar's LAST line the
        bar renders it in the error colour (errorTextColourId, default
        danger()) with a short alpha pulse right after it lands, so a
        refusal the user must act on cannot hide in the dim log text.
        The next ordinary line clears the state. History/Log window text
        is unchanged (plain strings, as before). */
    void logErrorLine (const juce::String& line)
    {
        logLineInternal (line, true);
    }

    /** Shared body of logLine/logErrorLine (kept public like them: the
        class is all PUBLIC API by design, consumers call through it). */
    void logLineInternal (const juce::String& line, bool isError)
    {
        // Unshapable controls (C0/C1) crash JUCE's HarfBuzz shaper on the
        // very next paint (missing-glyph jassert -> __debugbreak): strip
        // them once here so history, lastLine AND the Log window stay safe
        // no matter what the consumer logged (double-encoded UTF-8 from a
        // sidecar pipe is the classic producer). Done OFF the message
        // thread - String building is thread-safe, and paying it inside the
        // coalesced drain would just move the cost, not remove it.
        {
            const juce::ScopedLock sl (pendingLock);
            pending.push_back ({ sanitizeForShaping (line), isError });
        }

        if (juce::MessageManager::existsAndIsCurrentThread())
            flushPending();     // same synchronous contract as before
        else
            scheduleFlush();
    }

    /** History cap (ANY thread, hops). Default 5000 - the old 500 was a
        SILENT limit: the losses were counted and nothing ever displayed
        them. Whatever the cap drops is announced in the Log window. */
    void setMaxHistoryLines (int lines)
    {
        hop ([lines] (StatusBar& s)
        {
            s.maxHistoryLines.store (juce::jmax (1, lines));

            auto dropped = 0;
            while ((int) s.history.size() > s.maxHistoryLines.load())
            {
                s.history.pop_front();
                ++dropped;
            }

            if (dropped > 0)
            {
                s.droppedTotal.fetch_add (dropped, std::memory_order_relaxed);
                if (auto* view = s.liveLogView())
                {
                    view->sync ({}, dropped);
                    view->setNotice (s.truncationNotice());
                }
            }
        });
    }

    int getMaxHistoryLines() const noexcept  { return maxHistoryLines.load(); }
    /** Lines logged since the bar was created (thread safe). */
    int getTotalLoggedCount() const noexcept  { return totalLogged.load(); }
    /** Lines the cap has dropped, i.e. how much the log can no longer show
        (thread safe) - what the Log window announces. */
    int getDroppedLineCount() const noexcept  { return droppedTotal.load(); }

    /** The retained lines, oldest first. MESSAGE THREAD ONLY: the history is
        owned by the message thread, so a caller on another thread must hop
        first (a juce::MessageManagerLock is the usual way). */
    std::vector<juce::String> historySnapshot() const
    {
        return std::vector<juce::String> (history.begin(), history.end());
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (resolved (backgroundColourId, bgPanel()));
        g.setColour (resolved (dividerColourId,
                               panelBorder().withAlpha (0.6f)));
        g.drawLine (0.0f, 0.5f, (float) getWidth(), 0.5f, 1.0f);

        g.setFont (createFont (13.0f, false));
        const float cy = getHeight() * 0.5f;
        auto x = 8.0f;

        // ACTIVITY block: spinner + per-generation elapsed, and - when a
        // queue burst is live - a small separator + the TOTAL burst
        // elapsed (user request 2026-08-28: both timers side by side).
        // The block is ONE ensemble (user feedback 2026-08-28): the
        // spinner keeps spinning in the gap between two tasks of a live
        // burst (a task just ended, the next is about to start) and the
        // whole block vanishes together when the burst drains. The
        // per-task seconds only show while a task is actually claimed.
        const bool burstLive = queueTotal > 0 && queueBurstStart != juce::Time();
        const bool taskLive  = ! claims.empty();
        if (taskLive || burstLive)
        {
            const float r = kSpinnerR;
            juce::Path arc;
            arc.addCentredArc (x + r, cy, r, r, 0.0f,
                               spinnerPhase, spinnerPhase + 3.8f, true);
            g.setColour (resolved (textColourId, textDim()));
            g.strokePath (arc, juce::PathStrokeType (1.6f));
            x += 2.0f * r + 6.0f;

            // ONE SEGMENT PER LIVE CLAIM (v0.7.0): [Ns][bar], with a thin
            // divider between segments. The spinner ensemble keeps ticking
            // while ANY claim is live; each segment vanishes when its own
            // task finishes.
            //
            // The bar slot is ALWAYS reserved: a claim that CANNOT measure
            // itself (ratio < 0) hosts an ebs::BusyIndicator strip there
            // (syncClaimStrips), where the segment used to show a bare
            // "[Ns]" that said nothing about WHICH live task was running.
            const auto slots = claimSlots();
            for (size_t ci = 0; ci < claims.size(); ++ci)
            {
                const auto& claim = claims[ci];
                const auto& slot  = slots[ci];
                if (ci > 0)
                {
                    g.setColour (resolved (textColourId, textDim())
                                     .withAlpha (0.35f));
                    g.fillRect (slot.dividerX, cy - 6.0f, 1.5f, 12.0f);
                }
                const auto secs = (int) ((juce::Time::getCurrentTime()
                                          - claim.start).inSeconds());
                g.drawText (juce::String (secs) + " s", (int) slot.textX, 0, 40,
                            getHeight(), juce::Justification::centredLeft, true);
                if (claim.ratio >= 0.0f)
                    drawMiniBar (g, slot.barX, cy, kBarW,
                                 juce::jlimit (0.0f, 1.0f, claim.ratio));
            }
            if (! claims.empty())
                x = slots.back().barX + kBarW + 8.0f;   // burst block follows

            if (burstLive)
            {
                // Small separator between the task segments and the
                // burst-total timer.
                g.setColour (resolved (textColourId, textDim())
                                 .withAlpha (0.35f));
                g.fillRect (x, cy - 6.0f, 1.5f, 12.0f);
                x += 9.0f;
                const auto total = (int) (juce::Time::getCurrentTime()
                                          - queueBurstStart).inSeconds();
                g.setColour (resolved (textColourId, textDim()));
                g.drawText (formatElapsed (total), (int) x, 0, 56,
                            getHeight(), juce::Justification::centredLeft, true);
                x += 60.0f;
            }
        }

        // QUEUE slot: "done/total" mini-bar; visible only while the
        // caller feeds it (the queue posts (0, 0) the moment the burst
        // drains, which hides the slot immediately). The TOTAL burst
        // elapsed lives in the activity block beside the spinner.
        queueSlotBounds = {};
        if (queueTotal > 0)
        {
            const float slotX = x;
            drawMiniBar (g, x, cy, 40.0f,
                         juce::jlimit (0.0f, 1.0f,
                                       (float) queueDone / (float) queueTotal));
            x += 44.0f;
            g.setColour (resolved (textColourId, textDim()));
            g.drawText (juce::String (queueDone) + "/" + juce::String (queueTotal),
                        (int) x, 0, 38, getHeight(),
                        juce::Justification::centredLeft, true);
            x += 42.0f;
            queueSlotBounds = { slotX, 0.0f, x - slotX, (float) getHeight() };
        }

        // RESOURCE METERS zone (right-aligned, before the right edge):
        // [label][bar][value] per meter, priority-collapsed on narrow
        // panels, separated by a thin divider. Widths adapt to CONTENT
        // (user feedback 2026-08-28: GPU/CPU had lots of dead space);
        // compact view drops the value text entirely. Drawn BEFORE the
        // log line so the text shrinks.
        meterZoneBounds = {};
        meterHoverCells.clear();
        actionButtonBounds = {};
        const float meterSep = 12.0f;           // divider line + margins
        // The wide tier admits runtime-named disk cells alongside the five
        // fixed meters; narrow windows keep the existing collapse policy.
        int maxMeters = getWidth() >= 1200 ? 8
                      : getWidth() >= 700 ? 5
                      : getWidth() >= 480 ? 2 : 1;
        // Percentages flip between 1 and 3 digits ("5 %" / "100 %") -
        // reserve the wide form so the cell does not jitter every tick
        // (user feedback 2026-08-28).
        auto valueWidth = [this, &g] (const juce::String& value)
        {
            float w = juce::GlyphArrangement::getStringWidth (
                g.getCurrentFont(), value);
            if (value.endsWith ("%"))
                w = (std::max) (w, juce::GlyphArrangement::getStringWidth (
                                     g.getCurrentFont(), "100 %"));
            return (std::max) (w, 20.0f);
        };
        const auto grid4 = [] (float w)
        { return ((int) std::ceil (w / 4.0f)) * 4.0f; };
        struct PaintedMeter { juce::String label; MeterReading reading; };
        std::vector<PaintedMeter> shownMeters;
        float meterZoneW = 10.0f;               // leading gap
        auto addShown = [&] (const juce::String& label, const MeterReading& reading)
        {
            const float labelW = juce::GlyphArrangement::getStringWidth (
                g.getCurrentFont(), label);
            float valueW = 0.0f;
            if (! metersCompact)
                valueW = valueWidth (reading.valueText);
            // Exact 5 px gaps on BOTH sides of the bar (the label box
            // carries the grid slack so rounding cannot eat the gap -
            // "GPU-S" used to end up glued).
            const float cell = grid4 (labelW) + 4.0f + 5.0f + 34.0f + 5.0f
                               + (metersCompact ? 0.0f : grid4 (valueW) + 4.0f);
            shownMeters.push_back ({ label, reading });
            meterZoneW += cell + meterSep;
        };
        // Pass 1 - which meters, and how wide is each (4 px grid keeps
        // the zone from jittering as the numbers tick).
        for (int mi = 0; mi < 5 && (int) shownMeters.size() < maxMeters; ++mi)
        {
            if (! meterVisible[(size_t) mi]) continue;
            const auto label = mi == 0 ? "VRAM"
                             : mi == 1 ? "GPU-S"
                             : mi == 2 ? "GPU"
                             : mi == 3 ? "CPU" : "RAM";
            MeterReading reading;
            const auto it = meterReadings.find (mi);
            if (it != meterReadings.end())
                reading = it->second;
            addShown (label, reading);
        }
        for (const auto& [key, cell] : keyedMeters)
        {
            if (! cell.visible) continue;
            if ((int) shownMeters.size() >= maxMeters) break;
            addShown (cell.label, cell.reading);
        }
        if (! shownMeters.empty())
            meterZoneW -= meterSep;             // no trailing divider

        const bool hasAction = (onActionButton != nullptr);
        const float actionW = hasAction ? 18.0f : 0.0f;
        const float actionGap = hasAction ? 6.0f : 0.0f;
        // Keep clear of the window resize grip in the bottom-right corner.
        const float gripClear = 14.0f;

        float logRightLimit = (float) getWidth() - 8.0f;
        if (meterZoneW > 10.0f)
        {
            const float mx = (float) getWidth() - 8.0f - meterZoneW + 10.0f;
            meterZoneBounds = { mx, 0.0f,
                                (float) getWidth() - 8.0f - mx,
                                (float) getHeight() };
            logRightLimit = mx;
            if (hasAction)
            {
                const float ax = mx - actionGap - actionW;
                actionButtonBounds = { ax, 0.0f, actionW, (float) getHeight() };
                logRightLimit = ax - 4.0f;
            }

            float cx = mx;
            for (size_t idx = 0; idx < shownMeters.size(); ++idx)
            {
                const auto& meter = shownMeters[idx];
                if (idx > 0)
                {
                    // Divider between two meter blocks.
                    g.setColour (resolved (textColourId, textDim())
                                     .withAlpha (0.35f));
                    g.fillRect (cx + 5.0f, cy - 6.0f, 1.5f, 12.0f);
                    cx += meterSep;
                }
                const float cellStartX = cx;
                const auto& label = meter.label;
                const auto& reading = meter.reading;
                // Re-measure for the draw pass (pass 1 sized the zone).
                const float labelW = juce::GlyphArrangement::getStringWidth (
                    g.getCurrentFont(), label);
                // Label RIGHT-ALIGNED inside its box: the tail sits at
                // the box's right edge, exactly 5 px before the bar.
                g.setColour (resolved (textColourId, textDim()));
                g.drawText (label, (int) cx, 0,
                            (int) grid4 (labelW) + 4, getHeight(),
                            juce::Justification::centredRight, true);
                cx += grid4 (labelW) + 4.0f + 5.0f;
                // Status fill: green -> amber (>75 %) -> red (>90 %).
                const float ratio = reading.ratio01;
                juce::Colour fill { 0xff4d9e5f };      // green
                if (ratio > 0.90f)      fill = juce::Colour (0xffb5433c);
                else if (ratio > 0.75f) fill = juce::Colour (0xffd19b3c);
                const juce::Rectangle<float> br { cx, cy - 4.0f, 34.0f, 8.0f };
                g.setColour (resolved (textColourId, textDim()));
                g.drawRoundedRectangle (br, 4.0f, 1.0f);
                if (ratio >= 0.0f)
                {
                    g.setColour (fill.withAlpha (0.85f));
                    auto fr = br;
                    g.fillRoundedRectangle (fr.removeFromLeft (juce::jmax (
                        2.0f, 34.0f * juce::jlimit (0.0f, 1.0f, ratio))), 4.0f);
                }
                cx += 34.0f;
                if (! metersCompact)
                {
                    cx += 5.0f;
                    const float valueW = valueWidth (reading.valueText);
                    // Value LEFT-ALIGNED at its box's left edge: exactly
                    // 5 px after the bar.
                    g.setColour (resolved (textColourId, textDim()));
                    g.drawText (reading.valueText, (int) cx, 0, (int) grid4 (valueW) + 4,
                                getHeight(), juce::Justification::centredLeft,
                                true);
                    cx += grid4 (valueW) + 4.0f;
                }
                const auto tip = reading.tooltip.isNotEmpty()
                    ? reading.tooltip
                    : label + (reading.valueText.isNotEmpty()
                                   ? ": " + reading.valueText : juce::String());
                meterHoverCells.push_back (
                    { { cellStartX, 0.0f, cx - cellStartX, (float) getHeight() }, tip });
            }
        }
        else if (hasAction)
        {
            // No meters: place the icon near the right edge but clear of the
            // window resize grip in the corner.
            const float ax = (float) getWidth() - 8.0f - gripClear - actionW;
            actionButtonBounds = { ax, 0.0f, actionW, (float) getHeight() };
            logRightLimit = ax - 4.0f;
        }

        if (hasAction && actionButtonBounds.getWidth() > 0.0f)
        {
            g.setColour (accent().withAlpha (0.95f));
            const float icx = actionButtonBounds.getCentreX();
            // "Unload/free memory": a module block with an arrow out to the right.
            g.drawRoundedRectangle (icx - 6.5f, cy - 4.0f, 7.5f, 8.0f, 1.5f, 1.15f);
            juce::Path arrow;
            arrow.startNewSubPath (icx + 2.0f, cy);
            arrow.lineTo (icx + 7.0f, cy);
            arrow.startNewSubPath (icx + 4.8f, cy - 2.3f);
            arrow.lineTo (icx + 7.0f, cy);
            arrow.lineTo (icx + 4.8f, cy + 2.3f);
            g.strokePath (arrow, juce::PathStrokeType (1.15f));
        }

        // Last line, LEFT-TRUNCATED (the tail is what matters), in the
        // space the slots, action icon and meters left over. An error
        // line renders in the error colour, pulsing briefly on arrival
        // so a refusal cannot hide in the dim log text.
        g.setColour (lastLineIsError ? errorLineColour()
                                     : resolved (textColourId, textDim()));
        const auto avail = juce::jmax (0.0f, logRightLimit - x - 8.0f);
        auto text   = lastLine;
        const float w = juce::GlyphArrangement::getStringWidth (
                            g.getCurrentFont(), text);
        if (w > avail && text.length() > 4)
        {
            while (text.length() > 4
                   && juce::GlyphArrangement::getStringWidth (
                          g.getCurrentFont(), "... " + text) > avail)
                text = text.substring (1);
            text = "... " + text;
        }
        g.drawText (text, (int) x, 0, (int) avail, getHeight(),
                    juce::Justification::centredLeft, true);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (onActionButton != nullptr && actionButtonBounds.contains (e.position))
        {
            onActionButton();
            return;
        }
        // The meter zone owns ANY click (user feedback 2026-08-28: the
        // add/remove menu opens on a PLAIN click too - a left click on
        // a meter must never fall through to the log window).
        if (onMetersMenu != nullptr && meterZoneBounds.contains (e.position))
        {
            onMetersMenu (e.getScreenPosition());
            return;
        }
        if (onQueueClicked != nullptr && queueTotal > 0
            && queueSlotBounds.contains (e.position))
            onQueueClicked (e.getScreenPosition());
        else
            showLogWindow();
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        if (onActionButton != nullptr && actionButtonBounds.contains (e.position)
            && actionButtonTooltip.isNotEmpty())
        {
            setTooltip (actionButtonTooltip);
            return;
        }
        if (meterZoneBounds.contains (e.position))
        {
            for (const auto& cell : meterHoverCells)
                if (cell.bounds.contains (e.position))
                {
                    setTooltip (cell.tooltip);
                    return;
                }
            // A gap or divider in the meter zone must not fall back to the
            // log-line hint: that hint is wrong there.
            setTooltip ({});
            return;
        }
        setTooltip ("Click to open the full log");
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        setTooltip ("Click to open the full log");
    }
    /** Open (or focus) the floating Log window from the HOST's own UI, e.g. a
        Settings section that offers a "Show log" action. Same window, same
        history, same rules as clicking the bar. */
    void openLogWindow() { showLogWindow(); }



private:
    /** Activity-segment bar slot: 45 x 8 px, the geometry of the
        determinate mini bar AND of the indeterminate BusyIndicator that
        replaces it, so the two are interchangeable at the pixel level. */
    static constexpr float kBarW = 45.0f, kBarH = 8.0f;
    static constexpr float kSpinnerR = 5.0f;   // the activity-block arc radius

    /** Per-claim slot geometry, shared by paint() and syncClaimStrips().
        The block is LEFT-ANCHORED and every cell is a fixed width (44 px
        for the elapsed counter, kBarW + 8 px for the bar slot), so the
        layout depends on neither the bar width nor the claims' own
        progress - one function can drive the paint pass and the child
        strip bounds without the two drifting apart. */
    struct ClaimSlot
    {
        float dividerX = 0.0f;   // ci > 0 only
        float textX    = 0.0f;
        float barX     = 0.0f;
    };

    std::vector<ClaimSlot> claimSlots() const
    {
        std::vector<ClaimSlot> slots;
        slots.reserve (claims.size());

        float x = 8.0f + 2.0f * kSpinnerR + 6.0f;   // after the spinner arc
        for (size_t ci = 0; ci < claims.size(); ++ci)
        {
            ClaimSlot slot;
            slot.dividerX = x;
            if (ci > 0)
                x += 9.0f;                 // divider + gap
            slot.textX = x;  x += 44.0f;   // "N s"
            slot.barX  = x;  x += kBarW + 8.0f;
            slots.push_back (slot);
        }
        return slots;
    }

    /** One ebs::BusyIndicator per claim WITHOUT a determinate ratio,
        hosted in that claim's own bar slot. Message thread only: called
        from the same hops that add/remove/re-ratio a claim, so the child
        visibility always matches what paint() reserves. */
    void syncClaimStrips()
    {
        while (claimStrips.size() < claims.size())
        {
            auto strip = std::make_unique<ebs::BusyIndicator>();
            strip->setStage (juce::String());   // 8 px slot: text never fits
            strip->setInterceptsMouseClicks (false, false);  // the bar owns clicks
            addAndMakeVisible (*strip);
            claimStrips.push_back (std::move (strip));
        }

        const auto slots = claimSlots();
        const float cy = (float) getHeight() * 0.5f;
        for (size_t i = 0; i < claimStrips.size(); ++i)
        {
            auto& strip = *claimStrips[i];
            if (i >= claims.size() || claims[i].ratio >= 0.0f)
            {
                strip.setVisible (false);   // determinate paint owns the slot
                continue;
            }
            strip.setBounds (juce::Rectangle<float> (
                slots[i].barX, cy - kBarH * 0.5f, kBarW, kBarH).toNearestInt());
            strip.setVisible (true);
        }
    }

    /** Shared mini progress-bar renderer for the activity/queue slots.
        Border + outline use the TEXT colour (user feedback 2026-08-28:
        the dim divider made the slot hard to read). */
    void drawMiniBar (juce::Graphics& g, float x, float cy, float width,
                      float ratio)
    {
        const juce::Rectangle<float> r { x, cy - kBarH * 0.5f, width, kBarH };
        g.setColour (resolved (textColourId, textDim()));
        g.drawRoundedRectangle (r, 4.0f, 1.0f);
        g.setColour (accent().withAlpha (0.85f));
        auto fill = r;                    // removeFromLeft mutates: work on a copy
        g.fillRoundedRectangle (fill.removeFromLeft (juce::jmax (2.0f,
                                    width * ratio)), 4.0f);
    }

    /** M:SS under an hour, H:MM:SS beyond (queue/burst elapsed). */
    static juce::String formatElapsed (int secs)
    {
        if (secs < 0) secs = 0;
        const auto two = [] (int v)
            { return juce::String (v).paddedLeft ('0', 2); };
        if (secs < 3600)
            return juce::String (secs / 60) + ":" + two (secs % 60);
        return juce::String (secs / 3600) + ":" + two ((secs / 60) % 60)
               + ":" + two (secs % 60);
    }

    void timerCallback() override
    {
        spinnerPhase += 0.4f;
        repaint();
        // The error pulse borrows this tick: once it has decayed and no
        // activity claim needs the spinner, the timer stops again (the
        // line stays steady red until the next ordinary line).
        if (lastLineIsError && claims.empty()
            && juce::Time::getMillisecondCounter() - errorPulseStartMs > 1700.0)
            stopTimer();
    }

    /** The last line's colour while it is an error line: danger() by
        default, alpha-pulsing for ~1.6 s after arrival, then steady. */
    juce::Colour errorLineColour() const
    {
        auto c = resolved (errorTextColourId, danger());
        const double age = juce::Time::getMillisecondCounter()
                         - errorPulseStartMs;
        if (age >= 0.0 && age < 1600.0)
        {
            const double pulse = 0.72 + 0.28 * std::sin (age * 0.012);
            c = c.withAlpha ((float) juce::jlimit (0.0, 1.0, pulse));
        }
        return c;
    }

    /** Message-thread hop shared by every mutating entry point. */
    void hop (std::function<void (StatusBar&)>&& fn)
    {
        if (juce::MessageManager::existsAndIsCurrentThread())
            fn (*this);
        else
            juce::MessageManager::callAsync (
                [safe = juce::Component::SafePointer<StatusBar> (this),
                 f = std::move (fn)] () mutable
                { if (safe != nullptr) f (*safe); });
    }
    /** Colour resolution order for every widget ColourId:
        1. per-instance setColour() override (standard JUCE),
        2. theme-level hook ebs::LookAndFeel::widgetThemeColour(),
        3. built-in default (palette constant). */
    juce::Colour resolved (int id, juce::Colour builtin) const
    {
        if (isColourSpecified (id))
            return findColour (id);
        if (auto* l = dynamic_cast<LookAndFeel*> (&getLookAndFeel()))
            if (juce::Colour themed = l->widgetThemeColour (id);
                ! themed.isTransparent())
                return themed;
        return builtin;
    }

    /** The live Log window's view, or nullptr when no window is open. NEVER
        cached: closeButtonPressed() deletes the window through a posted
        lambda, so it can vanish between two calls. */
    LogView* liveLogView() const
    {
        if (LogWindow::liveWindow == nullptr)
            return nullptr;
        return dynamic_cast<LogView*> (
            LogWindow::liveWindow->getContentComponent());
    }

    /** Post AT MOST ONE flush per pending burst. A line pushed while a flush
        is already in flight is picked up by that flush, which re-checks the
        queue before it leaves. */
    void scheduleFlush()
    {
        if (flushPosted.exchange (true))
            return;

        juce::MessageManager::callAsync (
            [safe = juce::Component::SafePointer<StatusBar> (this)]
            {
                if (safe != nullptr)
                    safe->flushPending();
            });
    }

    /** Message thread: drain every queued line, one batch at a time. */
    /** One queued log line plus its severity (see logErrorLine). */
    struct PendingLine
    {
        juce::String text;
        bool error = false;
    };

    void flushPending()
    {
        for (;;)
        {
            std::vector<PendingLine> batch;
            {
                const juce::ScopedLock sl (pendingLock);
                batch.swap (pending);

                if (batch.empty())
                {
                    // Release the slot UNDER the lock: a line queued just
                    // before this point is already in `pending` (the loop
                    // runs again), and one queued just after sees
                    // flushPosted == false and posts its own flush. No lost
                    // wake-up on either side.
                    flushPosted.store (false);
                    return;
                }
            }

            applyLines (batch);
        }
    }

    /** Message thread: record the batch, cap the history, repaint, and
        mirror it into the Log window when one is open. */
    void applyLines (const std::vector<PendingLine>& batch)
    {
        if (batch.empty())
            return;

        std::vector<juce::String> texts;
        texts.reserve (batch.size());
        for (const auto& line : batch)
        {
            history.push_back (line.text);
            texts.push_back (line.text);
            totalLogged.fetch_add (1, std::memory_order_relaxed);
        }

        auto dropped = 0;
        while ((int) history.size() > maxHistoryLines.load())
        {
            history.pop_front();
            ++dropped;
        }

        lastLine = batch.back().text;
        lastLineIsError = batch.back().error;
        if (lastLineIsError)
        {
            errorPulseStartMs = juce::Time::getMillisecondCounter();
            if (! isTimerRunning())
                startTimerHz (10);   // the pulse rides the spinner tick
        }
        droppedTotal.fetch_add (dropped, std::memory_order_relaxed);
        repaint();

        if (auto* view = liveLogView())
        {
            view->sync (texts, dropped);
            view->setNotice (truncationNotice());
        }
    }

    /** What the Log window says above the text when the cap has dropped
        lines: the loss is stated, never silent. */
    juce::String truncationNotice() const
    {
        const auto dropped = droppedTotal.load();
        if (dropped <= 0)
            return {};

        return juce::String (dropped)
                 + (dropped > 1 ? " earlier lines are" : " earlier line is")
                 + " no longer in this log (history limit "
                 + juce::String (maxHistoryLines.load()) + ")";
    }

    void showLogWindow()
    {
        if (LogWindow::liveWindow != nullptr)
        {
            if (auto* view = liveLogView())
            {
                view->reset (historySnapshot());
                view->setNotice (truncationNotice());
            }
            LogWindow::liveWindow->toFront (true);
            return;
        }

        auto* view = new LogView();
        view->reset (historySnapshot());
        view->setNotice (truncationNotice());

        auto* window = new LogWindow();
        // resizeToFitWhenContentChangesSize=false: keep the content component
        // sized to the window client area so the editor (and its vertical
        // scrollbar) cannot be pushed outside the visible bounds.
        window->setContentOwned (view, false);
        // DialogWindow has NO resizable ctor arg (that 4th bool is
        // addToDesktop): resizability must be turned on EXPLICITLY here.
        window->setResizable (true, true);            // + corner grip handle
        window->setResizeLimits (520, 340, 1920, 1400);
        window->centreAroundComponent (getParentComponent(), 940, 640);
        LogWindow::liveWindow = window;
        window->setVisible (true);
    }

    // HISTORY (message thread only; every entry hops through the coalescing
    // drain above). The cap is a real, consumer-owned number and EVERY line
    // it drops is announced in the Log window: a silent cap is exactly how
    // "the text seems limited" went unnoticed. Counters are atomic so a
    // server thread can read them without hopping.
    static constexpr int kDefaultMaxLines = 5000;
    std::deque<juce::String> history;
    juce::String lastLine;
    bool lastLineIsError = false;        // bar renders it red+pulsing
    double errorPulseStartMs = 0.0;      // message-thread clock of its arrival
    std::atomic<int> totalLogged    { 0 };
    std::atomic<int> droppedTotal   { 0 };
    std::atomic<int> maxHistoryLines { kDefaultMaxLines };

    // Cross-thread ingest: producers queue under the lock, and AT MOST ONE
    // posted flush drains the burst on the message thread.
    juce::CriticalSection pendingLock;
    std::vector<PendingLine> pending;
    std::atomic<bool> flushPosted { false };

    // Activity segments + queue slot (message thread only; entries hop).
    std::atomic<juce::uint32> nextToken { 0 };
    struct ActivityClaim
    {
        juce::uint32 token = 0;
        juce::Time   start;
        float        ratio = -1.0f;       // < 0 = indeterminate
    };
    std::vector<ActivityClaim> claims;     // independent, RAII per token
    /** One child strip per claim slot, reused across claims (never
        removed: the count only follows the live-claim high-water mark).
        A strip is shown only while its claim has no determinate ratio. */
    std::vector<std::unique_ptr<ebs::BusyIndicator>> claimStrips;
    float        spinnerPhase  = 0.0f;
    int          queueDone = 0, queueTotal = 0;
    juce::Time   queueBurstStart;                 // valid -> total elapsed shown
    juce::Rectangle<float> queueSlotBounds;   // click target (set in paint)
    juce::Rectangle<float> actionButtonBounds; // host action, left of meters (paint)

    // Resource meters (message thread only; entries hop). Default set =
    // VRAM only (user decision 2026-08-28); the consumer persists the
    // visible set. Priority/collapse order follows the MeterId order.
    std::array<bool, 5> meterVisible { true, false, false, false, false };
    std::map<int, MeterReading> meterReadings;
    struct KeyedMeter { juce::String label; bool visible = false; MeterReading reading; };
    // Runtime-named cells (disk volumes), ordered by key after the fixed ids.
    std::map<juce::String, KeyedMeter> keyedMeters;
    struct MeterHoverCell { juce::Rectangle<float> bounds; juce::String tooltip; };
    std::vector<MeterHoverCell> meterHoverCells; // rebuilt by paint
    bool metersCompact = false;              // label + bar, no value text
    juce::Rectangle<float> meterZoneBounds;  // click target (paint)
};

inline StatusBar::ProgressActivity StatusBar::beginActivity()
{
    const auto t = nextToken.fetch_add (1, std::memory_order_relaxed) + 1;
    hop ([t] (StatusBar& s)
    {
        s.claims.push_back ({ t, juce::Time::getCurrentTime(), -1.0f });
        s.syncClaimStrips();     // a fresh claim has no ratio: show its strip
        s.startTimerHz (10);             // spinner + elapsed repaint
        s.repaint();
    });
    return ProgressActivity (this, t);
}

inline void StatusBar::setQueue (int done, int total, juce::Time burstStart)
{
    hop ([done, total, burstStart] (StatusBar& s)
    {
        s.queueDone  = done;
        s.queueTotal = total;
        s.queueBurstStart = burstStart;
        s.repaint();
        // Hiding is the CALLER's decision (the queue posts (0, 0) on
        // drain) - no auto-hide here: a determinate-looking "N/N" may
        // legitimately mean "last task still running".
        // A visible slot with a burst counter needs the 10 Hz repaint
        // even without an activity claim (gap between two jobs); a
        // hidden slot lets the activity segments decide (the timer stops
        // when nothing needs it - setQueue must too, else the drain
        // arriving after the last finish() would leave it running).
        if (total > 0 && burstStart != juce::Time())
            s.startTimerHz (10);
        else if (total <= 0 && s.claims.empty())
            s.stopTimer();
    });
}

inline void StatusBar::ProgressActivity::progress (float ratio01)
{
    if (bar == nullptr || token == 0) return;
    const auto t = token;
    bar->hop ([t, ratio01] (StatusBar& s)
    {
        for (auto& c : s.claims)
            if (c.token == t) { c.ratio = ratio01; s.syncClaimStrips(); s.repaint(); }
    });
}

inline void StatusBar::ProgressActivity::finish()
{
    if (bar == nullptr || token == 0) return;
    const auto t = token;
    token = 0;
    bar->hop ([t] (StatusBar& s)
    {
        // Remove ONLY this claim's segment (v0.7.0: independent claims).
        for (size_t i = 0; i < s.claims.size(); ++i)
            if (s.claims[i].token == t)
            {
                s.claims.erase (s.claims.begin() + (long) i);
                break;
            }
        s.syncClaimStrips();   // the freed slot's strip goes back down
        // The 10 Hz repaint serves BOTH slots: keep it while the queue
        // slot is visible (its burst elapsed must tick in the gap between
        // two generations) or while other claims are still live.
        if (s.claims.empty() && s.queueTotal <= 0)
            s.stopTimer();
        s.repaint();
    });
}

inline void StatusBar::ProgressActivity::release()
{
    finish();   // token guard makes double release harmless
}

} // namespace ebs
