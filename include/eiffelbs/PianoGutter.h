// PianoGutter.h
// eiffelbs-ui - reusable vertical piano / scale strip for pitch editors.
//
// Copyright (C) 2026 EiffelBS. Licensed under AGPLv3.
//
// The drawing contract is the one OpenVoxTuner's PianoKeyboard uses: white
// keys between neighbouring white-key centres, shorter rounded black keys
// with a shadow, and labels when a key is tall enough. As a Component it can
// sit OUTSIDE a scrolling viewport (a sticky gutter); as a static painter it
// is also used by ebs::LyricRoll when the gutter is drawn inline.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <eiffelbs/Fonts.h>
#include <eiffelbs/Theme.h>

#include <algorithm>
#include <vector>

namespace ebs
{

class PianoGutter final : public juce::Component
{
public:
    /** `intervals` are semitone offsets from `rootPc` (0 = C). An empty set
        means "no scale": keys keep the neutral palette. */
    void setPitchRange (int low, int high) noexcept
    {
        low_ = juce::jlimit (0, 127, juce::jmin (low, high));
        high_ = juce::jlimit (0, 127, juce::jmax (low, high));
        repaint();
    }
    void setScale (int rootPc, const std::vector<int>& intervals) noexcept
    {
        root_ = ((rootPc % 12) + 12) % 12;
        intervals_ = intervals;
        repaint();
    }
    int lowPitch() const noexcept { return low_; }
    int highPitch() const noexcept { return high_; }
    int widthForKeys() const noexcept { return 52; }

    void paint (juce::Graphics& g) override
    {
        const auto rows = juce::jmax (1, high_ - low_ + 1);
        drawVertical (g, getLocalBounds(), low_, high_,
                      (double) getHeight() / (double) rows,
                      root_, intervals_);
    }

    /** Paint one white/black key per semitone row into `area`. The pitch
        range and row height must be the caller's GRID values so keys line up
        with the note rows. */
    static void drawVertical (juce::Graphics& g, juce::Rectangle<int> area,
                              int low, int high, double rowH,
                              int rootPc, const std::vector<int>& intervals)
    {
        if (area.isEmpty() || high < low)
            return;
        const juce::Colour whiteKey (0xffffffff);
        const juce::Colour blackKey (0xff1a1a1a);
        const juce::Colour border (0xff333333);
        const juce::Colour text (0xff000000);
        const juce::Colour inScale (0xff1a9af0);   // ARGB: alpha must be FF
        static const char* names[12] = {
            "C", "C#", "D", "D#", "E", "F",
            "F#", "G", "G#", "A", "A#", "B" };
        const auto isBlack = [] (int pitch)
        {
            const int pc = ((pitch % 12) + 12) % 12;
            return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
        };
        const auto isInScale = [rootPc, &intervals] (int pitch)
        {
            if (intervals.empty())
                return false;
            const int pc = ((pitch % 12) + 12) % 12;
            int offset = pc - rootPc;
            if (offset < 0) offset += 12;
            return std::find (intervals.begin(), intervals.end(), offset)
                   != intervals.end();
        };

        const float whiteW = (float) area.getWidth();
        const float blackW = whiteW * 0.65f;
        const float top = (float) area.getY();
        const float bottom = (float) area.getBottom();
        const double step = juce::jmax (1.0, rowH);

        // HIGH pitch on TOP, exactly like the grid and like OpenVoxTuner's
        // midiToY (height * (1 - t), t = 1 at the highest note). Getting this
        // backwards painted the keyboard upside down relative to the notes.
        const auto centreY = [&] (int pitch)
        {
            return (float) (top + (high - pitch) * step + step * 0.5);
        };

        juce::Array<int> whites;      // descending pitch: whites[0] is highest
        for (int pitch = high; pitch >= low; --pitch)
            if (! isBlack (pitch))
                whites.add (pitch);
        juce::Array<juce::Rectangle<float>> whiteRects;
        juce::HashMap<int, int> whiteIndex;
        for (int i = 0; i < whites.size(); ++i)
        {
            const float mid = centreY (whites.getUnchecked (i));
            // A white key owns half the gap to each neighbouring white key,
            // which is exactly OpenVoxTuner's "equal cell per white key".
            const float y0 = i == 0 ? top
                : 0.5f * (centreY (whites[i - 1]) + mid);
            const float y1 = i == whites.size() - 1 ? bottom
                : 0.5f * (mid + centreY (whites[i + 1]));
            const juce::Rectangle<float> rect (
                (float) area.getX(), y0, whiteW - 5.0f,
                juce::jmax (1.0f, y1 - y0));
            whiteIndex.set (whites.getUnchecked (i), i);
            whiteRects.add (rect);
            g.setColour (whiteKey);
            g.fillRect (rect);
            // OpenVoxTuner's scale cue: one continuous blue strip down the
            // RIGHT edge of the keyboard, drawn for in-scale keys only.
            if (isInScale (whites.getUnchecked (i)))
            {
                g.setColour (inScale);
                g.fillRect (juce::Rectangle<float> (
                    (float) area.getRight() - 5.0f, rect.getY(), 5.0f,
                    rect.getHeight()));
            }
            g.setColour (border);
            g.drawRect (rect, 1.0f);
            if (rect.getHeight() >= 8.0f)
            {
                const int pitch = whites.getUnchecked (i);
                const int pc = ((pitch % 12) + 12) % 12;
                const juce::String label = pc == 0
                    ? juce::String (names[pc]) + " " + juce::String (pitch / 12 - 1)
                    : juce::String (names[pc]);
                g.setColour (text.withAlpha (0.8f));
                g.setFont (ebs::fontHint());
                g.drawText (label,
                    rect.getX() + 1.0f,
                    rect.getY() + rect.getHeight() * 0.5f - 7.0f,
                    whiteW - 13.0f, 14.0f, juce::Justification::centredRight);
            }
        }
        for (int pitch = high; pitch >= low; --pitch)
        {
            if (! isBlack (pitch)) continue;
            int above = pitch + 1;
            while (above <= high && isBlack (above)) ++above;
            int below = pitch - 1;
            while (below >= low && isBlack (below)) --below;
            if (! whiteIndex.contains (above) || ! whiteIndex.contains (below))
                continue;
            const auto& upper = whiteRects.getUnchecked (whiteIndex[above]);
            const auto& lower = whiteRects.getUnchecked (whiteIndex[below]);
            float keyH = juce::jmin (upper.getHeight(), lower.getHeight()) * 0.65f;
            keyH = juce::jmax (2.0f, keyH);
            float keyTop = lower.getY() - keyH * 0.5f;
            keyTop = juce::jlimit (top, bottom - keyH, keyTop);
            const juce::Rectangle<float> rect (
                (float) area.getX(), keyTop, blackW, keyH);
            g.setColour (juce::Colours::black.withAlpha (0.6f));
            g.fillRect (rect.translated (2.0f, 2.0f));
            juce::ColourGradient grad (blackKey.brighter (0.2f),
                                       (float) area.getX(), keyTop,
                                       blackKey.darker (0.3f),
                                       (float) area.getX() + blackW, keyTop,
                                       false);
            g.setGradientFill (grad);
            g.fillRoundedRectangle (rect, 2.0f);
            if (isInScale (pitch))
            {
                g.setColour (inScale.withAlpha (0.9f));
                g.fillRect (rect.withX (rect.getRight() - 5.0f)
                                .withWidth (5.0f)
                                .withY (rect.getY() + 1.0f)
                                .withHeight (rect.getHeight() - 2.0f));
            }
            g.setColour (border.darker());
            g.drawRoundedRectangle (rect, 2.0f, 1.0f);
        }
    }

private:
    int low_ = 48, high_ = 84;
    int root_ = 0;
    std::vector<int> intervals_;
};

/** Root + scale picker with a one-octave preview. The scale table is the
    OpenVoxTuner set; the control is host-agnostic and reports semitone
    intervals so a host can colour notes without knowing scale theory. */
class ScaleSelector final : public juce::Component,
                            private juce::ComboBox::Listener
{
public:
    struct ScaleDef { juce::String name; std::vector<int> steps; };

    std::function<void (int rootPc, const std::vector<int>& intervals,
                        const juce::String& name)> onScaleChanged;

    ScaleSelector()
    {
        static const char* roots[12] = {
            "C", "C#", "D", "D#", "E", "F",
            "F#", "G", "G#", "A", "A#", "B" };
        for (int i = 0; i < 12; ++i)
            rootBox.addItem (roots[i], i + 1);
        rootBox.setSelectedId (1, juce::dontSendNotification);
        int scaleId = 1;
        for (const auto& s : scales())
            scaleBox.addItem (s.name, scaleId++);
        scaleBox.setSelectedId (1, juce::dontSendNotification);
        rootBox.addListener (this);
        scaleBox.addListener (this);
        addAndMakeVisible (rootBox);
        addAndMakeVisible (scaleBox);
        emitChange();
    }

    void setRoot (int rootPc)
    {
        rootBox.setSelectedId (
            (((rootPc % 12) + 12) % 12) + 1, juce::sendNotification);
    }
    void setScaleName (const juce::String& name)
    {
        scaleBox.setText (name, juce::sendNotification);
    }

    /** Choose a scale by its STEP PATTERN, not by a name. A detector reports
        intervals ("0 2 4 5 7 9 11"); naming that pattern from the outside
        relied on the name matching this widget's own table, so a detection
        that named it differently left the preview showing the OLD scale. */
    bool setScaleBySteps (int rootPc, const std::vector<int>& steps)
    {
        for (const auto& def : scales())
        {
            if (def.steps != steps)
                continue;
            rootBox.setSelectedId ((((rootPc % 12) + 12) % 12) + 1,
                                   juce::sendNotification);
            scaleBox.setText (def.name, juce::sendNotification);
            return true;
        }
        return false;
    }
    int getRootPc() const noexcept { return rootBox.getSelectedId() - 1; }
    std::vector<int> getIntervals() const
    {
        return scaleFor (scaleBox.getText()).steps;
    }
    juce::String getScaleName() const { return scaleBox.getText(); }
    juce::Rectangle<int> previewBounds() const noexcept { return keyboard_; }

    void resized() override
    {
        auto area = getLocalBounds();
        // The preview only takes the room it needs; the combos always keep a
        // real row, so a host that gives this control 50 px still shows text.
        const int comboRow = area.getHeight() >= 66 ? 30
                           : juce::jmax (18, area.getHeight() - 26);
        auto bottom = area.removeFromBottom (juce::jmax (
            0, area.getHeight() - comboRow));
        keyboard_ = bottom.reduced (2, 1);
        rootBox.setBounds (area.removeFromLeft (
            juce::jmax (44, area.getWidth() / 3)).reduced (0, 1));
        area.removeFromLeft (4);
        scaleBox.setBounds (area.reduced (0, 1));
    }

    /** The one-octave preview from the OVT scale widget: white keys, shorter
        black keys, and a blue band on the right of every in-scale key. */
    void paint (juce::Graphics& g) override
    {
        g.fillAll (ebs::bgPanel());
        if (keyboard_.isEmpty())
            return;
        const auto root = getRootPc();
        const auto steps = getIntervals();
        const juce::Colour inScale (0xff1a9af0);   // ARGB: alpha must be FF
        const int whites[7] = { 0, 2, 4, 5, 7, 9, 11 };
        const float w = (float) keyboard_.getWidth() / 7.0f;
        for (int i = 0; i < 7; ++i)
        {
            const juce::Rectangle<float> key (
                (float) keyboard_.getX() + i * w, (float) keyboard_.getY(),
                w, (float) keyboard_.getHeight());
            int offset = whites[i] - root;
            if (offset < 0) offset += 12;
            const bool in = std::find (steps.begin(), steps.end(), offset)
                            != steps.end();
            // OVT fills an in-scale white key BLUE and an out-of-scale one
            // GREY - the whole key reads as a scale member at a glance.
            g.setColour (in ? inScale : juce::Colour (0xff8a8a8a));
            g.fillRect (key);
            g.setColour (juce::Colour (0xff333333));
            g.drawRect (key, 1.0f);
        }
        for (int i = 0; i < 7; ++i)
        {
            const bool hasBlack = i != 2 && i != 6;
            if (! hasBlack) continue;
            const float x = (float) keyboard_.getX() + (i + 1) * w - w * 0.3f;
            const juce::Rectangle<float> key (
                x, (float) keyboard_.getY(), w * 0.6f,
                (float) keyboard_.getHeight() * 0.62f);
            // In the small preview an in-scale BLACK key is filled blue: at
            // this size a 4 px sliver reads as noise, not as information.
            int offset = whites[i] + 1 - root;
            if (offset < 0) offset += 12;
            const bool in = std::find (steps.begin(), steps.end(), offset)
                            != steps.end();
            g.setColour (in ? inScale : juce::Colour (0xff1a1a1a));
            g.fillRoundedRectangle (key, 2.0f);
            if (in)
            {
                g.setColour (juce::Colour (0xff333333));
                g.drawRoundedRectangle (key, 2.0f, 1.0f);
            }
        }
    }

    static ScaleDef scaleFor (const juce::String& name)
    {
        for (const auto& s : scales())
            if (s.name == name)
                return s;
        return scales().front();
    }

private:
    static const std::vector<ScaleDef>& scales()
    {
        static const std::vector<ScaleDef> table {
            { "Major", { 0, 2, 4, 5, 7, 9, 11 } },
            { "Natural Minor", { 0, 2, 3, 5, 7, 8, 10 } },
            { "Dorian", { 0, 2, 3, 5, 7, 9, 10 } },
            { "Mixolydian", { 0, 2, 4, 5, 7, 9, 10 } },
            { "Major Pentatonic", { 0, 2, 4, 7, 9 } },
            { "Minor Pentatonic", { 0, 3, 5, 7, 10 } } };
        return table;
    }
    void emitChange()
    {
        // The preview is drawn from these two combos, so a change must repaint
        // THIS component: notifying the host alone left the keys showing the
        // scale the widget had when it was first built.
        repaint();
        if (onScaleChanged)
            onScaleChanged (getRootPc(), getIntervals(), getScaleName());
    }
    void comboBoxChanged (juce::ComboBox* box) override
    {
        if (box == &rootBox || box == &scaleBox)
            emitChange();
    }

    juce::ComboBox rootBox, scaleBox;
    juce::Rectangle<int> keyboard_;
};

} // namespace ebs
