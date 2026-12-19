// GuidedTour.h
// eiffelbs-ui - shared spotlight tour overlay (EiffelBS design system).
//
// A first-run / help tour: the whole host surface is dimmed except a
// spotlight hole around one caller-chosen control at a time, with a text
// bubble beside it (Back / Next / Finish / Skip). Built for OpenVoxTuner's
// onboarding (#136) but deliberately generic: strings, steps and targets
// all come from the caller, theming rides ebs::Theme, and there is no host
// logic inside - a host that needs a step on a hidden tab switches to it
// from the onStepChanged callback before the step is laid out.
//
// Non-blocking by contract: hitTest() returns false inside the spotlight
// hole (outside the bubble), so the highlighted control stays interactive
// mid-tour; everywhere else the overlay owns the click. The bubble and its
// buttons own their own rectangle even when a large hole runs underneath it
// (a tall target such as a sidebar would otherwise let a click on Next fall
// through to the row below). The hole and bubble are recomputed from the
// target's live bounds on every paint/resize - anchor on the component,
// never on frozen coordinates - and refreshAnchor() re-lays out after a
// host-driven tab or fold change.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <eiffelbs/Theme.h>
#include <eiffelbs/Fonts.h>

#include <functional>
#include <utility>
#include <vector>

namespace ebs
{

class GuidedTour : public juce::Component
{
public:
    struct Step
    {
        juce::Component* target = nullptr;  // spotlighted control (nullptr = centred, no hole)
        juce::String title;
        juce::String body;
        // Optional sub-rectangle of the target (target-local coords) to
        // spotlight instead of the whole component - for regions drawn
        // inside a larger component's paint (headers, legend boxes).
        juce::Rectangle<int> targetSubRect;
        bool hasSubRect = false;
    };

    struct Labels
    {
        juce::String back;
        juce::String next;
        juce::String finish;
        juce::String skip;
    };

    GuidedTour()
    {
        backButton.setWantsKeyboardFocus (false);
        nextButton.setWantsKeyboardFocus (false);
        skipButton.setWantsKeyboardFocus (false);

        backButton.setColour (juce::TextButton::textColourOffId, ebs::textDim());
        nextButton.setColour (juce::TextButton::buttonColourId, ebs::accent());
        nextButton.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
        nextButton.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
        skipButton.setColour (juce::TextButton::textColourOffId, ebs::textDim());

        backButton.onClick = [this] { if (currentStep > 0) goToStep (currentStep - 1); };
        nextButton.onClick = [this]
        {
            if (currentStep >= (int) steps.size() - 1)
                stop (true);
            else
                goToStep (currentStep + 1);
        };
        skipButton.onClick = [this] { stop (false); };

        addAndMakeVisible (backButton);
        addAndMakeVisible (nextButton);
        addAndMakeVisible (skipButton);
        setVisible (false);
    }

    void setSteps (std::vector<Step> newSteps, Labels newLabels = {})
    {
        steps = std::move (newSteps);
        labels = newLabels;
        if (labels.back.isEmpty())   labels.back   = "Back";
        if (labels.next.isEmpty())   labels.next   = "Next";
        if (labels.finish.isEmpty()) labels.finish = "Finish";
        if (labels.skip.isEmpty())   labels.skip   = "Skip tour";
        applyLabels();

        if (isShowing())
        {
            currentStep = juce::jlimit (0, juce::jmax (0, (int) steps.size() - 1), currentStep);
            layoutBubble();
            repaint();
        }
    }

    void setOnStepChanged (std::function<void (int)> fn) { onStepChanged = std::move (fn); }
    void setOnFinished (std::function<void (bool)> fn)    { onFinished = std::move (fn); }

    /** Show the tour over the parent component (add this component to the
        host first). Starts at step 0. */
    void start()
    {
        if (steps.empty() || getParentComponent() == nullptr)
            return;

        currentStep = 0;
        setBounds (getParentComponent()->getLocalBounds());
        setVisible (true);
        toFront (true);
        goToStep (0);
    }

    void stop (bool completed)
    {
        if (! isVisible())
            return;

        setVisible (false);
        if (onFinished)
            onFinished (completed);
    }

    bool isShowing() const noexcept { return isVisible(); }
    int getCurrentStep() const noexcept { return currentStep; }
    int getNumSteps() const noexcept { return (int) steps.size(); }
    /** The bubble rectangle in tour-local coordinates (test seam). */
    juce::Rectangle<int> bubbleBoundsForTest() const noexcept { return bubbleRect; }

    /** Navigate programmatically (also used by the buttons). The host
        callback fires first, so a tab switch it performs is already
        reflected in the target bounds when the step is laid out. */
    void goToStep (int index)
    {
        if (steps.empty())
            return;

        currentStep = juce::jlimit (0, (int) steps.size() - 1, index);
        if (onStepChanged)
            onStepChanged (currentStep);

        applyLabels();
        layoutBubble();
        repaint();
    }

    /** Recompute hole + bubble after a host layout/tab change. */
    void refreshAnchor()
    {
        layoutBubble();
        repaint();
    }

    bool hitTest (int x, int y) override
    {
        // The bubble owns its whole rectangle, even where a large spotlight
        // hole lies underneath: without this, a click on Next inside the
        // hole reached the anchor (a sidebar row) instead of the button.
        return bubbleRect.contains (x, y) || ! getHoleRect().contains (x, y);
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey)
        {
            stop (false);
            return true;
        }
        return false;
    }

    void paint (juce::Graphics& g) override
    {
        const auto hole = getHoleRect();
        const auto boundsF = getLocalBounds().toFloat();

        g.setColour (juce::Colour (0xB3000000));
        if (hole.isEmpty())
        {
            g.fillRect (boundsF);
        }
        else
        {
            // Four dimmed rectangles around the hole (no fill-rule games).
            g.fillRect (boundsF.withBottom ((float) hole.getY()));
            g.fillRect (boundsF.withTop ((float) hole.getBottom()));
            g.fillRect (juce::Rectangle<float> (0.0f, (float) hole.getY(),
                                                 (float) hole.getX(), (float) hole.getHeight()));
            g.fillRect (juce::Rectangle<float> ((float) hole.getRight(), (float) hole.getY(),
                                                 boundsF.getWidth() - (float) hole.getRight(),
                                                 (float) hole.getHeight()));

            g.setColour (ebs::accent().withAlpha (0.9f));
            g.drawRoundedRectangle (hole.toFloat(), 6.0f, 1.5f);
        }

        drawBubble (g);
    }

    void resized() override { layoutBubble(); }

    void parentSizeChanged() override
    {
        if (auto* parent = getParentComponent())
            setBounds (parent->getLocalBounds());
        repaint();
    }

private:
    // ---- geometry -------------------------------------------------------

    juce::Rectangle<int> getHoleRect() const
    {
        if (currentStep < 0 || currentStep >= (int) steps.size())
            return {};

        const auto& step = steps[(size_t) currentStep];
        auto* target = step.target;
        if (target == nullptr || target->getParentComponent() == nullptr)
            return {};

        const auto localRect = step.hasSubRect ? step.targetSubRect : target->getLocalBounds();
        auto hole = getLocalArea (target, localRect).expanded (6);
        return hole.getIntersection (getLocalBounds());
    }

    static std::vector<juce::String> wrapLines (const juce::String& text,
                                                 const juce::Font& font, int maxWidthPx)
    {
        std::vector<juce::String> lines;
        const auto words = juce::StringArray::fromTokens (text, " \t\r\n", "");
        juce::String line;

        for (auto& word : words)
        {
            const juce::String candidate = line.isEmpty() ? word : line + " " + word;
            if (! line.isEmpty()
                 && juce::GlyphArrangement::getStringWidth (font, candidate) > (float) maxWidthPx)
            {
                lines.push_back (line);
                line = word;
            }
            else
            {
                line = candidate;
            }
        }
        if (line.isNotEmpty())
            lines.push_back (line);
        return lines;
    }

    void layoutBubble()
    {
        if (currentStep < 0 || currentStep >= (int) steps.size() || getWidth() <= 0)
            return;

        const auto& step = steps[(size_t) currentStep];
        const int parentW = getWidth();
        const int parentH = getHeight();
        const int pad = 12;
        const int bubbleW = juce::jmin (304, juce::jmax (200, parentW - 16));
        const int textW = bubbleW - 2 * pad;

        const auto titleFont = ebs::fontPanelTitle();
        const auto bodyFont = ebs::fontBody();
        const auto bodyLines = wrapLines (step.body, bodyFont, textW);
        const float lineH = bodyFont.getHeight() * 1.3f;

        const int buttonsH = 26;
        const int bubbleH = pad + (int) std::ceil (titleFont.getHeight()) + 6
                          + (int) std::ceil (lineH * (float) bodyLines.size())
                          + 10 + buttonsH + pad;

        const auto hole = getHoleRect();
        int x = (parentW - bubbleW) / 2;
        int y = (parentH - bubbleH) / 2;
        if (! hole.isEmpty())
        {
            x = juce::jlimit (8, juce::jmax (8, parentW - 8 - bubbleW),
                              hole.getCentreX() - bubbleW / 2);

            const int belowY = hole.getBottom() + 12;
            const int aboveY = hole.getY() - 12 - bubbleH;
            if (belowY + bubbleH <= parentH - 8)
                y = belowY;
            else if (aboveY >= 8)
                y = aboveY;
            else
                y = juce::jlimit (8, juce::jmax (8, parentH - 8 - bubbleH), hole.getCentreY() - bubbleH / 2);
        }

        bubbleRect = { x, y, bubbleW, bubbleH };

        const int buttonY = bubbleRect.getBottom() - pad - buttonsH;
        skipButton.setBounds (bubbleRect.getX() + pad, buttonY, 88, buttonsH);
        nextButton.setBounds (bubbleRect.getRight() - pad - 92, buttonY, 92, buttonsH);
        backButton.setBounds (nextButton.getX() - 8 - 72, buttonY, 72, buttonsH);
    }

    void applyLabels()
    {
        backButton.setButtonText (labels.back);
        skipButton.setButtonText (labels.skip);
        nextButton.setButtonText (currentStep >= (int) steps.size() - 1 ? labels.finish : labels.next);
        backButton.setVisible (currentStep > 0);
    }

    void drawBubble (juce::Graphics& g)
    {
        if (bubbleRect.isEmpty() || currentStep < 0 || currentStep >= (int) steps.size())
            return;

        const auto& step = steps[(size_t) currentStep];
        const int pad = 12;

        g.setColour (ebs::bgPanel());
        g.fillRoundedRectangle (bubbleRect.toFloat(), 8.0f);
        // Accent border: the neutral panel border disappeared when the
        // bubble sat over a same-tone panel (the Library sidebar).
        g.setColour (ebs::accent());
        g.drawRoundedRectangle (bubbleRect.toFloat().reduced (0.5f), 8.0f, 1.5f);

        const auto titleFont = ebs::fontPanelTitle();
        const auto bodyFont = ebs::fontBody();
        const auto textArea = bubbleRect.reduced (pad);
        const int titleH = (int) std::ceil (titleFont.getHeight());

        g.setFont (titleFont);
        g.setColour (ebs::text());
        g.drawText (step.title, textArea.getX(), textArea.getY(),
                    textArea.getWidth() - 44, titleH,
                    juce::Justification::centredLeft);

        g.setColour (ebs::textDim());
        g.drawText (juce::String (currentStep + 1) + " / " + juce::String ((int) steps.size()),
                    textArea.getRight() - 44, textArea.getY(), 44, titleH,
                    juce::Justification::centredRight);

        g.setFont (bodyFont);
        const float lineH = bodyFont.getHeight() * 1.3f;
        int ly = textArea.getY() + titleH + 6;
        for (auto& line : wrapLines (step.body, bodyFont, textArea.getWidth()))
        {
            g.drawText (line, textArea.getX(), ly, textArea.getWidth(), (int) std::ceil (lineH),
                        juce::Justification::centredLeft);
            ly += (int) std::ceil (lineH);
        }
    }

    // ---- members --------------------------------------------------------

    std::vector<Step> steps;
    Labels labels;
    int currentStep = 0;
    std::function<void (int)> onStepChanged;
    std::function<void (bool)> onFinished;

    juce::TextButton backButton, nextButton, skipButton;
    juce::Rectangle<int> bubbleRect;
};

} // namespace ebs