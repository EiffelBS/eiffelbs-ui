// DataList.h
// eiffelbs-ui - generic filterable/sortable table list (EiffelBS design system).
//
// Copyright (C) 2026 EiffelBS. Licensed under AGPLv3.
//
// A thin reusable shell over juce::TableListBox for homogeneous item lists
// that need named views, text search, sortable columns and per-row actions:
// take lists (multiple origins), model download lists (install button +
// progress + size + location), etc.
//
// Model: the host pushes plain Row values (id + per-column text); DataList
// owns the proxy pipeline view -> search -> sort and drives the table.
// Selection follows the stable row id, never the visible index.
//
// Cells are painted by the library (text + optional progress bar: an
// accent wash behind a text cell, or a dedicated Progress column with
// track + fill + percent when Row::progressIsBar is set). The host
// may supply per-cell COMPONENTS for special columns (e.g. a drag handle or
// an install button) through cellComponentProvider; action clicks on the
// leading action column route to onAction without any row component.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <eiffelbs/Theme.h>
#include <eiffelbs/Fonts.h>
#include <eiffelbs/IconButton.h>
#include <eiffelbs/ClearableEditor.h>

#include <functional>
#include <algorithm>
#include <cstdlib>
#include <map>
#include <optional>
#include <vector>

namespace ebs
{

// Theme helpers live in ebs::Theme (Theme.h); the bare names below are
// used unqualified inside DataList (a member of namespace ebs).
using ebs::accent;
using ebs::bgDark;
using ebs::danger;
using ebs::panelBorder;
using ebs::textDim;

class DataList : public juce::Component,
                 private juce::TableListBoxModel,
                 public juce::DragAndDropTarget,
                 private juce::Timer
{
public:
    // === Data =============================================================

    struct Column
    {
        int id = 0;                 // unique, != 0
        juce::String title;
        int defaultWidth = 120;
        int minWidth = 40;
        int maxWidth = -1;          // -1 = unlimited
        bool sortable = true;
        bool hidden = false;        // added to the header already hidden: the
                                   // column menu still offers it, so what is
                                   // folded away stays one click away (the
                                   // take list's Fav column, defect 124)
    };

    struct Row
    {
        juce::String id;            // stable identity (selection follows this)
        std::map<int, juce::String> cells;  // columnId -> text
        double progress = -1.0;     // >= 0: shown in progressColumnId
        int progressColumnId = 0;   // 0 = no progress cell
        // true = dedicated Progress-column look (track + fill + percent);
        // false = legacy accent wash behind the cell text.
        bool progressIsBar = false;
        juce::String tooltip;
    };

    struct View
    {
        juce::String name;
        // Empty match = accept all rows.
        std::function<bool (const Row&)> match;
    };

    struct Action
    {
        int actionId = 0;
        IconButton::Shape shape = IconButton::Shape::play;
        juce::String tooltip;
    };

    // === Setup ============================================================

    DataList()
    {
        addAndMakeVisible (searchBox);
        searchBox.setTextToShowWhenEmpty ("Search...", textDim());
        searchBox.setColour (juce::TextEditor::textColourId, text());
        searchBox.setColour (juce::TextEditor::backgroundColourId, bgDark());
        searchBox.setColour (juce::TextEditor::outlineColourId, panelBorder());
        searchBox.onTextChange = [this]
        {
            applyProxy();
            if (onSearchChanged != nullptr)
                onSearchChanged (searchBox.getText());
        };

        addAndMakeVisible (viewBox);
        viewBox.onChange = [this]
        {
            activeView = viewBox.getSelectedItemIndex();
            applyProxy();
            if (onViewChanged != nullptr)
                onViewChanged (activeView);
        };

        addAndMakeVisible (table);
        table.setModel (this);
        table.setColour (juce::ListBox::backgroundColourId, bgPanel());
        table.setColour (juce::ListBox::outlineColourId, panelBorder());
        table.getHeader().setColour (
            juce::TableHeaderComponent::backgroundColourId, bgDark());
        table.getHeader().setColour (
            juce::TableHeaderComponent::textColourId, text());
        // Right-click on the HEADER opens OUR column menu (functional
        // content-aware auto-size) - see mouseDown below.
        table.getHeader().setPopupMenuActive (false);
        table.getHeader().addMouseListener (this, false);
        // Grip affordance lives in transparent overlays (see below), NOT
        // in a viewport mouse listener: JUCE's RowComponents sit on top
        // and swallow hover before any listener sees it. The overlays are
        // repositioned on every scroll/resize (listWasScrolled hook).
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        if (event.eventComponent != &table.getHeader()
            || ! event.mods.isPopupMenu())
            return;
        auto& header = table.getHeader();
        const auto local = event.getEventRelativeTo (&header).position;
        const int col = header.getColumnIdAtX ((int) local.x);
        juce::PopupMenu menu;
        if (col > 0)
            menu.addItem (juce::PopupMenu::Item ("Auto-size this column")
                              .setAction ([this, col]
                                          { autoSizeColumn (col); }));
        menu.addItem (juce::PopupMenu::Item ("Auto-size all columns")
                          .setAction ([this] { autoSizeAllColumns(); }));
        // Show/hide chooser (restores the JUCE built-in entry that the
        // appearsOnColumnMenu flag used to provide).
        // The ACTION column is NOT in it: those slots are the entry point to
        // the row's features (play, favourite, menu, drag, and the karaoke
        // player the take list grew), and hiding the column hides the way in
        // - a chooser that can lock the user out of their own controls is a
        // chooser that must not offer it.
        juce::PopupMenu showMenu;
        for (const auto& c : columns)
        {
            if (c.id == actionColumnId)
                continue;
            showMenu.addItem (juce::PopupMenu::Item (c.title)
                                  .setTicked (header.isColumnVisible (c.id))
                                  .setAction ([this, c]
                                  {
                                      const bool on =
                                          table.getHeader().isColumnVisible (c.id);
                                      table.getHeader().setColumnVisible (c.id, ! on);
                                  }));
        }
        menu.addSubMenu ("Display columns", showMenu);
        menu.showMenuAsync (juce::PopupMenu::Options()
                                .withTargetComponent (this)
                                .withMousePosition());
    }

    /** Native file drag starting on a grip action slot: the host resolves
        the file list AT DRAG TIME from the row id (never captured), so
        recycled rows cannot drag a stale file. Return {} for no drag. */
    std::function<juce::StringArray (const juce::String& rowId)>
        gripFilesForRow;

    void setColumns (const std::vector<Column>& cols)
    {
        columns = cols;
        auto& header = table.getHeader();
        header.removeAllColumns();
        // A column may start HIDDEN: the data still carries it, the view
        // still filters on it, and the column menu still offers it - only
        // the header starts without it.
        auto applyHidden = [&header, &cols]
        {
            for (const auto& c : cols)
                if (c.hidden)
                    header.setColumnVisible (c.id, false);
        };
        if (! actions.empty())
        {
            // Explicit flags, WITHOUT appearsOnColumnMenu: the built-in
            // notResizableOrSortable INCLUDES it, and an action column with
            // an empty title then shows up in JUCE's own header popup as a
            // thin unlabelled row that hides the way into every row's
            // features (defect 123). The caller's columns below keep their
            // explicit flags; the action column is kept OUT of every menu.
            const int actionFlags = juce::TableHeaderComponent::visible
                                  | juce::TableHeaderComponent::draggable;
            header.addColumn ("", actionColumnId, actionWidth(),
                              actionWidth(), actionWidth(), actionFlags);
        }
        for (const auto& c : columns)
            header.addColumn (c.title, c.id, c.defaultWidth,
                              c.minWidth, c.maxWidth,
                              // Explicit visible|resizable|draggable(|sortable)
                              // WITHOUT appearsOnColumnMenu: JUCE's built-in
                              // header menu offers "Auto-size this column"
                              // but its implementation measures only the
                              // HEADER TITLE, never cell content - it reads
                              // as broken. We provide our own right-click
                              // header menu with a CONTENT-AWARE auto-size
                              // AND the show/hide column chooser.
                              (int) juce::TableHeaderComponent::visible
                                  | (int) juce::TableHeaderComponent::resizable
                                  | (int) juce::TableHeaderComponent::draggable
                                  | (c.sortable
                                     ? (int) juce::TableHeaderComponent::sortable : 0));
        applyProxy();
        applyHidden();
    }

    /** Content-aware auto-size: measures the widest CELL TEXT among the
     *  proxy-visible rows (plus the header title), clamped to the
     *  column's min/max. This is what JUCE's built-in "Auto-size" menu
     *  item pretends to do (it only measures the header title). */
    void autoSizeColumn (int columnId, bool includeHeader = true)
    {
        const Column* col = nullptr;
        for (const auto& c : columns)
            if (c.id == columnId) { col = &c; break; }
        if (col == nullptr)
            return;
        const auto font = scaled (ebs::fontBody());
        float best = 0.0f;
        if (includeHeader)
            best = juce::GlyphArrangement::getStringWidth (font, col->title) + 22.0f;
        for (const auto& r : visible)
        {
            auto it = r->cells.find (columnId);
            if (it == r->cells.end() || it->second.isEmpty())
                continue;
            best = juce::jmax (best, juce::GlyphArrangement::getStringWidth (font, it->second) + 16.0f);
        }
        // maxWidth < 0 = unlimited: use a generous cap, NOT jlimit's upper
        // bound (jlimit (min, -1, best) returns -1 -> header clamps to the
        // MIN width - the exact "columns collapse" bug users saw).
        const int hi = col->maxWidth < 0 ? 4096 : col->maxWidth;
        table.getHeader().setColumnWidth (columnId,
                                          juce::jlimit (col->minWidth, hi, (int) best));
        table.resized();
        repaint();
    }

    void autoSizeAllColumns()
    {
        for (const auto& c : columns)
            autoSizeColumn (c.id);
        repaint();
    }

    void setViews (const std::vector<View>& v, int defaultIndex = 0)
    {
        views = v;
        viewBox.clear();
        for (int i = 0; i < (int) views.size(); ++i)
            viewBox.addItem (views[(size_t) i].name, i + 1);
        activeView = juce::jlimit (0, (int) views.size() - 1, defaultIndex);
        viewBox.setSelectedId (activeView + 1, juce::dontSendNotification);
        applyProxy();
    }

    void setRowActions (const std::vector<Action>& a)
    {
        actions = a;
        // Rebuild the header so the action column appears/disappears.
        setColumns (columns);
    }

    void setRows (const std::vector<Row>& r)
    {
        // Save the multi-selection BEFORE replacing `rows`: `visible` holds
        // pointers into the old row vector, which the assignment below
        // destroys. Reading them afterwards (to restore the selection) is a
        // use-after-free - hit when a view with an empty archive replaced a
        // list that still had a selected row.
        if (multipleSelectionEnabled
            && pendingSelectionIds.isEmpty()
            && pendingSelectionPrimary.isEmpty())
        {
            pendingSelectionIds = selectedIds();
            pendingSelectionPrimary = primarySelectedId();
        }
        rows = r;
        applyProxy();
        // Painted rows cache their cell content: a full content update
        // plus an eager repaint so state changes (action glyphs, progress
        // bars) show WITHOUT waiting for the next unrelated repaint.
        // (Hosts that poll progress call this at several Hz; the cost is
        // one lightweight table repaint.)
        table.updateContent();
        table.repaint();
    }

    /** Custom per-cell components for special columns (drag handles,
        install buttons, ...). Return nullptr for library-painted cells.
        The returned component is owned by the table (JUCE recycling). */
    std::function<juce::Component* (int columnId, const juce::String& rowId,
                                    juce::Component* existing)> cellComponentProvider;

    /** Numeric-aware default: tries double comparison, falls back to
        case-insensitive text. Override for domain ordering. */
    std::function<int (const Row& a, const Row& b, int columnId)> comparer;

    /** Optional host-supplied glyph tint per action slot (e.g. red delete,
        gold favorite, green playing). Return transparent for the default. */
    std::function<juce::Colour (const juce::String& rowId, int actionId)>
        actionColour;

    /** Optional host-supplied filled/outline flag per action slot (star
        shape: filled = favourite). Default filled. */
    std::function<bool (const juce::String& rowId, int actionId)> actionFilled;

    /** Optional host-supplied SHAPE override per row+action (e.g. play
        becomes stop on the sounding row). Default = the declared shape. */
    std::function<IconButton::Shape (const juce::String& rowId, int actionId,
                                     IconButton::Shape declared)>
        actionShapeOverride;

    /** Optional "current" row marker (the playing take, the active song...).
        Such a row keeps its normal look plus an accent left bar and tint, so
        it stays readable on top of a selection. Read at paint time, so the
        host only has to repaint() when the current row changes. */
    std::function<bool (const juce::String& rowId)> rowHighlighted;

    // === Toolbar visibility ===============================================

    void setShowSearch (bool on) { showSearch = on; resized(); }
    void setShowViews (bool on)  { showViews = on; resized(); }

    /** Shown centred in the empty row area while the list has no visible
        rows. The host supplies user-facing text (already localized). */
    void setEmptyText (const juce::String& text)
    {
        if (emptyText == text)
            return;
        emptyText = text;
        repaint();
    }

    // === Selection ==========================================================

    void setMultipleSelectionEnabled (bool on)
    {
        if (multipleSelectionEnabled == on)
            return;
        multipleSelectionEnabled = on;
        table.setMultipleSelectionEnabled (on);
        // Switching back to the default single-row mode keeps the active row
        // rather than leaving an invalid multi-row selection in the table.
        if (! on && table.getNumSelectedRows() > 1)
        {
            const auto keep = primarySelectedId();
            juce::StringArray ids;
            if (keep.isNotEmpty())
                ids.add (keep);
            applySelectionByIds (ids, keep, true);
        }
    }

    bool isMultipleSelectionEnabled() const noexcept
    {
        return multipleSelectionEnabled;
    }

    /** Select by stable id. With multi-selection enabled this is the
        single-select programmatic door: it collapses the selection to `id`.
        An absent id clears the selection. */
    void selectRowById (const juce::String& id, bool ensureVisible = false)
    {
        for (int i = 0; i < (int) visible.size(); ++i)
            if (visible[(size_t) i]->id == id)
            {
                if (multipleSelectionEnabled)
                {
                    juce::StringArray ids;
                    ids.add (id);
                    applySelectionByIds (ids, id, true);
                }
                else
                {
                    table.selectRow (i, false, ensureVisible);
                }
                return;
            }
        table.deselectAllRows();
    }

    /** Programmatically select rows by stable id (the multi-selection
        door). Ids that are not currently visible are ignored. `primaryId`
        becomes the active row; when it is empty or not selected, the first
        selected id is used. With notify=false this stays silent, which is
        what hosts want when they restore a selection after rebuilding rows. */
    void selectRowsByIds (const juce::StringArray& ids,
                          const juce::String& primaryId = juce::String(),
                          bool notify = false)
    {
        applySelectionByIds (ids, primaryId, notify);
    }

    /** Clear every selected row; notify=true reports the empty selection to
        onSelectionChanged (onSelection is not called for an empty selection,
        matching its historical single-row behaviour). */
    void clearSelection (bool notify = false)
    {
        applySelectionByIds (juce::StringArray(), juce::String(), notify);
    }

    /** Stable id of the row at a SOURCE index (pre-proxy position in the
        last setRows() vector), or "" when out of range. Lets hosts map a
        legacy absolute index (e.g. a playing-take scan) onto the proxy. */
    juce::String rowIdAtSourceIndex (int sourceIndex) const
    {
        return (sourceIndex >= 0 && sourceIndex < (int) rows.size())
            ? rows[(size_t) sourceIndex].id : juce::String();
    }

    /** Source index (last setRows() position) of a stable id, or -1. */
    int sourceIndexOf (const juce::String& id) const
    {
        for (int i = 0; i < (int) rows.size(); ++i)
            if (rows[(size_t) i].id == id)
                return i;
        return -1;
    }

    /** Row count of the underlying ListBox (visible rows scroll the same). */
    void setRowHeight (int h) { table.setRowHeight (h); }

    /** Text size for the ROW cells and the progress %, without touching the
        row heights: a host whose window reads larger (the Settings window)
        sets the same factor it gives its LookAndFeel's header font. 1.0 is
        the shipped size, so every existing caller paints identical pixels.
        The table HEADER is a juce::TableHeaderComponent and takes its font
        from the LookAndFeel, not from here - a host that scales one scales
        the other (the Settings window does both). */
    void setTextScale (float s)
    {
        const float clamped = juce::jlimit (0.75f, 2.0f, s);
        if (juce::exactlyEqual (textScale, clamped))
            return;
        textScale = clamped;
        repaint();
    }

    /** Force the table to rebuild visible components (state icons...). */
    void updateRows() { table.updateContent(); }

    /** Repaint one visible row without rebuilding components. */
    void repaintRow (int visibleIndex) { table.repaintRow (visibleIndex); }

    /** Visible index -> stable id ("" when out of range). */
    juce::String rowIdAt (int visibleIndex) const
    {
        return visibleRowId (visibleIndex);
    }

    /** Every selected row's stable id, in visible-row order. */
    juce::StringArray selectedIds() const
    {
        juce::StringArray ids;
        for (int i = 0; i < table.getNumSelectedRows(); ++i)
        {
            const int r = table.getSelectedRow (i);
            if (r >= 0 && r < (int) visible.size())
                ids.addIfNotAlreadyThere (visible[(size_t) r]->id);
        }
        return ids;
    }

    /** The active row: the one the last gesture selected (Ctrl-click) or the
        anchor of a Shift range. Falls back to the first selected row only when
        the table reports no last row (e.g. after a programmatic restore). */
    juce::String primarySelectedId() const
    {
        const int r = table.getLastRowSelected();
        if (r >= 0 && r < (int) visible.size())
            return visible[(size_t) r]->id;
        return {};
    }

    /** Backwards-compatible name for the active row. In the default single-
        selection mode it is the same value as before; multi-selection hosts
        should normally use selectedIds() + primarySelectedId(). */
    juce::String selectedId() const
    {
        return primarySelectedId();
    }

    // === State accessors (hosts persist sort/view/search) =====================

    int sortColumnId() const noexcept
    {
        return table.getHeader().getSortColumnId();
    }
    bool sortForwards() const noexcept
    {
        return table.getHeader().isSortedForwards();
    }
    int activeViewIndex() const noexcept { return activeView; }
    juce::String searchText() const { return searchBox.getText(); }

    // === Host callbacks =======================================================

    std::function<void (const juce::String& rowId)> onSelection;
    /** Multi-selection host callback: every selected stable id + the active
        row (empty when nothing is selected). Fires for user gestures and for
        programmatic selectRowsByIds/clearSelection calls made with notify. */
    std::function<void (const juce::StringArray& rowIds,
                        const juce::String& primaryId)> onSelectionChanged;
    std::function<void (const juce::String& rowId)> onDoubleClick;
    std::function<void (const juce::String& rowId, int actionId)> onAction;
    std::function<void (int columnId, bool forwards)> onSortChanged;
    std::function<void (int viewIndex)> onViewChanged;
    std::function<void (const juce::String& text)> onSearchChanged;
    /** Right-click on a row (e.g. context menu). Coordinates are local
        to the DataList. */
    std::function<void (const juce::String& rowId, juce::Point<int> pos)> onRightClick;

    /** Turns a row into a DRAG SOURCE.

        Return the payload `rowId` should carry, or a void var to leave the
        row un-draggable. The gesture is JUCE's own (see the
        getDragSourceDescription override), so the platform threshold, the
        selection rules and the drag image are the list's, not a
        reimplementation of them.

        The drag carries the SELECTED row, and a multi-row selection drags
        nothing rather than silently narrowing to the first row - which is
        the one behaviour a host cannot guess from this signature. */
    std::function<juce::var (const juce::String& rowId)> rowDragSourceDescription;

    /** Multi-row-capable drag source. When set it handles EVERY row drag,
        single or not, and receives the dragged rows' stable ids in visible
        order (without duplicates); rowDragSourceDescription is then unused.
        This is the door for a multi-selection dragged as one payload. */
    std::function<juce::var (const juce::StringArray& rowIds)>
        rowsDragSourceDescription;

    // === Drop target (opt-in) ==============================================
    // The list accepts internal drags when rowsDropped is set (and, when
    // dragSourceAccepted is set, only those its host accepts). While a drag
    // hovers it paints an accent insertion line between rows, scrolls the
    // viewport when the pointer rests in the top/bottom edge zone, and hands
    // the host the insertion SLOT (0..visibleRowCount, measured in the
    // CURRENT visible order) on drop. The host owns the model change; the
    // list owns only the gesture chrome, so one implementation serves
    // cross-list drops and same-list reordering alike.

    /** Acceptance predicate for the opt-in drop target (null = accept any
        drag whenever rowsDropped is set). */
    std::function<bool (const juce::DragAndDropTarget::SourceDetails& details)>
        dragSourceAccepted;

    /** Drop handler. insertionIndex is computed from the drop point in the
        visible row order BEFORE the host changes its model: 0 = before the
        first row, visibleRowCount = after the last. */
    std::function<void (const juce::DragAndDropTarget::SourceDetails& details,
                        int insertionIndex)> rowsDropped;

    bool isInterestedInDragSource (const SourceDetails& details) override
    {
        if (rowsDropped == nullptr)
            return false;
        return dragSourceAccepted != nullptr ? dragSourceAccepted (details) : true;
    }

    /** Hide the drag image while over the list: the insertion line says
        where the drop lands, and the floating snapshot would cover rows. */
    bool shouldDrawDragImageWhenOver() override { return false; }

    void itemDragEnter (const SourceDetails& details) override
    {
        dropActive = true;
        lastDropPoint = details.localPosition;
        updateDropIndicator();
    }

    void itemDragMove (const SourceDetails& details) override
    {
        lastDropPoint = details.localPosition;
        updateDropIndicator();
    }

    void itemDragExit (const SourceDetails&) override { clearDropState(); }

    void itemDropped (const SourceDetails& details) override
    {
        const int insertionIndex = dropInsertionIndexForPoint (details.localPosition);
        clearDropState();
        if (insertionIndex >= 0 && rowsDropped != nullptr)
            rowsDropped (details, insertionIndex);
    }

    /** Insertion slot for a point in DataList coordinates (-1 when the point
        is outside the table: over the toolbar is not a row position). */
    int dropInsertionIndexForPoint (juce::Point<int> pointInDataList) const
    {
        if (! table.getBounds().contains (pointInDataList - table.getPosition()))
            return -1;
        auto* vp = table.getViewport();
        if (vp == nullptr || table.getRowHeight() <= 0)
            return 0;
        const int count = (int) visible.size();
        if (count == 0)
            return 0;
        const auto vpPoint = vp->getLocalPoint (this, pointInDataList);
        const int contentY = vpPoint.y + vp->getViewPositionY();
        if (contentY <= 0)
            return 0;
        const int rowH = table.getRowHeight();
        return juce::jlimit (0, count, (contentY + rowH / 2) / rowH);
    }

    /** Full refresh (e.g. progress ticks): re-runs the proxy + repaints. */
    void refresh() { applyProxy(); }

    void resized() override
    {
        auto b = getLocalBounds();
        if (showSearch || showViews)
        {
            auto bar = b.removeFromTop (30);
            bar.removeFromBottom (4);
            if (showViews)
                viewBox.setBounds (bar.removeFromLeft (170).reduced (0, 2));
            if (showSearch)
            {
                bar.removeFromLeft (6);
                searchBox.setBounds (bar.reduced (0, 2));
            }
        }
        else
        {
            searchBox.setBounds ({});
            viewBox.setBounds ({});
        }
        table.setBounds (b);
        // Table geometry changed: re-glue the grip overlays to the rows.
        refreshGripOverlays();
    }

    // === Grip drag (transparent overlay per visible row) ====================
    // The overlay (see below) owns BOTH the hover cursor AND the drag
    // gesture: it sits ON TOP of JUCE's RowComponents, hit-tests ONLY the
    // grip slot rect, and forwards nothing else (selection/clicks on the
    // rest of the row behave exactly as before). The old viewport-listener
    // + setMouseCursor approaches are REMOVED: proven dead (rows on top
    // impose their own cursor, listeners never see hover).

    /** Arm a grip drag for a visible row (called by the overlay). */
    void armGripDrag (int visibleRow, const juce::MouseEvent&)
    {
        gripDragArmed = false;
        int gripSlot = -1;
        for (int s = 0; s < (int) actions.size(); ++s)
            if (actions[(size_t) s].shape == IconButton::Shape::grip)
            { gripSlot = s; break; }
        if (gripSlot < 0 || visibleRow < 0
            || visibleRow >= (int) visible.size())
            return;
        gripDragArmed = true;
        gripDragArmedRow = visibleRow;
        gripDragArmedSlot = gripSlot;
    }

    /** Continue a grip drag (called by the overlay). */
    void dragGrip (int visibleRow, const juce::MouseEvent& e)
    {
        juce::ignoreUnused (visibleRow);
        if (! gripDragArmed || gripFilesForRow == nullptr)
            return;
        if (e.getDistanceFromDragStart() < 8)
            return;                            // dead zone before the drag
        gripDragArmed = false;
        // Resolve AT DRAG TIME from the CURRENT row id (never captured).
        const int row = gripDragArmedRow;
        if (row < 0 || row >= (int) visible.size())
            return;
        const auto files = gripFilesForRow (visible[(size_t) row]->id);
        if (files.isEmpty())
            return;
        // allowMove = true: the DAW may import/move the file natively.
        // NOTE: blocks until the native OLE drag loop ends on Windows.
        juce::DragAndDropContainer::performExternalDragDropOfFiles (
            files, true, this);
    }

    // === Test hooks (also used by the smoke test) =============================

    int visibleRowCount() const noexcept { return (int) visible.size(); }
    juce::String visibleRowId (int index) const
    {
        return (index >= 0 && index < (int) visible.size())
            ? visible[(size_t) index]->id : juce::String();
    }
    void setSearchText (const juce::String& t)
    {
        searchBox.setText (t, juce::dontSendNotification);
        applyProxy();
    }
    void selectView (int index)
    {
        activeView = juce::jlimit (0, (int) views.size() - 1, index);
        viewBox.setSelectedId (activeView + 1, juce::dontSendNotification);
        applyProxy();
    }
    void sortBy (int columnId, bool forwards)
    {
        rememberSelectionForProxyRebuild();
        table.getHeader().setSortColumnId (columnId, forwards);
        // setSortColumnId notifies asynchronously (tableSortOrderChanged ->
        // sortOrderChanged -> applyProxy); mirror it NOW so headless and
        // synchronous callers observe the new order immediately.
        applyProxy();
    }

private:
    static constexpr int actionColumnId = 0x5da7; // "data" leet; id 0 forbidden
    static constexpr int actionSlotPx = 24;

    int actionWidth() const noexcept { return (int) actions.size() * actionSlotPx; }

    // (actionSlotAt REMOVED: geometry now comes from getCellPosition per
    // visible row in refreshGripOverlays - no manual row math.)

    bool hasGripAction() const noexcept
    {
        for (const auto& a : actions)
            if (a.shape == IconButton::Shape::grip)
                return true;
        return false;
    }

    void applyProxy()
    {
        // Multi-selection is identity-based: remember the selected ids and
        // the active id before the visible row vector is rebuilt. Search,
        // view filters and sorting must never move a selection to whatever
        // row happens to occupy the old index.
        juce::StringArray keepIds;
        juce::String keepPrimary;
        if (multipleSelectionEnabled)
        {
            if (! pendingSelectionIds.isEmpty()
                || pendingSelectionPrimary.isNotEmpty())
            {
                keepIds = pendingSelectionIds;
                keepPrimary = pendingSelectionPrimary;
            }
            else
            {
                keepIds = selectedIds();
                keepPrimary = primarySelectedId();
            }
        }
        visible.clear();
        const juce::String query = searchBox.getText().trim().toLowerCase();
        for (auto& r : rows)
        {
            if (activeView >= 0 && activeView < (int) views.size()
                && views[(size_t) activeView].match
                && ! views[(size_t) activeView].match (r))
                continue;
            if (query.isNotEmpty())
            {
                bool hit = false;
                for (const auto& [col, text] : r.cells)
                    if (text.toLowerCase().contains (query)) { hit = true; break; }
                if (! hit && ! r.id.toLowerCase().contains (query))
                    continue;
            }
            visible.push_back (&r);
        }
        const int sortCol = table.getHeader().getSortColumnId();
        if (sortCol != 0 && sortCol != actionColumnId)
        {
            const bool fwd = table.getHeader().isSortedForwards();
            // Stable order: ties fall back to the stable row id so rows
            // with EQUAL sort keys (e.g. several "downloading NN%" /
            // "queued #N" statuses, or an empty Progress column) never
            // jump around on refresh. Without this, every progress tick
            // rebuilds the rows and std::sort freely permutes equal
            // keys - the downloading row visibly hops while it downloads.
            std::stable_sort (visible.begin(), visible.end(),
                [&] (const Row* a, const Row* b)
                {
                    int cmp = 0;
                    if (comparer != nullptr)
                        cmp = comparer (*a, *b, sortCol);
                    else
                        cmp = compareDefault (*a, *b, sortCol);
                    if (cmp == 0)
                        cmp = a->id.compareIgnoreCase (b->id);
                    return fwd ? (cmp < 0) : (cmp > 0);
            });
        }
        if (multipleSelectionEnabled)
        {
            pendingSelectionIds.clear();
            pendingSelectionPrimary.clear();
            pendingSelectedId.clear();
            selectionCallbackSuppressed = true;
            table.updateContent();
            selectionCallbackSuppressed = false;
            applySelectionByIds (keepIds, keepPrimary, false);
            // Filtering can remove a selected row; rebuilding rows with the
            // same ids must not spam the host with a selection event.
            if (selectedIds() != keepIds || primarySelectedId() != keepPrimary)
                notifySelectionChanged();
            refreshGripOverlays();
            return;
        }
        // Restore the selection on the same id when it is still visible.
        const juce::String keep = pendingSelectedId.isNotEmpty()
            ? pendingSelectedId : selectedId();
        table.updateContent();
        pendingSelectedId.clear();
        if (keep.isNotEmpty())
            selectRowByIdSilent (keep);
        // Row geometry changed (new rows, sort, filter): rebuild the grip
        // overlays so cursor + drag stay glued to the grip slots.
        refreshGripOverlays();
    }

    static int compareDefault (const Row& a, const Row& b, int columnId)
    {
        const auto textFor = [columnId] (const Row& r)
        {
            auto it = r.cells.find (columnId);
            return it != r.cells.end() ? it->second : juce::String();
        };
        const juce::String ta = textFor (a), tb = textFor (b);
        // Numeric-aware: full-string doubles compare numerically, anything
        // else falls back to case-insensitive text.
        char* endA = nullptr; char* endB = nullptr;
        const double va = std::strtod (ta.toRawUTF8(), &endA);
        const double vb = std::strtod (tb.toRawUTF8(), &endB);
        if (ta.isNotEmpty() && endA != nullptr && *endA == '\0'
            && tb.isNotEmpty() && endB != nullptr && *endB == '\0')
        {
            if (va < vb) return -1;
            if (va > vb) return 1;
            return 0;
        }
        return ta.compareIgnoreCase (tb);
    }

    void selectRowByIdSilent (const juce::String& id)
    {
        for (int i = 0; i < (int) visible.size(); ++i)
            if (visible[(size_t) i]->id == id)
            {
                table.selectRow (i, false, false);
                return;
            }
    }

    int visibleIndexOf (const juce::String& id) const
    {
        for (int i = 0; i < (int) visible.size(); ++i)
            if (visible[(size_t) i]->id == id)
                return i;
        return -1;
    }

    void rememberSelectionForProxyRebuild()
    {
        if (multipleSelectionEnabled)
        {
            pendingSelectionIds = selectedIds();
            pendingSelectionPrimary = primarySelectedId();
        }
        else
        {
            pendingSelectedId = selectedId();
        }
    }

    void notifySelectionChanged()
    {
        if (selectionCallbackSuppressed)
            return;
        const auto ids = selectedIds();
        const auto primary = primarySelectedId();
        if (onSelectionChanged != nullptr)
            onSelectionChanged (ids, primary);
        // Legacy callback: same contract as before. It is not called when
        // the selection is empty; multi-selection hosts use the pair above.
        if (onSelection != nullptr && primary.isNotEmpty())
            onSelection (primary);
    }

    void applySelectionByIds (const juce::StringArray& ids,
                              const juce::String& requestedPrimary,
                              bool notify)
    {
        juce::StringArray wanted;
        for (const auto& id : ids)
            if (! wanted.contains (id) && visibleIndexOf (id) >= 0)
                wanted.add (id);
        auto primary = requestedPrimary;
        if (primary.isEmpty() || ! wanted.contains (primary))
            primary = wanted.isEmpty() ? juce::String() : wanted[0];
        if (! multipleSelectionEnabled && wanted.size() > 1)
        {
            wanted.clear();
            if (primary.isNotEmpty())
                wanted.add (primary);
        }

        const bool wasSuppressed = selectionCallbackSuppressed;
        selectionCallbackSuppressed = true;
        table.setSelectedRows (juce::SparseSet<int>(), juce::dontSendNotification);
        // Add every non-primary row first and the primary last: JUCE's
        // lastRowSelected is the Shift anchor and the active row the host
        // highlights as current.
        for (const auto& id : wanted)
            if (id != primary)
            {
                const int index = visibleIndexOf (id);
                if (index >= 0)
                    table.selectRow (index, true, false);
            }
        if (primary.isNotEmpty())
        {
            const int index = visibleIndexOf (primary);
            if (index >= 0)
                table.selectRow (index, true, false);
        }
        selectionCallbackSuppressed = wasSuppressed;
        if (notify)
            notifySelectionChanged();
    }

    // --- TableListBoxModel ---

    int getNumRows() override { return (int) visible.size(); }

    void paintRowBackground (juce::Graphics& g, int rowNumber, int w, int h,
                             bool rowIsSelected) override
    {
        g.fillAll (rowIsSelected ? accentSoft() : bgPanel());
        const bool highlighted = rowHighlighted != nullptr
            && rowNumber >= 0 && rowNumber < (int) visible.size()
            && rowHighlighted (visible[(size_t) rowNumber]->id);
        if (highlighted)
        {
            g.setColour (accent().withAlpha (0.16f));
            g.fillRect (0, 0, w, h);
            g.setColour (accent());
            g.fillRect (0, 0, 3, h);
        }
    }

    /** Empty-state sentence + the drop insertion line, painted above the
        rows (the indicator must stay visible over selected/dragged rows). */
    void paintOverChildren (juce::Graphics& g) override
    {
        auto* vp = table.getViewport();
        if (vp == nullptr)
            return;
        const auto area = getLocalArea (vp, vp->getLocalBounds());
        if (area.isEmpty())
            return;
        if (visible.empty() && emptyText.isNotEmpty())
        {
            g.setColour (textDim());
            g.setFont (scaled (ebs::fontHint()));
            g.drawFittedText (emptyText, area.reduced (10, 8),
                              juce::Justification::centred, 4);
        }
        if (dropIndicator >= 0 && rowsDropped != nullptr)
        {
            const int count = (int) visible.size();
            int y = area.getY();
            if (count > 0)
            {
                const int idx = juce::jlimit (0, count, dropIndicator);
                const auto row = idx < count
                    ? table.getRowPosition (idx, true)
                    : table.getRowPosition (count - 1, true);
                y = (idx < count ? row.getY() : row.getBottom())
                    + table.getY() - 1;
            }
            y = juce::jlimit (area.getY(), area.getBottom() - 2, y);
            g.setColour (accent());
            g.fillRect (area.getX(), y, area.getWidth(), 2);
        }
    }

    void paintCell (juce::Graphics& g, int rowNumber, int columnId,
                    int w, int h, bool /*selected*/) override
    {
        if (rowNumber < 0 || rowNumber >= (int) visible.size())
            return;
        const Row& r = *visible[(size_t) rowNumber];

        if (columnId == actionColumnId)
        {
            // Per-row action buttons (hit-tested in cellClicked).
            const juce::String rowId = r.id;
            int x = 2;
            for (const auto& a : actions)
            {
                juce::Rectangle<float> box ((float) x + 2.0f, 2.0f, 20.0f,
                                            (float) h - 4.0f);
                juce::Colour tint;
                if (actionColour != nullptr)
                    tint = actionColour (rowId, a.actionId);
                auto shape = a.shape;
                if (actionShapeOverride != nullptr)
                    shape = actionShapeOverride (rowId, a.actionId, shape);
                const bool filled = actionFilled != nullptr
                    ? actionFilled (rowId, a.actionId) : true;
                paintActionGlyph (g, shape, box,
                                  tint.isTransparent() ? textDim() : tint,
                                  filled);
                x += actionSlotPx;
            }
            juce::ignoreUnused (w);
            return;
        }

        auto it = r.cells.find (columnId);
        const juce::String text = it != r.cells.end() ? it->second
                                                      : juce::String();
        if (r.progress >= 0.0 && columnId == r.progressColumnId)
        {
            // Dedicated Progress-column look: an inset track with a filled
            // portion + the percent text on top (reads as a progress bar,
            // not as a tinted text cell).
            if (r.progressIsBar)
            {
                const float frac = juce::jlimit (0.0f, 1.0f,
                                                 (float) r.progress);
                const auto track = juce::Rectangle<float> (
                    6.0f, (float) h * 0.5f - 5.0f,
                    (float) w - 12.0f, 10.0f);
                g.setColour (bgDark());
                g.fillRoundedRectangle (track, 5.0f);
                g.setColour (panelBorder());
                g.drawRoundedRectangle (track, 5.0f, 1.0f);
                if (frac > 0.0f)
                {
                    g.setColour (accent());
                    g.fillRoundedRectangle (
                        track.withWidth (track.getWidth() * frac), 5.0f);
                }
                g.setColour (ebs::text());
                g.setFont (scaled (ebs::fontHint()));
                g.drawText (juce::String (juce::roundToInt (frac * 100.0f))
                                + "%",
                            6, 0, w - 12, h,
                            juce::Justification::centred, true);
                return;
            }
            const float frac = juce::jlimit (0.0f, 1.0f, (float) r.progress);
            g.setColour (accent().withAlpha (0.30f));
            g.fillRect (0, 0, (int) (w * frac), h);
        }
        g.setColour (ebs::text());
        g.setFont (scaled (ebs::fontBody()));
        g.drawText (text, 6, 0, w - 12, h,
                    juce::Justification::centredLeft, true);
    }

    /** The row/header font at this host's text scale; 1.0 returns the font
        itself, so the shipped pixels do not move. */
    juce::Font scaled (const juce::Font& f) const
    {
        return juce::exactlyEqual (textScale, 1.0f)
                   ? f : f.withHeight (f.getHeight() * textScale);
    }

    void paintActionGlyph (juce::Graphics& g, IconButton::Shape shape,
                           juce::Rectangle<float> box, juce::Colour colour,
                           bool filledStar = true)
    {
        // Glyphs stay pixel-identical to IconButton widgets through the
        // shared renderer (SVG-sourced lock/menu/refresh/hand included).
        g.setColour (colour);
        const auto glyphBox = box.withSizeKeepingCentre (10.0f, 10.0f);
        g.fillPath (IconButton::glyphPath (shape, glyphBox, filledStar,
                                           false, 10.0f));
    }

    /** Row drag, by JUCE's own route.

        juce::TableListBox's RowComp inherits
        ComponentWithListRowMouseBehaviours (juce_ListBox.cpp), which is what
        turns a drag over a row into a call to this model virtual - the
        TableListBox's own .cpp has no mouse code at all, which is what makes
        it look dead when you grep for it. Overriding the virtual is therefore
        the supported route: it keeps JUCE's threshold, its row selection
        rules and its drag image.

        JUCE passes every selected row (the SparseSet is a list of ranges, so
        ids are read through operator[]). rowsDragSourceDescription receives
        the whole set; the historical single-row callback only answers a
        one-row drag. */
    juce::var getDragSourceDescription (const juce::SparseSet<int>& rows) override
    {
        juce::StringArray ids;
        for (int i = 0; i < rows.size(); ++i)
        {
            const int row = rows[i];
            if (row >= 0 && row < (int) visible.size())
                ids.addIfNotAlreadyThere (visible[(size_t) row]->id);
        }
        if (ids.isEmpty())
            return {};
        if (rowsDragSourceDescription != nullptr)
            return rowsDragSourceDescription (ids);
        if (rowDragSourceDescription != nullptr && ids.size() == 1)
            return rowDragSourceDescription (ids[0]);
        return {};
    }

    juce::Component* refreshComponentForCell (int rowNumber, int columnId,
        bool /*isRowSelected*/, juce::Component* existing) override
    {
        if (cellComponentProvider == nullptr
            || rowNumber < 0 || rowNumber >= (int) visible.size())
        {
            delete existing;
            return nullptr;
        }
        return cellComponentProvider (columnId, visible[(size_t) rowNumber]->id,
                                      existing);
    }

    void cellClicked (int rowNumber, int columnId,
                      const juce::MouseEvent& e) override
    {
        if (rowNumber < 0 || rowNumber >= (int) visible.size())
            return;
        const juce::String rowId = visible[(size_t) rowNumber]->id;
        if (e.mods.isRightButtonDown() && onRightClick != nullptr)
        {
            if (multipleSelectionEnabled)
            {
                // Standard context-menu rule: a right-click inside the
                // selection keeps it; one on another row selects that row.
                if (! table.isRowSelected (rowNumber))
                    table.selectRow (rowNumber, false, true);
            }
            else
                table.selectRow (rowNumber, false, false);
            onRightClick (rowId, e.getEventRelativeTo (this).getPosition());
            return;
        }
        if (columnId == actionColumnId)
        {
            // Which action slot? Coordinates are relative to the row.
            // cellClicked fires on mouse-down AND mouse-up: only the UP
            // (a real click, or a down+up coalesced into one with a zero
            // drag distance) triggers the action. A drag that STARTED on
            // a grip slot suppresses the click: the drag was already
            // handed to the OS on mouse-move (see the table listener).
            const auto cellRect = table.getCellPosition (columnId, rowNumber,
                                                         false);
            const int slot = (e.x - cellRect.getX()) / actionSlotPx;
            if (slot < 0 || slot >= (int) actions.size())
                return;
            if (gripDragArmed && gripDragArmedRow == rowNumber
                && gripDragArmedSlot == slot
                && actions[(size_t) slot].shape
                       == IconButton::Shape::grip)
                return;                        // was a grip drag: no click
            if (e.getDistanceFromDragStart() != 0
                || e.mouseWasDraggedSinceMouseDown())
                return;                        // dragged elsewhere: no click
            if (onAction != nullptr)
                onAction (rowId, actions[(size_t) slot].actionId);
            return;
        }
        // JUCE's RowComponent has already applied the modifier gesture
        // (Ctrl toggle, Shift range) before calling cellClicked. Applying it
        // a second time here would flip a Ctrl-click back off and break
        // multi-selection, so the historical extra call stays single-mode.
        if (! multipleSelectionEnabled)
            table.selectRowsBasedOnModifierKeys (rowNumber, e.mods, false);
    }

    void cellDoubleClicked (int rowNumber, int /*columnId*/,
                            const juce::MouseEvent&) override
    {
        if (rowNumber >= 0 && rowNumber < (int) visible.size()
            && onDoubleClick != nullptr)
            onDoubleClick (visible[(size_t) rowNumber]->id);
    }

    void selectedRowsChanged (int lastRowSelected) override
    {
        pendingSelectedId.clear();
        pendingSelectionIds.clear();
        pendingSelectionPrimary.clear();
        if (selectionCallbackSuppressed)
            return;
        const juce::String primary = (lastRowSelected >= 0
                                         && lastRowSelected < (int) visible.size())
            ? visible[(size_t) lastRowSelected]->id
            : primarySelectedId();
        if (onSelectionChanged != nullptr)
            onSelectionChanged (selectedIds(), primary);
        if (onSelection != nullptr && primary.isNotEmpty())
            onSelection (primary);
    }

    void sortOrderChanged (int newSortColumnId, bool isForwards) override
    {
        rememberSelectionForProxyRebuild();
        applyProxy();
        if (onSortChanged != nullptr)
            onSortChanged (newSortColumnId, isForwards);
    }

    // === Grip cursor (transparent overlay per visible row) =================
    // Why an overlay: the rows are JUCE-owned RowComponents sitting ON TOP
    // of the viewport, so viewport/table mouse listeners never see hover
    // (proven: mouseEnter/mouseMove + setMouseCursor had zero effect), and
    // TableListBoxModel has NO getMouseCursorForRow hook (only the plain
    // ListBoxModel does - verified in juce_ListBox.h:179, C3668 proven).
    // Polling setMouseCursor on the viewport/table also failed: JUCE
    // queries the cursor on the TOP component (the RowComp, NormalCursor).
    // So each visible row gets a transparent MouseListener overlay carrying
    // the DraggingHandCursor over the grip slot rect. The overlay paints
    // NOTHING (fully transparent, non-opaque) and forwards clicks to the
    // table (cellClicked/action logic untouched) - it only owns the cursor
    // and the drag-arming gesture.
    struct GripOverlay : public juce::Component
    {
        DataList* owner = nullptr;
        int row = -1, gripX = 0, gripW = 0;   // grip slot rect (row-local)

        GripOverlay (DataList* o, int r) : owner (o), row (r)
        {
            setInterceptsMouseClicks (true, false);   // self only, not children
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        }

        // Hit-test: ONLY the grip slot rect is clickable (cursor shows);
        // everywhere else the overlay is invisible to the mouse and the
        // row underneath behaves exactly as before (selection, clicks...).
        bool hitTest (int x, int /*y*/) override
        {
            return x >= gripX && x < gripX + gripW;
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (owner != nullptr)
                owner->armGripDrag (row, e);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (owner != nullptr)
                owner->dragGrip (row, e);
        }
    };

    /** Rebuild the grip overlays after any layout/row change: one overlay
        per visible row, positioned over the action cell's grip slot. */
    void refreshGripOverlays()
    {
        // Drop previous overlays (OwnedArray delete = remove from parent).
        gripOverlays.clear();
        if (! hasGripAction())
            return;
        const int rowH = table.getRowHeight();
        if (rowH <= 0)
            return;
        int gripSlot = -1;
        for (int s = 0; s < (int) actions.size(); ++s)
            if (actions[(size_t) s].shape == IconButton::Shape::grip)
            { gripSlot = s; break; }
        if (gripSlot < 0)
            return;
        for (int r = 0; r < (int) visible.size(); ++r)
        {
            const auto cell = table.getCellPosition (actionColumnId, r, true);
            if (cell.isEmpty())
                continue;                    // row off-screen: no overlay
            auto* ov = new GripOverlay (this, r);
            gripOverlays.add (ov);
            table.addAndMakeVisible (ov);    // on top of the rows
            ov->setBounds (cell);
            // Row-local grip rect: the slot slice of the action cell.
            ov->gripX = gripSlot * actionSlotPx;
            ov->gripW = actionSlotPx;
            ov->toFront (false);
        }
    }

    void listWasScrolled() override { refreshGripOverlays(); }

    // (Unused symmetry helper REMOVED: TableListBoxModel has no cursor
    // hook - C3668. The live path is pollGripCursor() above.)

    juce::String getCellTooltip (int rowNumber, int columnId) override
    {
        if (rowNumber < 0 || rowNumber >= (int) visible.size())
            return {};
        const Row& r = *visible[(size_t) rowNumber];
        if (columnId == actionColumnId)
        {
            // Action slot under the cursor? Coordinates unknown here, so
            // report all slot tooltips joined (JUCE has no per-pixel hook).
            juce::String t;
            for (const auto& a : actions)
            {
                if (a.tooltip.isNotEmpty())
                {
                    if (t.isNotEmpty()) t << " | ";
                    t << a.tooltip;
                }
            }
            return t.isNotEmpty() ? t : r.tooltip;
        }
        if (r.tooltip.isNotEmpty())
            return r.tooltip;
        auto it = r.cells.find (columnId);
        return it != r.cells.end() ? it->second : juce::String();
    }

    // === Test hooks (smoke test only) ===================================

public:
    int actionColumnIdForTest() const noexcept { return actionColumnId; }
    juce::TableListBoxModel* modelForTest() noexcept { return this; }
    juce::Rectangle<int> actionCellBoundsForTest (int visibleRow) const
    {
        return table.getCellPosition (actionColumnId, visibleRow, false);
    }
    /** Drive JUCE's own modifier-click gesture (Ctrl toggle, Shift range) so
        the headless smoke test exercises the same selection path as a real
        row mouse click. */
    void selectRowWithModifiersForTest (int visibleRow, int modifierFlags,
                                        bool isMouseUp = false)
    {
        table.selectRowsBasedOnModifierKeys (
            visibleRow, juce::ModifierKeys (modifierFlags), isMouseUp);
    }
    int dropIndicatorIndexForTest() const noexcept { return dropIndicator; }
    bool dropActiveForTest() const noexcept { return dropActive; }
    juce::Viewport* viewportForTest() noexcept { return table.getViewport(); }
    void dropAutoScrollTickForTest() { timerCallback(); }

private:
    /** Recompute the insertion line for the last drag point and arm or disarm
        the edge auto-scroll timer. */
    void updateDropIndicator()
    {
        const int index = dropInsertionIndexForPoint (lastDropPoint);
        if (index != dropIndicator)
        {
            dropIndicator = index;
            repaint();
        }
        updateDropAutoScroll();
    }

    /** Start the timer only while the pointer rests in a viewport edge zone
        AND there is room to scroll that way. */
    void updateDropAutoScroll()
    {
        bool wanted = false;
        if (dropActive)
        {
            if (auto* vp = table.getViewport())
            {
                const auto p = vp->getLocalPoint (this, lastDropPoint);
                if (vp->getLocalBounds().contains (p)
                    && vp->getViewedComponent() != nullptr)
                {
                    const int maxY = juce::jmax (
                        0, vp->getViewedComponent()->getHeight() - vp->getHeight());
                    const int y = vp->getViewPositionY();
                    if (p.y < dropAutoScrollEdge)
                        wanted = y > 0;
                    else if (p.y > vp->getHeight() - dropAutoScrollEdge)
                        wanted = y < maxY;
                }
            }
        }
        if (wanted) { if (! isTimerRunning()) startTimer (50); }
        else if (isTimerRunning()) stopTimer();
    }

    void clearDropState()
    {
        dropActive = false;
        stopTimer();
        lastDropPoint = {};
        if (dropIndicator != -1)
        {
            dropIndicator = -1;
            repaint();
        }
    }

    /** Timer: a pointer held still in the edge zone still scrolls (JUCE only
        sends drag moves on mouse motion, so the list has to drive this). */
    void timerCallback() override
    {
        if (! dropActive)
        {
            stopTimer();
            return;
        }
        auto* vp = table.getViewport();
        auto* viewed = vp != nullptr ? vp->getViewedComponent() : nullptr;
        if (vp == nullptr || viewed == nullptr)
        {
            stopTimer();
            return;
        }
        const auto p = vp->getLocalPoint (this, lastDropPoint);
        int delta = 0;
        if (vp->getLocalBounds().contains (p))
        {
            if (p.y < dropAutoScrollEdge)
                delta = -dropAutoScrollStep;
            else if (p.y > vp->getHeight() - dropAutoScrollEdge)
                delta = dropAutoScrollStep;
        }
        if (delta == 0)
        {
            stopTimer();
            return;
        }
        const int maxY = juce::jmax (0, viewed->getHeight() - vp->getHeight());
        const int oldY = vp->getViewPositionY();
        const int newY = juce::jlimit (0, maxY, oldY + delta);
        if (newY == oldY)
        {
            stopTimer();
            return;
        }
        vp->setViewPosition (vp->getViewPositionX(), newY);
        updateDropIndicator();
    }

    // === Members ===

    static constexpr int dropAutoScrollEdge = 24;
    static constexpr int dropAutoScrollStep = 18;
    bool dropActive = false;
    int dropIndicator = -1;
    juce::Point<int> lastDropPoint;
    juce::String emptyText;

    std::vector<Column> columns;
    std::vector<View> views;
    std::vector<Action> actions;
    float textScale = 1.0f;
    std::vector<Row> rows;
    std::vector<const Row*> visible;
    int activeView = 0;
    bool showSearch = true, showViews = true;
    bool multipleSelectionEnabled = false;
    bool selectionCallbackSuppressed = false;
    juce::String pendingSelectedId; // selection kept across re-sorts
    juce::StringArray pendingSelectionIds;
    juce::String pendingSelectionPrimary;
    // Grip-drag arming (mouse-down slot -> mouse-move past dead zone).
    bool gripDragArmed = false;
    int gripDragArmedRow = -1, gripDragArmedSlot = -1;
    // Transparent per-row cursor/drag overlays (owned here, parented to
    // the table so they float above JUCE's RowComponents).
    juce::OwnedArray<GripOverlay> gripOverlays;

    ClearableEditor searchBox;
    juce::ComboBox viewBox;
    juce::TableListBox table { "DataList", this };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DataList)
};

} // namespace ebs
