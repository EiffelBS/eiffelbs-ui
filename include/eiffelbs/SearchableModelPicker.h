// SearchableModelPicker.h
// eiffelbs-ui - a labelled picker that opens a FILTERABLE, GROUPED, SCROLLABLE
// list in a CallOut.
//
// Copyright (C) 2026 EiffelBS. Licensed under AGPLv3.
//
#pragma once
/*
 * SearchableModelPicker.h - ONE searchable model picker for the Engine frames
 * and the chat input's Model row (idea #162 phase 2, author decision 6=A:
 * "searchable model pickers in the Engine frames - audiocpp first").
 *
 * WHY: a flat juce::ComboBox does not scale to hundreds of audiocpp packages /
 * OT-serve models. The picker keeps a combo's FOOTPRINT (same row height, same
 * bgDark + panelBorder + chevron look) but opens a CallOutBox carrying a search
 * field, a filtered list and an "N of M" footer. Enter picks the first (or the
 * highlighted) match, Escape closes with NO selection, a click outside simply
 * dismisses it. A disabled picker never opens.
 *
 * GROUPING + SCROLL (author report 2026-10-26 - "la liste n'est plus scrollable
 * bien qu'il y ait plus de 90 modèles possibles", and the provider grouping was
 * lost to a second per-row column): setItems() takes an optional parallel
 * `groups` array, one provider label per model. A header row opens each run of
 * same-group models (the old chat list's language: uppercase, dim, never
 * selectable), typing a provider narrows to ITS rows, headers follow their
 * models (a header shows when at least one of its rows matches), the popup is a
 * real scrolling view - a scrollbar and the wheel move through every row, and
 * opening scrolls to the CURRENT model. Hosts that pass no groups get exactly
 * the old flat list.
 *
 * The public contract is deliberately ComboBox-shaped, so an Engine frame can
 * swap one in without touching its editor wiring:
 *
 *     ebs::SearchableModelPicker picker;
 *     picker.setItems (ids, labels, details);      // details optional
 *     picker.setSelectedId (id, /*notify* / false);
 *     picker.setTextWhenNothingSelected ("(built-in)");
 *     picker.onChange = [] (const juce::String& id) { ... };
 *
 * Matching is case-insensitive over the label, the id, the detail line AND the
 * group name, so "audio8" and "q8" both narrow a long catalog. A setItems() that
 * no longer contains the selected id CLEARS the selection without firing onChange
 * (a host repopulating from a refresh must not be told the user picked something).
 *
 * ASCII source (repo convention).
 */
#include <juce_gui_basics/juce_gui_basics.h>
#include <eiffelbs/eiffelbs.h>
#include <functional>
#include <cmath>
#include <vector>

namespace ebs
{

class SearchableModelPicker : public juce::Component,
                              public juce::SettableTooltipClient
{
public:
    SearchableModelPicker() = default;

    ~SearchableModelPicker() override
    {
        // The CallOutBox owns the popup content; drop our pointer first so a
        // late dismissal cannot call back into a destroyed picker.
        if (popup != nullptr)
            popup->owner = nullptr;
        closePopup (false);
    }

    // === Data =============================================================
    /** `groups` is an optional parallel array: the provider label for each
        model, in ids order. When it covers every row, runs of same-group
        models get a header between them (never selectable) and typing a
        provider narrows to its rows. Pass no groups = the flat list as before. */
    void setItems (const juce::StringArray& newIds,
                   const juce::StringArray& newLabels,
                   const juce::StringArray& newDetails = {},
                   const juce::StringArray& newGroups = {})
    {
        ids = newIds;
        labels = newLabels;
        details = newDetails;
        groups = newGroups;
        // The selected id must still exist: a refresh that dropped it clears
        // the selection SILENTLY (the host is repopulating, not the user).
        if (selectedIdValue.isNotEmpty() && ! ids.contains (selectedIdValue))
            selectedIdValue.clear();
        searchText.clear();
        highlighted = 0;
        applyFilter();
        if (popup != nullptr)
        {
            popup->updateScroll();
            popup->repaint();
        }
        repaint();
    }

    void setSelectedId (const juce::String& id, bool notify = false)
    {
        if (selectedIdValue == id)
            return;
        selectedIdValue = ids.contains (id) ? id : juce::String();
        highlighted = 0;
        repaint();
        if (notify && onChange != nullptr)
            onChange (selectedIdValue);
    }

    juce::String selectedId() const { return selectedIdValue; }

    void setTextWhenNothingSelected (const juce::String& text)
    {
        placeholder = text;
        repaint();
    }
    juce::String getTextWhenNothingSelected() const { return placeholder; }

    /** INSTALLED-ONLY mode (SFX uses it): only ids listed via setInstalledIds
        are eligible - unusable rows are not shown at all, instead of being
        greyed out (the picker has no disabled-item concept). */
    void setInstalledOnly (bool on)
    {
        installedOnly = on;
        searchText.clear();
        highlighted = 0;
        hoveredIndex = -1;
        applyFilter();
        repaint();
    }
    bool isInstalledOnly() const { return installedOnly; }

    /** The hint the popup's search field shows when it is empty. A host that lists
        templates, prompts, voices or takes names its OWN nouns here; the default
        keeps model wording for every existing consumer. */
    void setSearchHint (const juce::String& hint)
    {
        if (searchHintText == hint)
            return;
        searchHintText = hint;
        if (popup != nullptr)
        {
            popup->refreshSearchField();
            popup->repaint();
        }
    }

    /** The line the list paints when nothing matches. Same host-language rule as
        setSearchHint, same default, so an existing consumer sees exactly what it saw before. */
    void setEmptyStateText (const juce::String& text)
    {
        if (emptyStateTextValue == text)
            return;
        emptyStateTextValue = text;
        if (popup != nullptr)
            popup->repaint();
    }

    /** Gate seams for the host-named wording: what the setters stored. */
    juce::String searchHint() const      { return searchHintText; }
    juce::String emptyStateText() const  { return emptyStateTextValue; }

    /** How many rows the popup shows before it scrolls (headers included).
        The default is 10, which every existing model catalog keeps; a host
        whose list reads better taller (chat templates, a short catalog with
        categories) raises it for the NEXT open - an open popup keeps its
        size until it is reopened. Clamped to 4..24 so a popup can never be
        smaller than its search row or taller than the available screen. */
    /** The popup's height at `rows` visible rows. ONE definition: the
        CallOutBox asks for it, and the resize handle clamps with it, so a
        dragged popup can never disagree with the one that opens. */
    static int popupHeightForRows (int rows, int footerRows = 1)
    {
        return kPopupHeaderH + juce::jmax (1, rows) * kPopupRowH
             + juce::jmax (1, footerRows) * kPopupFooterH + kPopupPad;
    }

    static constexpr int kPopupRowH    = 24;
    static constexpr int kPopupFooterH = 18;
    static constexpr int kPopupHeaderH = 36;   // top grip band + search row + gap
    static constexpr int kPopupPad     = 8;    // resized()'s reduced(4) x2

    /** The popup's resize GRIPS: the left/right and top strips share one
        width, the bottom strip is slightly taller because that is the edge a
        reader grabs most. The clamp bounds are the same for every open
        gesture, so a dragged popup can never leave the size range a new popup
        is born in. */
    static constexpr int kPopupGripW      = 6;
    static constexpr int kPopupBottomGripH = 8;
    static constexpr int kPopupMinW       = 240;
    static constexpr int kPopupMaxW       = 900;

    /** A CORNER accepts the pointer over this square, measured from the very
        corner. It is deliberately larger than a strip: 6x6 px is a hard
        mouse target, and the corners sit where no row can be clicked (the
        rows start below the top strip and stop above the footer block). */
    static constexpr int kPopupCornerGrip = 12;

    /** The popup's eight resize ZONES. Every edge resizes on its AXIS and a
        corner resizes BOTH at once, so a reader can widen the popup for a
        long model label and add rows for a tall catalog in one gesture.
        Corners are reported FIRST: within the corner square the two axes are
        both live, and reporting one edge would silently drop the other. */
    enum class PopupResizeZone
    {
        none, top, bottom, left, right,
        topLeft, topRight, bottomLeft, bottomRight
    };

    /** Which resize zone a popup of `width` x `height` reports for a
        window-local point. Pure geometry: the popup and this self-test read
        the SAME function. */
    static PopupResizeZone popupResizeZoneAt (juce::Point<int> p,
                                              int width, int height)
    {
        if (p.x <= kPopupCornerGrip && p.y <= kPopupCornerGrip)
            return PopupResizeZone::topLeft;
        if (p.x >= width - kPopupCornerGrip && p.y <= kPopupCornerGrip)
            return PopupResizeZone::topRight;
        if (p.x <= kPopupCornerGrip && p.y >= height - kPopupCornerGrip)
            return PopupResizeZone::bottomLeft;
        if (p.x >= width - kPopupCornerGrip && p.y >= height - kPopupCornerGrip)
            return PopupResizeZone::bottomRight;
        if (p.y <= kPopupGripW)                 return PopupResizeZone::top;
        if (p.y >= height - kPopupBottomGripH)  return PopupResizeZone::bottom;
        if (p.x <= kPopupGripW)                 return PopupResizeZone::left;
        if (p.x >= width - kPopupGripW)         return PopupResizeZone::right;
        return PopupResizeZone::none;
    }

    /** The pointer for a zone: the edge cursors stay one-axis, the corners
        carry the DIAGONAL cursor, which is what tells a reader the gesture
        resizes both dimensions at once. */
    static juce::MouseCursor popupResizeCursorFor (PopupResizeZone zone)
    {
        switch (zone)
        {
            case PopupResizeZone::top:
            case PopupResizeZone::bottom:      return juce::MouseCursor::UpDownResizeCursor;
            case PopupResizeZone::left:
            case PopupResizeZone::right:       return juce::MouseCursor::LeftRightResizeCursor;
            case PopupResizeZone::topLeft:     return juce::MouseCursor::TopLeftCornerResizeCursor;
            case PopupResizeZone::topRight:    return juce::MouseCursor::TopRightCornerResizeCursor;
            case PopupResizeZone::bottomLeft:  return juce::MouseCursor::BottomLeftCornerResizeCursor;
            case PopupResizeZone::bottomRight: return juce::MouseCursor::BottomRightCornerResizeCursor;
            default:                           return juce::MouseCursor::NormalCursor;
        }
    }

    /** The size a drag asks for, from the zone it started in and the distance
        from the drag start. GROWING FROM THE TOP is the whole point for a
        picker near the bottom of the screen, so the vertical delta is
        inverted there; a corner applies BOTH its axes. Pure maths, clamped
        exactly like the live popup, so the two cannot drift. */
    static juce::Point<int> popupResizedSizeFor (PopupResizeZone zone,
                                                 int startW, int startH,
                                                 int dx, int dy)
    {
        const bool left   = zone == PopupResizeZone::left
                         || zone == PopupResizeZone::topLeft
                         || zone == PopupResizeZone::bottomLeft;
        const bool right  = zone == PopupResizeZone::right
                         || zone == PopupResizeZone::topRight
                         || zone == PopupResizeZone::bottomRight;
        const bool top    = zone == PopupResizeZone::top
                         || zone == PopupResizeZone::topLeft
                         || zone == PopupResizeZone::topRight;
        const bool bottom = zone == PopupResizeZone::bottom
                         || zone == PopupResizeZone::bottomLeft
                         || zone == PopupResizeZone::bottomRight;
        int w = startW;
        int h = startH;
        if (left)        w = startW - dx;
        else if (right)  w = startW + dx;
        if (top)         h = startH - dy;
        else if (bottom) h = startH + dy;
        return { juce::jlimit (kPopupMinW, kPopupMaxW, w),
                 juce::jlimit (popupHeightForRows (4),
                               popupHeightForRows (24), h) };
    }

    /** ALPHABETICAL ordering - the DEFAULT for every picker in the app.

        A list a reader browses is searched by name, so the order must be the
        one the names have, not the one a catalogue happened to load in. A host
        that genuinely curates an order (a "recommended" section pinned first)
        turns it OFF with setAlphabetical(false); that is the exception and it
        has to be written down at the call site.

        Groups stay together and their order stays the one the host declared:
        the sort happens INSIDE each group, so a header never moves and a run
        never splits. Ungrouped rows form their own leading run and are sorted
        the same way, which is what keeps a sentinel row like "default" where
        the host put it (first). */
    void setAlphabetical (bool on)
    {
        if (alphabetical == on)
            return;
        alphabetical = on;
        applyFilter();
        if (popup != nullptr)
        {
            popup->updateScroll();
            popup->repaint();
        }
        repaint();
    }
    bool isAlphabetical() const noexcept { return alphabetical; }

    void setMaxVisibleRows (int rows)
    {
        viewRowsLimit = juce::jlimit (4, 24, rows);
    }
    int maxVisibleRows() const { return viewRowsLimit; }

    /** Mark which ids the caller considers installed/eligible. Only consulted
        when setInstalledOnly(true) is in force. */
    void setInstalledIds (const juce::StringArray& idsThatAreInstalled)
    {
        installedIds = idsThatAreInstalled;
        applyFilter();
        repaint();
    }

    /** Fine link pinned at the BOTTOM of the popup ("Manage models..."): fires
        the same callback the frame's own link does, and closes the popup. Shown
        only when set. */
    std::function<void()> onManageModels;

    /** The label the component paints right now (selected label, or the
        placeholder when nothing is selected). Gate seam: proves what the
        reader sees without a screenshot. */
    juce::String displayText() const
    {
        if (selectedIdValue.isEmpty())
            return placeholder;
        const int index = ids.indexOf (selectedIdValue);
        return index >= 0 && index < labels.size() ? labels[index]
                                                   : selectedIdValue;
    }

    // === Combo-compatible accessors ======================================
    // The Engine frames expose control-API helpers written against
    // juce::ComboBox (item count, item text, selected index). These keep those
    // helpers working over the picker's ONE array (no second list).
    int itemCount() const { return ids.size(); }
    juce::String itemIdAt (int index) const
    {
        return index >= 0 && index < ids.size() ? ids[index] : juce::String();
    }
    juce::String itemLabelAt (int index) const
    {
        if (index < 0 || index >= ids.size())
            return {};
        return index < labels.size() && labels[index].isNotEmpty()
                   ? labels[index] : ids[index];
    }
    int selectedIndex() const
    {
        return selectedIdValue.isEmpty() ? -1 : ids.indexOf (selectedIdValue);
    }
    /** Select by row index (control-API path): silent by default, because the
        caller runs its own switch handler afterwards. */
    void selectItemIndex (int index, bool notify = false)
    {
        if (index >= 0 && index < ids.size())
            setSelectedId (ids[index], notify);
    }

    /** Picker -> host: the reader picked this id (never fired by setItems or
        setSelectedId(id, false)). */
    std::function<void (const juce::String&)> onChange;

    // === Component ========================================================
    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (! isEnabled() ? ebs::bgDark().darker (0.08f)
                      : hover   ? ebs::bgDark().brighter (0.07f)
                                : ebs::bgDark());
        g.fillRoundedRectangle (b, 5.0f);
        g.setColour (hover && isEnabled() ? ebs::accent().withAlpha (0.40f)
                                          : ebs::panelBorder());
        g.drawRoundedRectangle (b, 5.0f, 1.0f);

        auto row = getLocalBounds().reduced (7, 0);
        const auto chevronArea = row.removeFromRight (16);
        const auto text = displayText();
        g.setColour (! isEnabled() ? ebs::textDim().withAlpha (0.55f)
                                   : selectedIdValue.isNotEmpty() ? ebs::text()
                                                                  : ebs::textDim());
        if (getTooltip() != text)
            setTooltip (text);   // the full text, unseen when ellipsised
        g.setFont (ebs::fontHint());
        g.drawText (text, row, juce::Justification::centredLeft, true);
        g.setColour (! isEnabled() ? ebs::textDim().withAlpha (0.4f)
                                   : ebs::accent());
        const auto glyph = chevronArea.withSizeKeepingCentre (10, 10).toFloat();
        g.fillPath (ebs::IconButton::glyphPath (
            ebs::IconButton::Shape::chevronDown, glyph, true, false, 10.0f));
    }

    void mouseEnter (const juce::MouseEvent&) override
    {
        hover = true;
        repaint();
    }
    void mouseExit (const juce::MouseEvent&) override
    {
        hover = false;
        repaint();
    }
    void mouseDown (const juce::MouseEvent&) override
    {
        if (! isEnabled())
            return;                     // a disabled picker never opens
        if (openState)
            closePopup (false);
        else
            openPopup();
    }
    void enablementChanged() override
    {
        if (! isEnabled())
            closePopup (false);
        repaint();
    }

    /** Open the picker's OWN popup anchored to ANOTHER component. A menu
        button that shows the chosen model and effort (ModelMenuButton) embeds
        this list without drawing a second picker face, so the two surfaces
        share ONE list implementation. */
    void openPopupFor (juce::Component* anchor)
    {
        if (! isEnabled())
            return;
        anchorComponent = anchor;
        openPopup();
    }

    // === TEST SEAMS =======================================================
    // A headless gate cannot click a CallOutBox; these drive the SAME state and
    // dispatch the same code paths the real popup uses.
    void openForTest()            { if (isEnabled()) openPopup(); }
    void closeForTest()           { closePopup (false); }
    void setSearchForTest (const juce::String& text)
    {
        searchText = text;
        highlighted = 0;
        applyFilter();
        if (popup != nullptr)
        {
            popup->updateScroll();
            popup->repaint();
        }
        repaint();
    }
    int visibleIdCountForTest() const   { return (int) filtered.size(); }
    juce::String idAtForTest (int index) const
    {
        return index >= 0 && index < (int) filtered.size()
                   ? ids[filtered[(size_t) index]] : juce::String();
    }
    juce::StringArray labelsForTest() const
    {
        juce::StringArray out;
        for (int index : filtered)
            if (index >= 0 && index < labels.size())
                out.add (labels[index]);
        return out;
    }
    void selectIndexForTest (int index)
    {
        if (index < 0 || index >= (int) filtered.size())
            return;
        pick (filtered[(size_t) index]);
    }
    void pressEnterForTest()            { pressEnter(); }
    bool popupOpenForTest() const       { return openState; }
    juce::String footerTextForTest() const { return footerText(); }
    /** Hover highlight seam: the SAME state the popup paints for the pointer
        row (mouseMove calls setHoveredRow, mouseExit clears it). */
    int hoveredIndexForTest() const     { return hoveredIndex; }
    void hoverRowForTest (int visibleIndex)
    {
        setHoveredRow (visibleIndex);
    }
    void clearHoverForTest()            { setHoveredRow (-1); }
    /** Optional FOOTER pickers (the take lists' "group by"): short labels
        painted on the footer row; a click reports the index and the host
        rebuilds its groups. Left-aligned, next to the count. */
    void setFooterOptions (const juce::StringArray& labels, int active,
                           std::function<void (int)> picked = {})
    {
        footerOptionLabels = labels;
        footerOptionActive = active;
        footerOptionPicked = std::move (picked);
        if (popup != nullptr)
            popup->repaint();
    }

    /** EXTRA filter rows ABOVE the footer line: one row per dimension
        (family, quantization...). Each carries its own chip set and active
        index, so two filters can narrow one list without a dialog. A row is
        chips only - the link and the count stay on the footer line. */
    struct FilterRow
    {
        juce::StringArray labels;
        int active = 0;
        std::function<void (int)> picked;
    };

    /** TAG-DRIVEN filters: the host supplies one map of values per item
        (task, language, quantization, "fits my gpu"...) plus the dimensions
        it wants offered. The picker derives the chips, keeps one active value
        per dimension, and filters its OWN rows - no rebuild callback, so two
        dimensions compose by construction instead of by the host re-deriving
        the list twice.

        A dimension whose values do not split the list is not offered, and a
        value that disappears from the catalogue falls back to "All".

        FAMILY is deliberately NOT one of these: on a long list it is a wall
        of chips. It belongs in the list as GROUP HEADERS (setItems' groups),
        where the search already narrows by typing a family name. */
    void setItemTags (std::vector<std::map<juce::String, juce::String>> perItem,
                      const juce::StringArray& dimensions)
    {
        itemTags = std::move (perItem);
        tagDimensions = dimensions;
        refreshTagRows();
    }

    /** Test hook: apply a chip pick exactly as a click does. */
    void pickTagFilterForTest (const juce::String& dimension,
                               const juce::String& value)
    {
        tagFilters[dimension] = value;
        refreshTagRows();
        applyFilter();
    }

    /** The value currently filtering `dimension` ("All" when unfiltered). */
    juce::String tagFilterFor (const juce::String& dimension) const
    {
        const auto it = tagFilters.find (dimension);
        return it == tagFilters.end() ? juce::String ("All") : it->second;
    }

    void setFilterRows (std::vector<FilterRow> rows)
    {
        filterRows = std::move (rows);
        repaint();
    }

    /** Rows the popup must reserve under the list (extra rows + the line). */
    int footerRowCount() const { return 1 + (int) filterRows.size(); }

    /** Rectangles the footer options would occupy at `width` (tests). */
    std::vector<juce::Rectangle<int>> footerOptionRectsForTest (int width) const
    {
        std::vector<juce::Rectangle<int>> rects;
        int x = 4;
        for (const auto& label : footerOptionLabels)
        {
            const int w = (int) std::ceil (textWidthOf (label)) + 16;
            rects.push_back ({ x, 0, w, 18 });
            x += w + 2;
        }
        juce::ignoreUnused (width);
        return rects;
    }

    /** Rows eligible after the installed-only filter (the footer's Y). */
    int eligibleCountForTest() const    { return (int) eligible.size(); }
    /** Label of the row at VISIBLE index `i` (header rows answer ""). */
    juce::String labelForTest (int visibleIndex) const
    {
        if (visibleIndex < 0 || visibleIndex >= (int) display.size())
            return {};
        const int item = display[(size_t) visibleIndex].idIndex;
        if (item < 0)
            return {};
        return item < labels.size() ? labels[item] : ids[item];
    }
    /** The bottom "Manage models..." link: present only when the callback set. */
    bool manageLinkVisibleForTest() const { return onManageModels != nullptr; }
    void clickManageLinkForTest()       { activateManageLink(); }
    /** Hover state of that link (the popup paints it brighter + tinted). */
    bool manageLinkHoveredForTest() const { return manageHovered; }
    void setManageHoveredForTest (bool on) { setManageHovered (on); }
    /** Footer geometry seams: the link sits LEFT of the "X of Y" count on the
        SAME 18 px row (the gate asserts the two rectangles never overlap).
        Computed from the shared layout helper, so no window is needed. */
    juce::Rectangle<int> manageLinkBoundsForTest() const
    {
        juce::Rectangle<int> link, count;
        layoutFooterRow ({ 0, 0, juce::jmax (0, getWidth() - 8), kFooterRowH },
                         onManageModels != nullptr, link, count);
        return link;
    }
    juce::Rectangle<int> footerCountBoundsForTest() const
    {
        juce::Rectangle<int> link, count;
        layoutFooterRow ({ 0, 0, juce::jmax (0, getWidth() - 8), kFooterRowH },
                         onManageModels != nullptr, link, count);
        return count;
    }
    /** The named empty state the popup shows when nothing matches, in the host's words. */
    juce::String emptyStateForTest() const
    {
        return filtered.empty() ? emptyStateTextValue : juce::String();
    }

    // === Grouping + scroll seams =========================================
    // The author's report was about the LIST the reader sees: headers per
    // provider, and every row reachable. These prove both headlessly - the
    // popup geometry needs no window for them (the open-time view is a pure
    // function of the filtered rows, and the scrollbar range follows).
    int displayRowCountForTest() const { return (int) display.size(); }
    int headerCountForTest() const
    {
        int n = 0;
        for (const auto& e : display)
            if (e.isHeader())
                ++n;
        return n;
    }
    bool rowIsHeaderForTest (int row) const
    {
        return row >= 0 && row < (int) display.size()
                 && display[(size_t) row].isHeader();
    }
    juce::String rowHeaderTextForTest (int row) const
    {
        if (row < 0 || row >= (int) display.size())
            return {};
        return display[(size_t) row].header;
    }
    /** Rows the popup shows at open (headers included), and how far its view
        can scroll below them: > 90 models MUST give a non-zero range, that is
        the whole complaint ("la liste n'est plus scrollable"). */
    int viewRowsForTest() const
    {
        return juce::jmin (viewRowsLimit,
                           juce::jmax (1, (int) display.size()));
    }
    int scrollRangeForTest() const
    {
        return juce::jmax (0, (int) display.size() - viewRowsForTest());
    }
    /** The row the keyboard highlight sits on right now. */
    int highlightedForTest() const
    {
        return filtered.empty() ? -1
                                : juce::jlimit (0, (int) filtered.size() - 1,
                                                highlighted);
    }
    /** The DISPLAY row (headers counted) of the keyboard highlight: opening
        with a current model lands ON that model's run. */
    int highlightDisplayRowForTest() const
    {
        return displayRowOfModel (highlightedForTest());
    }
    /** Offscreen render of the popup list - the SAME component the CallOutBox
        paints on screen, so the gate counts ink in header rows and can prove a
        90-model catalog is a real scrolling view. */
    void paintPopupForTest (juce::Graphics& g, int width)
    {
        PopupContent content (this);
        const int rows = viewRowsForTest();
        content.setSize (width, popupHeightForRows (rows));
        content.paintEntireComponent (g, true);
    }

    // === Bar + wheel harness ==========================================
    /** A headless PopupContent with a real resized() and NO window: the bar's
        state is readable from disk tests, so 'is there a scrollbar' and 'what
        does one notch move' are PROVED, not eyeballed. */
    void openHeadlessPopupForTest()
    {
        if (popup == nullptr)
        {
            auto* content = new PopupContent (this);
            content->setSize (360, popupHeightForRows (viewRowsForTest()));
            popup = content;   // SafePointer mirrors the live popup, as openPopup does
        }
    }
    void closeHeadlessPopupForTest()
    {
        if (auto* p = popup.getComponent())
            delete p;   // ~PopupContent calls popupClosed, which drops the pointer
    }
    bool barVisibleForTest() const
    {
        return popup != nullptr && popup->scroll.isVisible();
    }
    int barThumbLengthForTest() const
    {
        return popup == nullptr ? 0 : (int) popup->scroll.getCurrentRangeSize();
    }
    double barUpperForTest() const
    {
        return popup == nullptr ? 0.0 : popup->scroll.getRangeLimit().getEnd();
    }
    int scrollOffsetForTest() const
    {
        return popup != nullptr ? popup->offset : -1;
    }
    /** Pixel position of the window (smooth scrolling seam): between two row
        positions while a glide is in flight. */
    double scrollPixelsForTest() const
    {
        return popup != nullptr ? popup->scrollPixels : 0.0;
    }
    /** Advance one 60 Hz animation tick (headless smoke). */
    void animateScrollForTest()
    {
        if (popup != nullptr)
            popup->timerCallback();
    }

    void wheelScrollForTest (double deltaY)
    {
        if (popup == nullptr)
            return;
        juce::MouseWheelDetails d;   // JUCE 8 carries ONLY deltaX / deltaY
        d.deltaX = 0.0f;
        d.deltaY = (float) deltaY;   // Windows reports one notch as 3.0
        // JUCE 8 MouseEvent takes the input source BY VALUE with every field explicit.
        const juce::MouseEvent ev (juce::Desktop::getInstance().getMainMouseSource(),
                                   {18.0f, 60.0f}, juce::ModifierKeys(), 1.0f,
                                   0.0f, 0.0f, 0.0f, 0.0f, popup.getComponent(),
                                   popup.getComponent(), juce::Time(),
                                   {18.0f, 60.0f}, juce::Time(), 1, false);
        popup->mouseWheelMove (ev, d);
    }

private:
    /** Width of `text` at the picker font, measured with GlyphArrangement (the
        Font::getStringWidth helper is deprecated in this JUCE build). */
    static float textWidthOf (const juce::String& text)
    {
        juce::GlyphArrangement glyphs;
        glyphs.addLineOfText (ebs::fontHint(), text, 0.0f, 0.0f);
        return glyphs.getBoundingBox (0, -1, true).getWidth();
    }

    static constexpr int kFooterRowH = 18;

    /** The ONE footer layout: "Manage models..." CENTRED on the row, "X of Y"
        right-aligned over the same 18 px row (author preference 2026-10-26;
        it used to sit on the left). Shared by the popup and the seams. */
    static void layoutFooterRow (juce::Rectangle<int> footerRow,
                                 bool manageVisible,
                                 juce::Rectangle<int>& linkOut,
                                 juce::Rectangle<int>& countOut)
    {
        linkOut = {};
        countOut = footerRow;
        if (! manageVisible || footerRow.isEmpty())
            return;
        const int linkW = juce::jmin (
            footerRow.getWidth() - 60,
            (int) std::ceil (textWidthOf ("Manage models...")) + 16);
        linkOut = footerRow.withSizeKeepingCentre (juce::jmax (0, linkW),
                                                   footerRow.getHeight());
        countOut = footerRow;
    }

    /** One row of the popup list: a provider header (never picked) or one of
        its models - the old chat list's language, restored. */
    struct RowEntry
    {
        juce::String header;   // non-empty => provider header row for a run
        int idIndex = -1;      // index into ids, for model rows
        bool isHeader() const { return header.isNotEmpty(); }
    };

    // === State ============================================================
    juce::StringArray ids, labels, details, groups;
    juce::StringArray installedIds;   // eligibility set (installed-only mode)
    juce::StringArray footerOptionLabels;   // optional footer pickers
    std::vector<FilterRow> filterRows;       // optional filter rows (family, quant...)
    std::vector<std::map<juce::String, juce::String>> itemTags;
    juce::StringArray tagDimensions;
    std::map<juce::String, juce::String> tagFilters;
    int               footerOptionActive = -1;
    std::function<void (int)> footerOptionPicked;
    juce::String selectedIdValue;
    juce::String placeholder;
    juce::String searchText;
    std::vector<int> eligible;   // rows left after the installed-only filter
    std::vector<int> filtered;   // indices into ids, current search applied
    std::vector<RowEntry> display;   // filtered + header runs, popup order
    int highlighted = 0;
    int hoveredIndex = -1;       // visible row under the pointer (-1 = none)
    bool manageHovered = false;  // pointer over the bottom "Manage models..." link
    bool installedOnly = false;
    bool hover = false;
    bool openState = false;

    /** The popup wording, host-named. Defaults keep every existing consumer exactly as
        before (model catalogs); the assistant's template list speaks templates. */
    juce::String searchHintText = "Search models...", emptyStateTextValue = "no models available";
    int viewRowsLimit = 10;   // rows shown at open; setMaxVisibleRows raises it
    bool alphabetical = true;   // the app-wide default

    /** One chip row per TAG DIMENSION, values in first-seen order with "All"
        first. The picked callback only moves this picker's own state: the
        rows are already here. */
    void refreshTagRows()
    {
        std::vector<FilterRow> rows;
        for (const auto& dim : tagDimensions)
        {
            juce::StringArray values { "All" };
            for (const auto& tags : itemTags)
            {
                const auto it = tags.find (dim);
                if (it != tags.end() && it->second.isNotEmpty())
                    values.addIfNotAlreadyThere (it->second);
            }
            // A ROW THAT SEPARATES NOTHING IS NOT SHOWN. "All" plus one real
            // value is not a choice: a single row, or a catalogue whose
            // weights are all f32, has nothing to narrow, and a filter that
            // cannot change the list is noise. Two real values (three
            // including "All") is the floor.
            if (values.size() <= 2)
            {
                tagFilters[dim] = "All";
                continue;
            }
            auto& active = tagFilters[dim];
            if (! values.contains (active))
                active = "All";
            rows.push_back ({ values, values.indexOf (active),
                [this, dim, values] (int picked)
                {
                    tagFilters[dim] = values[juce::jlimit (0, values.size() - 1,
                                                           picked)];
                    refreshTagRows();
                    applyFilter();
                    if (popup != nullptr)
                    {
                        popup->updateScroll();
                        popup->repaint();
                    }
                    repaint();
                } });
        }
        filterRows = std::move (rows);
        repaint();
    }

    void applyFilter()
    {
        eligible.clear();
        filtered.clear();
        for (int i = 0; i < ids.size(); ++i)
        {
            // INSTALLED-ONLY: a row the caller did not mark is not eligible at
            // all - it is not listed, and it is not counted in the footer.
            if (installedOnly && ! installedIds.contains (ids[i]))
                continue;
            // TAG DIMENSIONS: every active filter must match, on top of the
            // installed test - one skip is enough to hide the row.
            bool tagHit = true;
            for (const auto& [dim, want] : tagFilters)
            {
                if (want == "All")
                    continue;
                const std::map<juce::String, juce::String>* tags = nullptr;
                if (i < (int) itemTags.size())
                    tags = &itemTags[(size_t) i];
                const auto it = tags != nullptr ? tags->find (dim)
                                                : std::map<juce::String,
                                                           juce::String>::const_iterator {};
                if (tags == nullptr || it == tags->end() || it->second != want)
                {
                    tagHit = false;
                    break;
                }
            }
            if (! tagHit)
                continue;
            eligible.push_back (i);
        }
        const auto query = searchText.trim();
        const bool grouped = groups.size() == ids.size();
        for (const int i : eligible)
        {
            if (query.isNotEmpty())
            {
                const bool hit = ids[i].containsIgnoreCase (query)
                              || (i < labels.size()
                                      && labels[i].containsIgnoreCase (query))
                              || (i < details.size()
                                      && details[i].containsIgnoreCase (query))
                              // Typing a provider narrows to ITS rows - the
                              // old chat list matched on the group name, and
                              // with grouping the provider is no longer shown
                              // per row, so it MUST stay searchable.
                              || (grouped && i < groups.size()
                                      && groups[i].containsIgnoreCase (query));
                if (! hit)
                    continue;
            }
            filtered.push_back (i);
        }

        display.clear();
        // GROUPING IS BY GROUP, not by run: a host that lists
        // "audiocpp-native:stable_audio" and "audiocpp-cli:stable_audio" in two
        // places used to get TWO "STABLE_AUDIO" headers, which reads as two
        // different families. One header per distinct group, in the order the
        // first row of that group appeared; rows keep their relative order
        // (sorted when alphabetical is on).
        auto labelOf = [this] (int i)
        {
            return i >= 0 && i < labels.size() && labels[i].isNotEmpty()
                       ? labels[i] : ids[i];
        };
        auto byLabel = [&labelOf] (int a, int b)
        { return labelOf (a).compareIgnoreCase (labelOf (b)) < 0; };

        if (! grouped)
        {
            std::vector<int> flat (filtered.begin(), filtered.end());
            if (alphabetical && flat.size() > 1)
                std::stable_sort (flat.begin(), flat.end(), byLabel);
            for (const int i : flat)
                display.push_back (RowEntry{ {}, i });
            return;
        }

        // Bucket the eligible rows by group, remembering the order each group
        // first appeared. Ungrouped rows form the leading section.
        std::vector<int> ungrouped;
        std::vector<juce::String> groupOrder;
        std::map<juce::String, std::vector<int>> buckets;
        for (const int i : filtered)
        {
            const bool hasGroup = i < groups.size() && groups[i].isNotEmpty();
            if (! hasGroup)
            {
                ungrouped.push_back (i);
                continue;
            }
            auto it = buckets.find (groups[i]);
            if (it == buckets.end())
            {
                groupOrder.push_back (groups[i]);
                it = buckets.emplace (groups[i], std::vector<int> {}).first;
            }
            it->second.push_back (i);
        }
        auto emit = [&] (std::vector<int>& rows, const juce::String& header)
        {
            if (rows.empty())
                return;
            if (alphabetical && rows.size() > 1)
                std::stable_sort (rows.begin(), rows.end(), byLabel);
            if (header.isNotEmpty())
                display.push_back (RowEntry{ header, -1 });
            for (const int i : rows)
                display.push_back (RowEntry{ {}, i });
        };
        // ...and neither is a header over the ONLY group: with one distinct
        // family the title names nothing the list does not already say, and
        // it costs a row of height in every popup.
        //
        // The count is taken over the WHOLE list, not over the filtered view:
        // a search that narrows to one provider must still show that
        // provider's header, because the header says which one it is.
        juce::StringArray distinctGroups;
        for (const auto& g : groups)
            if (g.isNotEmpty())
                distinctGroups.addIfNotAlreadyThere (g);
        emit (ungrouped, {});
        const bool oneGroupOnly = distinctGroups.size() <= 1;
        for (auto& g : groupOrder)
            emit (buckets[g], oneGroupOnly ? juce::String() : g);

        if (highlighted >= (int) filtered.size())
            highlighted = juce::jmax (0, (int) filtered.size() - 1);
        if (hoveredIndex >= (int) display.size())
            hoveredIndex = -1;
    }

    /** The DISPLAY row of the model at position `modelPos` inside filtered
        (-1 = not listed). Header-inclusive mapping for highlight + scroll. */
    int displayRowOfModel (int modelPos) const
    {
        if (modelPos < 0 || modelPos >= (int) filtered.size())
            return -1;
        const int idIndex = filtered[(size_t) modelPos];
        for (int r = 0; r < (int) display.size(); ++r)
            if (display[(size_t) r].idIndex == idIndex)
                return r;
        return -1;
    }

    /** "X of Y": X = the rows listed right now (search applied), Y = the rows
        ELIGIBLE (installed-only applied, search NOT applied). Headers are not
        models and count in neither. The author saw "10 of 10" over 8 rows
        because Y used the raw setItems count. */
    juce::String footerText() const
    {
        return juce::String ((int) filtered.size()) + " of "
             + juce::String ((int) eligible.size());
    }

    void setHoveredRow (int visibleIndex)
    {
        const int clamped = visibleIndex >= 0 && visibleIndex < (int) display.size()
                                ? visibleIndex : -1;
        if (clamped == hoveredIndex)
            return;
        hoveredIndex = clamped;
        if (popup != nullptr)
            popup->repaint();
    }

    /** The popup's bottom link: close first (the box is modal), then ask the
        host - exactly like the frame's own link. */
    void activateManageLink()
    {
        if (onManageModels == nullptr)
            return;
        closePopup (false);
        onManageModels();
    }

    /** The link's hover state is owned by the picker (the popup only reports
        the pointer), so a test/caller can read it without the window. */
    void setManageHovered (bool on)
    {
        if (manageHovered == on)
            return;
        manageHovered = on;
        if (popup != nullptr)
        {
            popup->setMouseCursor (on ? juce::MouseCursor::PointingHandCursor
                                      : juce::MouseCursor::NormalCursor);
            popup->repaint();
        }
    }

    void pick (int itemIndex)
    {
        if (itemIndex < 0 || itemIndex >= ids.size())
            return;
        selectedIdValue = ids[itemIndex];
        repaint();
        closePopup (false);
        if (onChange != nullptr)
            onChange (selectedIdValue);
    }

    void pressEnter()
    {
        if (filtered.empty())
            return;
        const int index = juce::jlimit (0, (int) filtered.size() - 1, highlighted);
        pick (filtered[(size_t) index]);
    }

    // === The popup ========================================================
    /** The search field: a TextEditor subclass so Up/Down move the highlight
        before the editor's own newline handling sees the key. */
    struct SearchField : ebs::ClearableEditor
    {
        SearchableModelPicker* owner = nullptr;
        bool keyPressed (const juce::KeyPress& key) override
        {
            if (owner == nullptr)
                return juce::TextEditor::keyPressed (key);
            if (key == juce::KeyPress::upKey)
                return owner->moveHighlight (-1);
            if (key == juce::KeyPress::downKey)
                return owner->moveHighlight (1);
            if (key == juce::KeyPress::escapeKey)
            {
                owner->closePopup (false);
                return true;
            }
            if (key == juce::KeyPress::returnKey)
            {
                owner->pressEnter();
                return true;
            }
            return juce::TextEditor::keyPressed (key);
        }
    };

    /** The CallOutBox content: search field, GROUPED + SCROLLABLE filtered
        list ("X of Y" footer, named empty state). The rows are painted at the
        picker's own rhythm; a scrollbar and the wheel move the window through
        every row so a 90-model catalog is fully reachable. */
    struct PopupContent : juce::Component,
                          public juce::SettableTooltipClient,
                          private juce::ScrollBar::Listener,
                          private juce::Timer
    {
        SearchableModelPicker* owner = nullptr;
        SearchField search;
        juce::Rectangle<int> listArea, footerArea, filterArea, manageLinkArea,
                             footerCountArea, rowsBase;

        /** One filter row's rect inside filterArea. */
        juce::Rectangle<int> filterRowArea (int index) const
        {
            return filterArea.withTrimmedTop (kFooterH * index)
                             .withHeight (kFooterH);
        }

        /** The scrollbar reports moves through onValueChange (juce::ScrollBar
            has NO valueChanged() to override in JUCE 8). */
        juce::ScrollBar scroll { true };   // vertical

        int offset = 0;        // TARGET row skipped above the top edge
        // Smooth scrolling (author request 2026-10-29): the window is drawn at
        // a PIXEL position animated toward the target row, so a wheel notch
        // glides instead of jumping three rows. `offset` stays the target so
        // the keyboard, the bar and the tests keep their row contract.
        double scrollPixels = 0.0;
        double targetPixels = 0.0;
        double wheelAccum = 0.0;   // fractional wheel carry, in LINES per event

        explicit PopupContent (SearchableModelPicker* o) : owner (o)
        {
            search.owner = o;
            search.setFont (ebs::fontHint());
            search.setColour (juce::TextEditor::textColourId, ebs::text());
            search.setColour (juce::TextEditor::backgroundColourId, ebs::bgDark());
            search.setColour (juce::TextEditor::outlineColourId, ebs::panelBorder());
            // The host names the noun: templates / voices / prompts get their own hint,
            // model catalogs keep the default.
            search.setTextToShowWhenEmpty (o != nullptr ? o->searchHintText
                                                        : juce::String ("Search models..."),
                                           ebs::textDim());
            search.onTextChange = [this]
            {
                if (owner != nullptr)
                    owner->setSearchForTest (search.getText());
            };
            addAndMakeVisible (search);
            scroll.addListener (this);
            scroll.setRangeLimits (0.0, 0.0);
            // The default scrollbar colours are LIGHT-theme: on the popup's dark
            // panel the track and thumb vanish, which is what the author saw as
            // 'il n'y a pas de scrollbar'. Give the bar the popup's own theme.
            scroll.setColour (juce::ScrollBar::thumbColourId, ebs::accent().withAlpha (0.55f));
            scroll.setColour (juce::ScrollBar::trackColourId, ebs::bgDark());
            scroll.setVisible (false);
            addAndMakeVisible (scroll);
            // The height formula pays for resized()'s reduced(4) TOP AND BOTTOM
            // (8 px), or the window lands one row short and shows 9 rows.
            setSize (360, SearchableModelPicker::popupHeightForRows (
                              o != nullptr ? o->viewRowsLimit : kDefaultViewRows,
                              o != nullptr ? o->footerRowCount() : 1));
        }

        ~PopupContent() override
        {
            scroll.removeListener (this);
            if (owner != nullptr)
                owner->popupClosed (this);
        }

        void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override
        {
            setScrollOffset ((int) (newRangeStart + 0.5));
        }

        /** Re-read the host-named hint on construction and whenever setSearchHint changes it later. */
        void refreshSearchField()
        {
            search.setTextToShowWhenEmpty (owner != nullptr ? owner->searchHintText
                                                            : juce::String ("Search models..."),
                                           ebs::textDim());
        }

        static constexpr int kRowH = 24;
        static constexpr int kFooterH = 18;   // ONE row: link left, count right
        static constexpr int kDefaultViewRows = 10;   // rows shown at open

        /** The popup's own eight zones (corners included) come from the ONE
            geometry above, read by every pointer event. */
        SearchableModelPicker::PopupResizeZone zoneAt (const juce::MouseEvent& e) const
        {
            return SearchableModelPicker::popupResizeZoneAt (
                e.getPosition(), getWidth(), getHeight());
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (resizeZone == SearchableModelPicker::PopupResizeZone::none)
                return;
            // A corner moves BOTH axes in the same gesture; the maths lives in
            // the pure helper so the self-test proves the diagonal, not just
            // the two single-edge drags.
            const auto size = SearchableModelPicker::popupResizedSizeFor (
                resizeZone, resizeStartW, resizeStartH,
                e.getDistanceFromDragStartX(), e.getDistanceFromDragStartY());
            // ONLY the content is resized: juce::CallOutBox re-fits itself
            // from it (childBoundsChanged -> updatePosition), and it knows its
            // OWN border size. Resizing the box by hand with a guessed border
            // painted it one frame short, which is what made the bottom edge
            // vanish exactly while dragging it.
            setSize (size.x, size.y);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            resizeZone = SearchableModelPicker::PopupResizeZone::none;
        }

        /** Three ticks in the corner: the only sign that the edge is live. */
        void paintOverChildren (juce::Graphics& g) override
        {
            g.setColour (ebs::textDim().withAlpha (0.55f));
            const int x = getWidth() - 12, y = getHeight() - 4;
            for (int i = 0; i < 3; ++i)
                g.fillRect (x + i * 3, y - i * 3 - 2, 2, 2);
        }

        SearchableModelPicker::PopupResizeZone resizeZone
            = SearchableModelPicker::PopupResizeZone::none;
        int  resizeStartH = 0;
        int  resizeStartW = 0;
        static constexpr int kBarW = 12;          // scrollbar strip when content scrolls

        void resized() override
        {
            auto b = getLocalBounds().reduced (4);
            // The TOP strip is reserved before the search field: a resize
            // handle that overlaps a text field steals the click that was
            // meant to focus it.
            b.removeFromTop (kPopupGripW);
            search.setBounds (b.removeFromTop (24));
            b.removeFromTop (4);
            // The footer BLOCK: extra filter rows above, the link/count line
            // at the very bottom. Reserving the block first keeps the list
            // area honest - a filter row added later cannot overlap a row.
            const int rows = owner != nullptr ? owner->footerRowCount() : 1;
            auto footerBlock = b.removeFromBottom (kFooterH * juce::jmax (1, rows));
            filterArea = footerBlock.removeFromTop (
                kFooterH * (owner != nullptr ? (int) owner->filterRows.size() : 0));
            footerArea = footerBlock;
            SearchableModelPicker::layoutFooterRow (
                footerArea, owner != nullptr && owner->onManageModels != nullptr,
                manageLinkArea, footerCountArea);
            rowsBase = b;
            updateScroll();
        }

        /** The scroll window is re-measured after every row change. The bar gets the
            FULL content span and a thumb as long as the visible window - the
            ScrollBar keeps its current range LENGTH at zero until told, so
            without this the thumb has no size and NOTHING shows: the author's
            'il n'y a pas de scrollbar'. */
        void updateScroll()
        {
            const int total = owner != nullptr ? (int) owner->display.size() : 0;
            const int view = rowsBase.getHeight() / kRowH;
            offset = juce::jlimit (0, juce::jmax (0, total - view), offset);
            snapScroll();   // a content change lands at once, no glide
            scroll.setRangeLimits (0.0, (double) juce::jmax (total, 1));
            // setCurrentRange sets thumb START and LENGTH in one call; a
            // thumb of length zero is the invisible bar the author reported.
            scroll.setCurrentRange ((double) offset,
                                    (double) juce::jmin (view, total),
                                    juce::dontSendNotification);
            const bool showBar = total > view;
            scroll.setVisible (showBar);
            if (showBar)
            {
                auto strip = rowsBase;
                scroll.setBounds (strip.removeFromRight (kBarW));
                listArea = strip;
            }
            else
                listArea = rowsBase;
        }

        void setScrollOffset (int v)
        {
            const int total = owner != nullptr ? (int) owner->display.size() : 0;
            const int view = listArea.getHeight() / kRowH;
            const int clamped = juce::jlimit (0, juce::jmax (0, total - view), v);
            if (clamped == offset)
                return;
            offset = clamped;
            targetPixels = (double) offset * kRowH;
            if (std::abs (targetPixels - scrollPixels) < 0.5)
            {
                scrollPixels = targetPixels;
                repaint (listArea);
                return;
            }
            startTimerHz (60);
        }

        /** Jump straight to the target (open, resize, content change): an
            animated landing is for GESTURES, not for a fresh list. */
        void snapScroll()
        {
            targetPixels = (double) offset * kRowH;
            scrollPixels = targetPixels;
            stopTimer();
            repaint (listArea);
        }

        void timerCallback() override
        {
            const double diff = targetPixels - scrollPixels;
            if (std::abs (diff) < 0.5)
            {
                scrollPixels = targetPixels;
                stopTimer();
                repaint (listArea);
                return;
            }
            scrollPixels += diff * 0.38;   // ~60 Hz ease-out
            repaint (listArea);
        }

        /** Scroll the given DISPLAY row into the window (centre-biased): used
            by the keyboard and by OPEN, which lands on the current model - a
            reader opening a 90-model list expects to see THEIR model first. */
        void ensureRowVisible (int row)
        {
            const int total = owner != nullptr ? (int) owner->display.size() : 0;
            const int view = listArea.getHeight() / kRowH;
            const int upper = juce::jmax (0, total - view);
            if (row < 0 || row >= total)
                return;
            int target = offset;
            if (row < offset)
                target = row;
            else if (row >= offset + view)
                target = juce::jlimit (0, upper, row - view + 1);
            setScrollOffset (target);   // async listener delivery, so apply now
            scroll.setCurrentRangeStart ((double) target,
                                     juce::dontSendNotification);
            if (! isVisible())          // before the popup is on screen: land now
                snapScroll();
        }

        /** On open, park the window at the current model's row. */
        void moveToSelectedRow()
        {
            if (owner == nullptr)
                return;
            ensureRowVisible (owner->displayRowOfModel (owner->highlighted));
            snapScroll();
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (ebs::bgPanel());
            if (owner == nullptr)
                return;
            auto area = listArea;
            if (owner->filtered.empty())
            {
                g.setColour (ebs::textDim());
                g.setFont (ebs::fontHint());
                // The host-named empty state, with the model default for existing consumers.
                g.drawText (owner->emptyStateTextValue, area,
                            juce::Justification::centred, true);
            }
            else
            {
                // One highlight language for BOTH inputs: the pointer row wins
                // when the mouse is over the list, the keyboard row otherwise.
                const int activeRow = owner->hoveredIndex >= 0
                                          ? owner->hoveredIndex
                                          : owner->displayRowOfModel (owner->highlighted);
                const int total = (int) owner->display.size();
                const int firstRow = (int) std::floor (
                    scrollPixels / (double) kRowH);
                g.saveState();
                g.reduceClipRegion (area);
                for (int r = firstRow; r < total; ++r)
                {
                    const int rowTop = area.getY() + (int) std::lround (
                        (double) r * kRowH - scrollPixels);
                    if (rowTop >= area.getBottom())
                        break;
                    if (rowTop + kRowH <= area.getY())
                        continue;
                    auto rowArea = juce::Rectangle<int> (
                        area.getX(), rowTop, area.getWidth(), kRowH);
                    const RowEntry& ent = owner->display[(size_t) r];
                    if (ent.isHeader())
                    {
                        // A provider header: uppercase, dim, never selectable
                        // (the old chat list - a reader scanning for THEIR server).
                        g.setColour (ebs::textDim());
                        g.setFont (ebs::fontHint());
                        g.drawText (ent.header.toUpperCase(),
                                    rowArea.reduced (6, 0),
                                    juce::Justification::centredLeft, true);
                        continue;
                    }
                    const int idIndex = ent.idIndex;
                    if (r == activeRow)
                    {
                        g.setColour (ebs::accentSoft());
                        g.fillRect (rowArea);
                    }
                    // The SELECTED row keeps its own marker (a small accent rail)
                    // so "what a click selects" and "what is currently chosen"
                    // never read as the same thing.
                    if (owner->ids[idIndex] == owner->selectedIdValue)
                    {
                        g.setColour (ebs::accent());
                        g.fillRect (rowArea.removeFromLeft (3));
                    }
                    auto row = rowArea.reduced (6, 0);
                    juce::String detail;
                    if (idIndex < owner->details.size())
                        detail = owner->details[idIndex];
                    if (detail.isNotEmpty())
                    {
                        const int detailW = juce::jmin (
                            row.getWidth() / 2,
                            (int) std::ceil (textWidthOf (detail)) + 8);
                        g.setColour (ebs::textDim());
                        g.setFont (ebs::fontHint());
                        g.drawText (detail, row.removeFromRight (detailW),
                                    juce::Justification::centredRight, true);
                    }
                    g.setColour (ebs::text());
                    g.setFont (ebs::fontHint());
                    g.drawText (idIndex < owner->labels.size()
                                    ? owner->labels[idIndex]
                                    : owner->ids[idIndex],
                                row, juce::Justification::centredLeft, true);
                }
                g.restoreState();
            }
            // EXTRA filter rows: chips only, same ink and pill as the footer
            // line's group-by options, one dimension per row.
            if (owner != nullptr)
                for (int r = 0; r < (int) owner->filterRows.size(); ++r)
                {
                    const auto& row = owner->filterRows[(size_t) r];
                    const auto area = filterRowArea (r);
                    int ox = area.getX() + 4;
                    for (int i = 0; i < row.labels.size(); ++i)
                    {
                        const int w = (int) std::ceil (textWidthOf (row.labels[i])) + 16;
                        const juce::Rectangle<int> chip (ox, area.getY(), w,
                                                         area.getHeight());
                        const bool active = i == row.active;
                        if (active)
                        {
                            g.setColour (ebs::accent().withAlpha (0.16f));
                            g.fillRoundedRectangle (chip.toFloat(), 4.0f);
                        }
                        g.setColour (active ? ebs::accent() : ebs::textDim());
                        g.setFont (ebs::fontHint());
                        g.drawText (row.labels[i], chip,
                                    juce::Justification::centred, true);
                        ox += w + 2;
                    }
                }
            g.setColour (ebs::textDim());
            g.setFont (ebs::fontHint());
            g.drawText (owner->footerText(), footerCountArea,
                        juce::Justification::centredRight, true);
            // Optional footer pickers (group-by). They read as small text
            // buttons: the active one in accent ink, the rest dim.
            {
                int ox = footerArea.getX() + 4;
                for (int i = 0; i < owner->footerOptionLabels.size(); ++i)
                {
                    const auto& label = owner->footerOptionLabels[i];
                    const int w = (int) std::ceil (textWidthOf (label)) + 16;
                    const juce::Rectangle<int> r (ox, footerArea.getY(), w,
                                                  footerArea.getHeight());
                    const bool active = i == owner->footerOptionActive;
                    if (active)
                    {
                        g.setColour (ebs::accent().withAlpha (0.16f));
                        g.fillRoundedRectangle (r.toFloat(), 4.0f);
                    }
                    g.setColour (active ? ebs::accent() : ebs::textDim());
                    g.setFont (ebs::fontHint());
                    g.drawText (label, r, juce::Justification::centred, true);
                    ox += w + 2;
                }
            }
            // Left-aligned link on the SAME footer row. It reads as a link
            // (accent ink) and gains a tinted hover pill + pointing hand, so
            // the author can SEE that it is clickable.
            if (owner->onManageModels != nullptr && ! manageLinkArea.isEmpty())
            {
                if (owner->manageHovered)
                {
                    g.setColour (ebs::accent().withAlpha (0.16f));
                    g.fillRoundedRectangle (manageLinkArea.toFloat(), 4.0f);
                }
                g.setColour (owner->manageHovered
                                 ? ebs::accent().brighter (0.15f)
                                 : ebs::accent());
                g.setFont (ebs::fontHint());
                g.drawText ("Manage models...", manageLinkArea.reduced (4, 0),
                            juce::Justification::centredLeft, true);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            setMouseCursor (SearchableModelPicker::popupResizeCursorFor (zoneAt (e)));
            if (owner == nullptr)
                return;
            const bool overLink = owner->onManageModels != nullptr
                               && ! manageLinkArea.isEmpty()
                               && manageLinkArea.contains (e.getPosition());
            owner->setManageHovered (overLink);
            if (! listArea.contains (e.getPosition()))
            {
                owner->setHoveredRow (-1);
                if (getTooltip().isNotEmpty())
                    setTooltip ({});
                return;
            }
            // The row under the pointer counts from the TOP OF THE WINDOW, so
            // hover stays correct while the view is scrolled.
            const int hoverRow = offset + (e.getPosition().y - listArea.getY()) / kRowH;
            owner->setHoveredRow (hoverRow);
            // Rows ellipsise at the assigned font size; the full row text
            // rides in the tooltip instead of shrinking the font to fit.
            juce::String hoverTip;
            if (hoverRow >= 0 && hoverRow < (int) owner->display.size()
                && ! owner->display[(size_t) hoverRow].isHeader())
            {
                const int idIndex = owner->display[(size_t) hoverRow].idIndex;
                if (idIndex >= 0 && idIndex < owner->labels.size())
                    hoverTip = owner->labels[(size_t) idIndex];
                if (idIndex >= 0 && idIndex < owner->details.size()
                    && owner->details[(size_t) idIndex].isNotEmpty())
                    hoverTip << "\n" << owner->details[(size_t) idIndex];
            }
            if (getTooltip() != hoverTip)
                setTooltip (hoverTip);
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (owner != nullptr)
            {
                owner->setHoveredRow (-1);
                owner->setManageHovered (false);
            }
        }

        void mouseWheelMove (const juce::MouseEvent&,
                             const juce::MouseWheelDetails& e) override
        {
            if (owner == nullptr)
                return;
            const int total = (int) owner->display.size();
            const int view  = listArea.getHeight() / kRowH;
            const int upper = juce::jmax (0, total - view);
            if (upper <= 0)
                return;
            // The wheel moves the WINDOW, not the highlight: a reader scanning
            // a long catalog scrolls past whole provider runs. Windows reports
            // one notch as deltaY = 3 and smooth scrolling floods small deltas,
            // so the fraction is CARRIED between events (the author's 'la molette
            // est assez lent'): only WHOLE lines repaint - about ten lines per
            // notch. The bar moves through setRangeStart WITH notification, so
            // the same listener path updates offset and repaints once per line.
            wheelAccum += e.deltaY * 3.2;
            const int step = (int) juce::roundToInt (wheelAccum);
            if (step == 0)
                return;
            wheelAccum -= (double) step;
            const int newStart = juce::jlimit (0, upper,
                (int) scroll.getCurrentRangeStart() - step);
            setScrollOffset (newStart);   // listener delivery is ASYNC in
            // ScrollBar; move the content now and park the bar there silently.
            scroll.setCurrentRangeStart ((double) newStart,
                                     juce::dontSendNotification);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            // The bottom strip belongs to the RESIZE, before any row hit: the
            // footer is paged by a click, and a reader who grabs the edge is
            // asking for more rows, not for another page.
            resizeZone = zoneAt (e);
            resizeStartH = getHeight();
            resizeStartW = getWidth();
            if (resizeZone != SearchableModelPicker::PopupResizeZone::none)
                return;
            if (owner == nullptr)
                return;
            // Extra filter rows own their clicks: a chip press reports its
            // index and the host rebuilds the list it feeds.
            for (int r = 0; r < (int) owner->filterRows.size(); ++r)
            {
                const auto area = filterRowArea (r);
                if (! area.contains (e.getPosition()))
                    continue;
                auto& row = owner->filterRows[(size_t) r];
                int ox = area.getX() + 4;
                for (int i = 0; i < row.labels.size(); ++i)
                {
                    const int w = (int) std::ceil (textWidthOf (row.labels[i])) + 16;
                    if (juce::Rectangle<int> (ox, area.getY(), w,
                                              area.getHeight())
                            .contains (e.getPosition()))
                    {
                        row.active = i;
                        const auto picked = row.picked;
                        owner->repaint();
                        repaint();
                        if (picked != nullptr)
                            picked (i);
                        return;
                    }
                    ox += w + 2;
                }
                return;
            }
            if (owner->onManageModels != nullptr && ! manageLinkArea.isEmpty()
                && manageLinkArea.contains (e.getPosition()))
            {
                owner->activateManageLink();
                return;
            }
            if (footerArea.contains (e.getPosition()))
            {
                int ox = footerArea.getX() + 4;
                for (int i = 0; i < owner->footerOptionLabels.size(); ++i)
                {
                    const int w = (int) std::ceil (
                        textWidthOf (owner->footerOptionLabels[i])) + 16;
                    const juce::Rectangle<int> r (ox, footerArea.getY(), w,
                                                  footerArea.getHeight());
                    if (r.contains (e.getPosition()))
                    {
                        owner->footerOptionActive = i;
                        if (owner->footerOptionPicked != nullptr)
                            owner->footerOptionPicked (i);
                        repaint();
                        return;
                    }
                    ox += w + 2;
                }
                return;   // a click in the empty footer never picks a row
            }
            if (! listArea.contains (e.getPosition()))
                return;
            const int row = (int) std::floor (
                ((double) (e.getPosition().y - listArea.getY()) + scrollPixels)
                    / (double) kRowH);
            if (row >= 0 && row < (int) owner->display.size()
                && ! owner->display[(size_t) row].isHeader())   // headers are not rows to pick
                owner->pick (owner->display[(size_t) row].idIndex);
        }
    };

    juce::Component::SafePointer<PopupContent> popup;
    juce::CallOutBox* callout = nullptr;
    juce::Component* anchorComponent = nullptr;   // openPopupFor(), not owned

    bool moveHighlight (int delta)
    {
        if (filtered.empty())
            return false;
        highlighted = juce::jlimit (0, (int) filtered.size() - 1,
                                    highlighted + delta);
        if (popup != nullptr)
        {
            popup->ensureRowVisible (displayRowOfModel (highlighted));
            popup->repaint();
        }
        return true;
    }

    void popupClosed (PopupContent* content)
    {
        if (popup == content)
            popup = nullptr;
        anchorComponent = nullptr;
        openState = false;
        callout = nullptr;
    }

    void openPopup()
    {
        if (openState)
            return;
        searchText.clear();
        applyFilter();
        // The keyboard lands ON THE CURRENT MODEL when the reader opens the
        // list (the old chat behaviour, restored): scroll to its provider's run
        // instead of starting at row zero far from what is chosen. Without a
        // selection there is nothing to land on.
        highlighted = 0;
        if (selectedIdValue.isNotEmpty())
            for (int j = 0; j < (int) filtered.size(); ++j)
                if (ids[filtered[(size_t) j]] == selectedIdValue)
                    highlighted = j;
        openState = true;
        // The CallOutBox is a real top-level window: launch it only when the
        // anchor is on screen (the picker itself may be an invisible helper of
        // a menu button - openPopupFor() anchors to the button, not to it).
        const bool anchorShowing = anchorComponent != nullptr
                                       ? anchorComponent->isShowing()
                                       : isShowing();
        if (anchorShowing)
        {
            auto content = std::make_unique<PopupContent> (this);
            const int rows = viewRowsForTest();   // jmin(viewRowsLimit, display size)
            content->setSize (juce::jmax (280, getWidth() - 2),
                              popupHeightForRows (rows, footerRowCount()));
            popup = content.get();
            const auto anchorBounds = anchorComponent != nullptr
                                          ? anchorComponent->getScreenBounds()
                                          : getScreenBounds();
            callout = &juce::CallOutBox::launchAsynchronously (
                std::move (content), anchorBounds, nullptr);
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<
                                                  SearchableModelPicker> (this)]
            {
                if (safe != nullptr && safe->popup != nullptr)
                {
                    safe->popup->moveToSelectedRow();
                    safe->popup->search.grabKeyboardFocus();
                }
            });
        }
        repaint();
    }

    void closePopup (bool /*notify*/)
    {
        const bool wasOpen = openState;
        openState = false;
        if (callout != nullptr)
        {
            auto* box = callout;
            callout = nullptr;
            box->dismiss();
        }
        if (popup != nullptr)
            popup = nullptr;
        if (wasOpen)
            repaint();
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SearchableModelPicker)
};

} // namespace ebs
