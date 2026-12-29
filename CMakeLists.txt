cmake_minimum_required(VERSION 3.22)

project(eiffelbs-ui VERSION 0.93.58 LANGUAGES C CXX)

# v0.93.58: IconButton - Shape::forward, the mirror of rewind (next track).

# v0.93.57: DataList - opt-in drop target (accent insertion line, edge
# auto-scroll, insertion slot reported in the current visible order) and a
# multi-row drag payload callback, so a multi-selection can be dropped as one
# gesture. Adds an empty-state sentence and a current-row highlight callback.

# v0.93.56: DataList - snapshot the multi-selection ids and active row
# BEFORE setRows replaces the row vector. The old visible pointers were
# already dangling during the restore, which corrupted the heap when a
# view with an empty archive replaced a list holding a selected row.

# v0.93.55: DataList multi-selection - hosts can opt into JUCE Ctrl/Shift
# selection; stable selectedIds()/primarySelectedId(), a full
# onSelectionChanged(ids, primary) callback, and programmatic
# selectRowsByIds()/clearSelection() keep the selection by id across sorting
# and filtering. Default single-selection behaviour is unchanged.

# v0.93.54: OutputFrame - the primary action pill is measured from its real
# label (localised "Add to library" variants no longer ellipsise) instead of a
# fixed 150 px slot, still capped to the available row width. Smoke seam
# actionBoundsForTest() exposes the pill bounds.

# v0.93.53: PillTabBar - each pill is sized to its own content (label + icon +
# padding) instead of one uniform slot equal to the widest label; preferredWidth
# sums the real pill widths, tabBounds(i) exposes one pill's rectangle for hosts
# that scroll the active pill into view.

# v0.93.50: ebs::Sidebar::Edge::Bottom - a dock band: the rail runs along the
# top of the content, the size is a height (setHeights / setSidebarHeight /
# getSidebarHeight / outerHeight / onHeightChanged / setMaxHeightFraction),
# and the chevron points down when expanded, up when collapsed. Additive;
# right/left sidebars are unchanged.

# v0.93.49: IconButton::Shape::scissors - split-at-playhead affordance for
# timeline editors. Additive enum value.

# v0.93.48: ebs::IconButton::Shape::info - circled "i" for inspector toggles,
# matching Sidebar::ToggleGlyph::info. Additive enum value.

# v0.93.47: ebs::Sidebar::ToggleGlyph (chevron default / info circled "i")
# for inspector rails toggled by an info affordance. Additive, no behaviour
# change for existing hosts.

# v0.93.42: IconButton gains Shape::pencil, the FILLED standard pencil for
# edit-in-place actions at small sizes (procedural, appended at the enum
# end). The PencilButton component added in v0.93.41 is withdrawn the same
# day: a glyph is a shape, not a button - hosts use IconButton/IconTextButton
# with Shape::pencil instead.
# v0.93.41: PencilButton - the filled standard pencil edit button (labelled
# or icon-only 26 px), for hosts whose "edit in place" action reads better
# filled than as the feather edit outline at small sizes. Additive.
# v0.93.40: the enter-key glyph's arrowhead is enlarged for the classic
# 10 px IconButton so the downward triangle stays legible.
# v0.93.39: IconButton enter-key shape for insert/add-below actions (line,
# right-angle downward turn, triangular arrowhead); additive enum value.
# v0.93.38: StatusBar meter cells can carry a detailed hover tooltip (the
# fallback is label:value); hovering a meter no longer shows the log-line hint.
# v0.93.37: StatusBar keyed meter cells (runtime-named resources such as disk
# volumes join the fixed VRAM/GPU/CPU/RAM meters; additive API).

# v0.93.33: GuidedTour's bubble owns its clicks even when a large spotlight
# hole lies underneath it (a click on Next reached the sidebar row instead of
# the button), and its border is drawn in the accent blue so it stands out
# over a same-tone panel such as the Library.

# v0.93.32: primary IconTextButton gets a real 14 px side inset and a 6 px
# text-metric guard so translated labels are never shaved at the rounded edge.

# v0.93.31: IconTextButton honours ComponentID "primary": solid accent fill
# with white glyph and label (same rest/hover/down states as a primary
# TextButton), so labelled icon action buttons keep the accent CTA look.
# Additive; neutral pills and widthForLabel() are unchanged.

# v0.93.12: GuidedTour::Step gains an optional targetSubRect (spotlight a
# sub-region of the target - e.g. a legend box painted inside a larger
# component - instead of the whole bounds). Additive.

# v0.93.11: ebs::GuidedTour - generic spotlight tour overlay (dimmed host
# surface, hole anchored on a caller component that stays interactive,
# caller-supplied step strings, Back/Next/Finish/Skip, onStepChanged for
# host tab/fold switches). Built for OpenVoxTuner's first-launch
# onboarding; no host logic inside. Additive.

# v0.93.10: OutputFrame polls its transport position at 60 Hz requested
# instead of 30 Hz (the callback only forwards the position; paints are
# presentation-paced and Waveform extrapolates between samples, so the
# green edge glides). The no-position grace doubles in ticks to keep the
# same ~133 ms.

# v0.93.9: Waveform extrapolates the painted playhead between host samples
# (rate measured from successive accepted setPlayhead calls, 50 ms horizon
# cap, resync on seek/loop-back) so a host feeding it at 8-30 Hz or from a
# block-stepped transport clock no longer steps the green edge by whole
# host ticks. Exact `playhead` value is untouched outside Playing.

# v0.93.8: Waveform's played edge and playhead line are drawn at fractional
# x (full columns clipped as before, the one partial column at true coverage
# alpha, the line a thin fractional rect) so the green edge glides instead
# of stepping 1 px at wide-widget zooms. Integer-position renders are
# unchanged in coverage terms; pixels move only at fractional edges.

# v0.93.7: ebs::ScrollMetrics (include/eiffelbs/ScrollMetrics.h) - one
# replayable measurement protocol for scrolling surfaces: driver ticks,
# repaint requests, paints, paint durations and inter-paint gaps under the
# same read-before-reset snapshot contract. LyricRoll records its playhead
# requests and paints into it and exposes getScrollMetrics(); the historic
# counters keep their exact meaning. tests/ScrollBench.cpp is the disposable
# companion prototype (view-window vs giant Viewport child, software vs
# Direct2D peer, requested vs delivered cadence) - a GUI bench, not a test.
# IconButton gains setPlayheadBarFraction() for the focus glyph's vertical
# playhead bar (0.5 default = identical pixels). Additive.

# v0.89.2: OutputFrame enables zoom-on-selection by DEFAULT for every host.
# The passthrough exists since 0.88.1 but only one tab asked for it, so the
# gesture silently did nothing in the others.

# v0.89.0: LyricRoll gains a right-click note menu (Edit, then Type with
# Disabled / Normal / Linked), plus setNoteType() and beginEditFor() so a host
# and a test can apply the same decisions. The T shortcut stays.

# v0.88.2: OutputFrame ATTACHES its zone selector to the waveform instead of
# stacking it as a sibling. Without the attach the selector held no waveform
# reference, so zoom-on-selection could never fire; the layout now uses the
# waveform's own local bounds for the child selector.

# v0.88.1: OutputFrame can forward setAutoZoomToSelection to its zone
# selector, so a host whose output frame is a trimming surface gets the
# zoom-on-selection the standalone WaveformRegionSelector already had.

# v0.88.0: LyricRoll::Note carries `unresolved`, painted as an error cell so a
# host can flag a word or phoneme it could not resolve. The scale preview fills
# an in-scale BLACK key blue instead of a 4 px sliver.

# v0.87.0: the vertical piano is drawn HIGH PITCH ON TOP (it was upside down
# relative to the note grid) and follows OpenVoxTuner's key model: white keys
# own half the gap to each neighbour, black keys sit on the boundary with a
# shadow, the in-scale cue is one continuous strip on the right edge, and the
# scale selector lays its combos out adaptively so they are never crushed.

# v0.86.4: taller scale-preview keyboard, note labels from 8 px key height.

# v0.86.3: fix the scale-preview colours: the blue was declared with a zero
# alpha byte, so every in-scale key was painted fully transparent.

# v0.86.2: the scale preview paints OVT's blue/grey full keys, and vertical
# piano note labels appear from 14 px of key height.

# v0.86.1: ScaleSelector gains the one-octave scale preview keyboard; scale
# highlighting moves to the right edge of piano keys and also washes the
# matching pitch rows of the LyricRoll grid.

# v0.86.0: ebs::PianoGutter (include/eiffelbs/PianoGutter.h) is a reusable
# vertical piano / scale strip. LyricRoll can hide its inline gutter for a
# sticky host-side gutter and can highlight the pitch rows of a scale.

# v0.85.1: the piano gutter now uses the OpenVoxTuner PianoKeyboard geometry
# and palette: white keys between neighbouring centres, shorter rounded black
# keys with a shadow, and note labels when a key is tall enough.

# v0.85.0: LyricRoll gains a real vertical piano gutter (one white/black key
# per semitone row, C labels on white keys). The wider gutter changes the
# geometry constant, which hosts read from the component.

# v0.84.9: LyricRoll notes can cycle their upstream type (2 lyric -> 3 slur ->
# 1 rest) with T or the new cycleSelectedNoteType() host hook, and a slur now
# has its own amber ink so a continued syllable reads differently from a new
# lyric. The rest colour is unchanged.

# v0.84.8: LyricRoll (include/eiffelbs/LyricRoll.h) - a reusable note + syllable
# roll with a pitch/time editor view, an inline syllable editor and a compact
# syllable-strip preview. Host-agnostic: notes carry host ids, seconds, a MIDI
# pitch, a syllable and an optional phoneme; no host types, no engine, no I/O.

# v0.84.4: PillTabBar measures a text-only tab without the icon column and
# centres its label; the last tab no longer overflows its track.

# v0.84.3: ChatBubble renders pipe tables as a real painted grid (header
# rule, column bars, per-column alignment) with an invisible text layer for
# selection and copy; code/table monospace now uses the fixed 10 pt token.

# v0.84.2: Waveform gains an optional view range and opt-in selection
# creation, a hover callback, a mirrored display for reverse playback and a
# per-column gain envelope for fades/levels. Every new path is opt-in; existing
# hosts keep the same look and gestures.


# eiffelbs-ui: header-only shared JUCE library implementing the EiffelBS
# design system (palette, fonts, LookAndFeel, generic widgets).
#
# Consumption (FetchContent, pinned tags):
#   include(FetchContent)
#   FetchContent_Declare(eiffelbs-ui
#       GIT_REPOSITORY https://github.com/EiffelBS/eiffelbs-ui.git
#       GIT_TAG        v0.17.8)
#   FetchContent_MakeAvailable(eiffelbs-ui)
#   target_link_libraries(myApp PRIVATE eiffelbs::ui juce::juce_gui_basics)
#
# The INTERFACE target carries the include directory and the ABI-critical
# JUCE compile definitions; it pulls no JUCE of its own except the
# juce_gui_extra link below - consumers link their own JUCE modules.
# The two audio widgets (Waveform.h, ThumbnailPool.h) are deliberately NOT in the
# umbrella eiffelbs.h: they need juce::AudioThumbnail, so they pull
# <juce_audio_utils> and that compiles the whole juce_audio_devices module inside
# every consumer TU. A host that uses them includes the header directly and links
# juce::juce_audio_utils.
#
# v0.12.29: ebs::Readability (include/eiffelbs/TextReadability.h) backs a glyph
# run so it reads over an arbitrary background (drop shadow, contour, scrim),
# for text painted over a video or an animation. It needs only juce_gui_basics,
# so it IS in the umbrella.

# v0.13.0: ebs::FrameBand (include/eiffelbs/FrameBand.h) - a horizontal row of
# frames that keeps each block at the width its content asks for, gives spare room
# to the blocks that can use it, and scrolls only below the hard floor. The scroll
# cues share the chevron glyph, now factored out as ebs::drawChevronGlyph.

# v0.13.1: FrameBand::setFrameWidths takes the growable flag, so a host can
# re-state a block whose width is fixed by its content without making it
# absorb spare room. Same behaviour for callers that pass three arguments.

# v0.14.0: FrameBand lays every frame at the width its content asks for and never
# stretches it - spare room stays empty at the right edge, because a stretched block
# has a layout that no longer matches its content. growable now means only "may be
# shrunk toward its floor before the row scrolls", so a host can open an advanced
# zone: a block that used to be squeezed shut keeps its full width.

# v0.14.1: drawReadabilityBacking() takes the caller's own `fade` for the run
# (0..1, default 1) and multiplies the backing's ALPHA by it, leaving the
# stroke width to `strength`. A host that fades its rows - a lyric roll dims
# the lines away from the centre - had a full-strength contour around a
# nearly-gone word, which reads as the outline being the text. Source
# compatible: the parameter is defaulted, so a host that fades nothing paints
# the same pixels as before.

# v0.15.0: FrameBand gains a discreet scroll strip along its bottom edge - a hairline
# track with a thumb as long as the share of the row the view shows, painted only
# while content is hidden. Drag the thumb to move the row, press in the trough to
# jump one view width toward that side. Additive API: trackWidth(), thumbLength(),
# thumbX() and scrollTrack(), so a host can put a tooltip on the strip.

# v0.15.1: the strip is pushed to the front of the child list by addFrame. JUCE z-order
# is the child index, where 0 is the BACK and the last entry is the front, so adding the
# strip before the frames left it painted UNDER them - invisible in a real host, which no
# headless paint test can see. The cues are re-fronted after it, so they stay on top.
# v0.15.2: IconButton shapes `expand` / `compress` (Feather maximize-2 /
# minimize-2, verbatim): the fullscreen enter / exit pair, four corners
# pointing out / in.

# v0.15.3: drawReadabilityBacking() takes the caller's `contour` colour for
# the outline (7th parameter, default opaque black). The shadow stays
# neutral black whatever it says; the historic 0xE6 base opacity is kept
# for every colour, so a host that passes nothing paints the same pixels
# as before.

# v0.15.4: ebs::LevelMeter (include/eiffelbs/LevelMeter.h) - a compact output meter:
# a peak bar, a gain-reduction segment drawn past the peak, and one dB text line with
# host-supplied captions. It takes three numbers (peak linear, gain reduction in dB,
# trim in dB) and computes nothing, so the audio code stays the single source of truth.
# Needs only juce_gui_basics, so it IS in the umbrella.

# v0.15.5: the LevelMeter gain-reduction segment is sized by the reduction itself, on a
# 12 dB scale, drawn from the right edge inwards OVER the peak fill. The v0.15.4 segment
# was exact arithmetic (the level asked for minus the level got) and measured almost
# nothing on screen: a limiter at its ceiling leaves only a sliver of that difference
# inside a bar normalised to full scale, so the red tail the smoke test proved at 6 dB
# was 1-2 px wide in a real cell. 6 dB now covers half the bar, 12 dB all of it.

# v0.15.6: the contour's WIDTH is the reader's to set.
# readabilityContourWidth (fontH, weight = 1) and drawReadabilityBacking()'s
# 8th parameter `contourWeight` (default 1) multiply the designed stroke
# width, AFTER its relative clamp - a weight folded INTO the clamp would do
# nothing on the smallest rows, which is exactly where a reader who asks for
# a heavier contour is looking. The rail is 0.25..4, and 1 is byte-identical
# to v0.15.3.

# v0.15.7: nothing moves but a note. v0.15.6 shipped an NB claiming the pushed
# v0.15.4 tag carried the TextReadability weight - it does not: the remote's
# v0.15.4 is 0c9c13c, the LevelMeter bar. Two lines of work landed the same hour
# and a local tag that was refused its push never left that checkout, so v0.15.4
# is exactly what its own entry says. This version is that correction and
# nothing else.
# v0.15.11: ebs::FrameTitleBand (include/eiffelbs/FrameTitleBand.h) - a left vertical title spine for a
# frame, reading bottom-to-top, clipping to the frame's own rounded path so its corners hug the curve and
# shrinking its font from 13 pt to 9 pt until the title fits the band height. It costs the frame WIDTH =
# ebs::kBandWidth (17 px) fixed for every locale, since a locale's longer name eats the spare HEIGHT of the
# row, not the width each frame is measured against. The shared curve became ebs::frameCornerRadius so the
# band and drawGroupFrame can no longer drift apart. Additive: existing consumers paint the same pixels.

# v0.15.12-v0.15.15: the title spine's caption. Uppercase bold, tracked apart, at
# 50 % strength, drawn WITHOUT accents (ebs::bandCaps - French all-caps convention,
# CJK untouched). A longer translated name shrinks its glyphs from 13 pt to 9 pt
# rather than widening the fixed 17 px band, and every shipped locale title is
# proven to fit the band height.

# v0.16.0: documentation and cleanup release. The README's Contents table now lists
# every shipped component, its consumption example pins the current tag, and the
# roadmap is no longer a second, drifting copy of these notes. The transitional
# CompatOt.h shim is REMOVED - its only consumer migrated, and it named the old
# in-house `ot::` namespace and its OT* headers, which have no place in a public
# library - as are the last OT* file names in the Theme / Fonts / LookAndFeel
# provenance notes. No behaviour change otherwise.

# v0.17.0: a fold has an AXIS. ExpansibleFrame::setFoldVertical (false by default) tells
# the frame that its zone grows DOWNWARD instead of sideways - what a short, wide frame in
# a bottom band needs, since it has no width to spare and all the room below it. The strip
# itself does NOT move: it stays on the right edge, because a horizontal strip would spend
# the very height such a frame is short of, and interior() / resized() are untouched.
# What follows the axis is the GLYPH: DisclosureChevron::setVerticalFold draws a DOWN
# chevron when folded and an UP one when open, since a chevron pointing right at a zone
# that opens downward is the decoration the component refuses. drawChevronGlyph gains a
# four-way ChevronDirection overload (Left / Right / Up / Down); the historic bool overload
# still draws the horizontal pair, so FrameBand's scroll cues are byte-identical. The
# default keeps every existing host - the karaoke band included - painting the same pixels.

# v0.17.1: ebs::ActivityDot (include/eiffelbs/ActivityDot.h) - one small dot that says whether
# a signal PATH is carrying anything. A knob at 0 % and a switched-off stage look identical on
# screen, so "no sound" is diagnosed by guessing; this reads the AUDIO instead: a disc sized by
# the level the path produced, dark below -45 dBFS and full at full scale, with a one-call
# attack and a ~0.6 s release so a syllable between two notes reads as continuous activity.
# Display only - the host feeds it from its own atomic snapshot at its own tick rate, and the
# component repaints only when the disc it would draw actually moved. Wordless on purpose: the
# caption and its locale belong to the host, exactly like LevelMeter's. Additive: nothing else
# changes, and the dB arithmetic stays in <cmath> so a UI header never drags juce_audio_basics
# into a consumer.

# v0.17.2: ebs::ActivityKnob (include/eiffelbs/ActivityKnob.h) - an ebs::Knob that carries the
# activity dot AT ITS CENTRE. A component that owns exactly ONE knob has nowhere else to put an
# indicator: a dot beside the toggle label needs 80-94 px inside a 74 px cell (measured in
# OpenVoxTuner), and a strip under the cell costs 12 px of height and reads as a second object.
# The dial paints exactly as a plain knob paints - the shared LookAndFeel draws it, then the disc
# goes on top of the centre, which ebs::drawKnob leaves free because the pointer line starts 8 px
# out and grows outward. The disc is bounded by the knob's face, so a squeezed dial shrinks the
# indicator instead of spilling over its rim, and no slot background is painted by default: on a
# dark cap a dark disc reads as a hole. Additive: ebs::ActivityState (the level, the dB mapping,
# the release ramp) and ebs::paintActivityDisc() are now shared with ActivityDot, so a dot in a
# knob and a dot on a panel cannot drift apart, and ebs::Knob itself is untouched.


# v0.17.3 (tag, committed): ActivityKnob never paints its dot over the pointer line. The disc and
# the needle are one knob's face; sharing the geometry keeps them out of each other's way.

# v0.17.4-v0.17.7 (tags, committed): an `IconButton` plus glyph, DataList::setLabelFont() and
# setTextScale, then ebs::TokenField - a chip field whose suggestions are the ONLY values the host
# allows (see TokenField.h), its tooltip, and chips that follow the host's text scale.

# v0.17.8: ebs::PathRow gains setBrowseFilters(globs) / getBrowseFilters() - the browse dialog lists
# what the host declares it READS, because a picker showing every file in the folder is not a filter
# (an audio field fed a .json fails at decode time, far from the field that took it). The default is
# "*" and stays byte-identical for hosts that name nothing; a Directory row keeps its setting recorded
# and its dialog lists folders, where an extension filter says nothing. Additive: every existing PathRow
# paints and browses exactly as before.
# v0.17.8 also ships ebs::FrameTitleHeader (a TOP title band for a wide, short frame - the spine's caption
# voice laid horizontally, height fixed by measurement at 21 px through ebs::bandHeaderHeight(), additive:
# FrameTitleBand is untouched) and ebs::WrappedText (word wrap measured through juce::TextLayout: this
# build's juce::Label has NO word wrap at all; requiredHeightForWidth / linesForWidth report what a caption
# needs BEFORE it is placed, setMaxLines(n) truncates loudly with U+2026 dropping whole words).
# v0.18.0 (tag, committed): ebs::TokenField gains FREE-TEXT mode
# (`setAllowFreeText(true)` + optional `normaliseFreeText`). The default contract is unchanged - the
# allowed set is still the only set - but a TAG field needs the opposite: its allowed set is only the
# suggestion list (the values already in use) and the reader must be able to CREATE one. In free-text
# mode a typed value that matches nothing is committed as typed (after normalisation), duplicates stay
# case-insensitive, and suggestions still exclude what is already held. Additive: every existing caller
# compiles and behaves exactly as before (the smoke asserts both modes).

# v0.77.0: ebs::ChatBubble selects its own text. A drag highlights the
# message body (the highlight is painted under the glyphs from the TextLayout
# the bubble already builds for streaming), Ctrl/Cmd+C copies exactly the
# covered range, a double-click selects the word under the pointer, a third
# click the whole message, Escape drops it, and a right-click offers
# Copy / Select All / Copy Message. The offsets index the PROCESSED body - the
# Markdown markers are already gone - so a copy returns what the reader saw.
# Additive: no existing caller changes, and a bubble nobody drags paints
# byte-identical pixels.

# v0.78.0: the ChatBubble body renders Markdown the way it was written. A pipe
# table gets padded columns, a rule under its header and GFM alignment
# (`:---` left, `:---:` centre, `---:` right), with or without outer pipes;
# each cell is measured through the inline renderer itself, so a bold word or
# a link cannot shift the next column. Ordered lists keep the writer's numbers
# (`3.` starts a list at 3), nested bullets indent and change glyph, `+` is a
# bullet too, GFM task lists draw a box, consecutive lines of one paragraph
# are a soft break (a space) while a blank line still separates paragraphs,
# and an underscore INSIDE a word (snake_case, file_name.py) is no longer
# eaten as emphasis. Additive: every line outside those block forms paints the
# same pixels.

# v0.78.1: ChatBubble sizes its monospace face (code spans, tables) from the
# body's EFFECTIVE height at the SAME nominal size as body text. The body font
# already carries the app's type scale and the reader's zoom, so
# createMonospaceFont() on that height would multiply the scale twice.
# monospaceFontForBody() is the one place that arithmetic lives, and the smoke
# test pins it. Inline code and table cells are plain monospace (same height),
# links keep the body font height; table columns are padded to whole monospace
# cells so the header rule's junctions align with the row bars. Every existing
# caller is untouched.

# v0.79.0: ebs::MermaidFlowchart - a native renderer for the Mermaid FLOWCHART
# subset LLM answers emit: `flowchart`/`graph` TD/TB/BT/LR/RL, `[]` `()` `{}`
# `(())` nodes with quoted labels, `-->` `---` `-.->` `==>` arrows with
# `|label|` or `-- label -->`, chains and `;`, comments; classDef/style/click/
# subgraph are ignored, other diagram dialects are refused by name. Layout is
# a bounded longest-path ranking with one barycentre pass, skip-rank and back
# edges are routed around the boxes, and the drawing is fitted to the width it
# is offered. ChatBubble renders ```mermaid fences through it, painted over
# blank lines reserved in the ONE TextLayout, so selection, links and copy are
# untouched; a diagram at the end of a message is stacked below the text and
# the bubble grows by its height. Additive: no existing caller changes.

# v0.80.0: ChatBubble renders Markdown IMAGES - a standalone `![alt](url)` is
# a media block, not text. The host supplies the cache through getChatImage /
# requestChatImage (the shared library does no network I/O); the bubble
# reserves a 16:9 placeholder until the image is cached, then takes the real
# aspect ratio (capped at 420 px tall), paints the picture rounded, and opens
# the source on click. The Markdown source is consumed; a non-http(s) target
# stays on the text/link path, because the host owns what it is willing to
# fetch. Additive: no existing caller changes.

# v0.81.0: ChatBubble renders a native AUDIO player block. Markdown has NO
# audio syntax, so the renderer accepts the practical spellings a model uses:
# a bare http(s) URL to an .mp3/.wav/.ogg/.m4a/.flac/... file, a Markdown link
# to one, or an <audio src="..."> tag. The host supplies the state
# (getAudioState: ready, loading, playing, position, duration) and owns the
# transport (toggleAudio); the bubble draws the play/pause disc, the title, the
# progress bar and the clock, reserves a fixed 46 px hole in the text, and asks
# on click. Additive: no existing caller changes.

# v0.82.0: two more native Mermaid dialects, behind the new MermaidDiagram
# interface the flowchart already implements. MermaidPie (pie/showData/title,
# slices from values, percentages and a legend) and MermaidSequence
# (participants/actors, solid and dashed messages with labels, self messages,
# notes over/left/right, loop/alt/else/opt/par/critical/break frames,
# autonumber). ChatBubble chooses the renderer from the fence's FIRST
# meaningful line and keeps showing the source for a dialect none of them
# owns.

# v0.82.1: media blocks sized like media, not like banners. Markdown images
# and HTML <img> tags are drawn at their natural size and only ever REDUCED to
# the bubble width (aspect preserved; the paint never stretches into a stale
# placeholder), and the audio player is capped at 360 px and centred. An HTML
# <audio> element is consumed up to </audio>, so its "your browser does not
# support the audio element" fallback is no longer printed under the player.

# v0.83.0: ChatBubble grows a NON-INTERACTIVE READ-ALONG BAND. The host that
# reads an answer aloud knows its sentences as offsets into the SOURCE text it
# gave setText/appendText; setActiveSourceSpan(Range<int>) highlights one of
# them in place, and getActiveSourceSpan() reads it back (an empty range clears
# the band). The bubble owns the source -> processed mapping: anchors are
# recorded while the Markdown body is built (per line / styled segment, never
# per character) and a span is mapped at paint time by binary search, so
# setting or clearing the band repaints and NEVER re-measures the message. An
# edge inside dropped Markdown clamps to the nearest visible character - a span
# over "**bold**" covers "bold", a span over a link label covers the label, a
# span wholly inside a dropped fence / Mermaid body / rolled table maps to
# nothing - and out-of-range offsets clamp inside the layout. It is a BLOCK,
# not a wash: a vivid amber fill with the span's own glyphs redrawn over it in
# near-black ink (the ship state's accent-at-14 % band was invisible on the
# dark transcript - author report 2026-11-09). The block is painted under the
# reader's selection and under the body's light text, then the span's glyphs
# are re-inked on top: same layout, same glyph positions, only the colour
# changes, so the text colour moves WITHOUT a re-layout or a re-shape - and the
# reader's selection still reads on top unchanged. setActiveSourceSpanColours()
# tunes the two colours per host. It never takes focus, handles no mouse or
# keyboard input, and never touches getSelectedText() / setTextSelection().
# activeSourceSpanLayoutForTest() is the gate seam. Additive and default-off: a
# bubble that never sets a span paints exactly the pixels it painted in
# v0.82.1 and returns the same renderedTextForTest().

# v0.83.1: SearchableModelPicker's popup resizes from its CORNERS as well as
# its edges. The popup used to resolve the pointer to one Edge, so a corner
# drag moved a single axis (author report 2026-11-09: "on ne peut pas
# redimensionner les deux a la fois via un pointeur de souris sur les angles").
# popupResizeZoneAt() now reports EIGHT zones - a 12 px square from each
# corner, checked FIRST so a corner never silently drops one axis, then the
# edge strips - popupResizeCursorFor() gives each corner its own diagonal
# cursor, and popupResizedSizeFor() applies both axes with the top/left deltas
# inverted and both dimensions clamped to the picker's own min/max (so a
# dragged popup can never leave the range a fresh one is born in). The three
# are pure public statics: the live popup and the gate read the SAME
# functions. Additive: an edge drag is unchanged.

# v0.83.2: ModelMenuButton's next layer opens AFTER the box it was chosen in
# has finished dismissing. The effort list is a native juce::PopupMenu posted
# from the Model/Effort row's mouseDown while the CallOutBox was still hiding;
# a native menu enters modal state WITHOUT taking the keyboard, so the
# key-window change caused by hiding that box reached the fresh menu as an
# input attempt, and PopupMenu answers an attempt outside its own rectangle by
# DISMISSING itself - the menu vanished right after it opened unless the click
# already sat inside its future area (author report 2026-11-09). The row now
# dismisses the box and calls ONE menuRowClicked(row), which posts
# onMenuResult() one message tick later (juce::MessageManager::callAsync, with
# a SafePointer) - the same deferral the chat template picker already uses for
# its next modal. Both rows go through it, so the Model row's picker (a
# CallOutBox, which DOES take the keyboard) cannot reintroduce the race through
# a future next-layer change. clickMenuRowForTest() drives the real handler and
# OpenTimbre's OtSelectsSelfTest proves the picker stays closed inside the box
# dismissal and opens on the next tick.

# v0.84.0: the "wand" shape was a THREE-LINES glyph all along. The SVG that
# ships (ebs::kSvgMenu) draws three horizontal lines - the row-menu affordance
# - and the shape's own tooltip already said "Menu"; only the NAME outlived
# the drawing, and it cost every consumer the wrong word (a guide could not
# tell its reader to look for a "wand"). ebs::IconButton::Shape::wand is now
# Shape::menu and ebs::kSvgWand is ebs::kSvgMenu, with the glyph and the
# pixels untouched - the same hard rename the earlier Shape::lips ->
# Shape::micHand correction made. Consumers that spelled the old name update
# in one line; nothing else moves.
#
# The same release also stops the zone selector from claiming what a zone is
# FOR: ebs::WaveformRegionSelector's default tooltip said "the zone that will
# be added to the library", which is true of the OUTPUT frames and of nothing
# else - a store drags its zone out, the Voice tab converts that zone. The
# default now describes the GESTURE only, and the hosts that file a zone
# into a library say so themselves (the OutputFrame keeps the old wording on
# purpose).

add_library(eiffelbs-ui INTERFACE)
add_library(eiffelbs::ui ALIAS eiffelbs-ui)

target_compile_features(eiffelbs-ui INTERFACE cxx_std_20)

target_include_directories(eiffelbs-ui INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)

# v0.12.7: ebs::LogView (include/eiffelbs/StatusBar.h) is built on
# juce::CodeEditorComponent + juce::CodeDocument, which live in
# juce_gui_extra. Consumers must therefore have their JUCE modules
# defined BEFORE FetchContent_MakeAvailable(eiffelbs-ui) - they always do,
# since every ebs header includes juce_gui_basics. The link is
# UNCONDITIONAL on purpose: a consumer that forgot the module gets a
# configure-time "target juce::juce_gui_extra not found" instead of a
# cryptic C1083 inside its own build.
target_link_libraries(eiffelbs-ui INTERFACE juce::juce_gui_extra)

# ABI contract: every binary in a process MUST share these values with its
# JUCE build (two juce::String ABIs in one process is an ODR violation ->
# random crashes). Same doctrine as OpenVoxTuner, which set
# exactly these values project-wide.
target_compile_definitions(eiffelbs-ui INTERFACE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STRING_UTF_TYPE=8)

if (MSVC)
    # Library sources are UTF-8; without this flag MSVC reads them in an
    # ANSI code page and non-ASCII literals turn to mojibake.
    target_compile_options(eiffelbs-ui INTERFACE
        "$<$<COMPILE_LANGUAGE:C,CXX>:/utf-8>")
endif()

# Standalone smoke test (offscreen rendering proof against a real JUCE).
# OFF by default so FetchContent consumers pay nothing.
option(EIFFELBS_UI_BUILD_SMOKE_TEST
    "Build the standalone smoke-test executable" OFF)

if (PROJECT_IS_TOP_LEVEL AND EIFFELBS_UI_BUILD_SMOKE_TEST)
    add_subdirectory(tests)
endif()
