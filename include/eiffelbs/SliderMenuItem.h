// SliderMenuItem.h
// eiffelbs-ui - a titled slider as a PopupMenu custom item.
//
// Copyright (C) 2026 EiffelBS. Licensed under AGPLv3.
//
// WHY THIS EXISTS: several controls pair a toggle with a LEVEL - how many
// attack marks to show, how strong an effect is - and the level used to
// need a permanent slider slot next to the toggle, crowding every toolbar
// and transport row it sat in. The level belongs behind the chevron, next
// to the other options of the same layer: it appears when the reader asks
// for it and leaves the row compact the rest of the time.
//
// USAGE (the JUCE contract, spelled out because the lifetime rule bites):
//   auto* item = new ebs::SliderMenuItem ("Level", 0.0, 1.0, value);
//   item->onValueChanged = [this] (double v) { ... };
//   menu.addCustomItem (0, *item, SliderMenuItem::preferredWidth,
//                       SliderMenuItem::preferredHeight, false);
//   menuKeepAlive.reset (item);   // delete it when the menu has hidden
// The addCustomItem overload used here does NOT take ownership: the caller
// must keep the item alive until after the menu is hidden (JUCE's own
// rule). `triggerMenuItemAutomaticallyWhenClicked = false` keeps the menu
// open while the reader drags, so the change can be heard/seen live.
//
// Native macOS menus do not support custom components (JUCE limitation);
// on that platform the item degrades to a plain row the host cannot fill.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

#include "eiffelbs/Fonts.h"
#include "eiffelbs/MiniSlider.h"
#include "eiffelbs/Theme.h"

namespace ebs
{

class SliderMenuItem : public juce::Component
{
public:
    static constexpr int preferredWidth = 200;
    static constexpr int preferredHeight = 38;

    SliderMenuItem (const juce::String& title, double minimum, double maximum,
                    double initialValue, double step = 0.0)
    {
        titleLabel.setText (title, juce::dontSendNotification);
        titleLabel.setFont (ebs::fontHint());
        titleLabel.setColour (juce::Label::textColourId, ebs::textDim());
        addAndMakeVisible (titleLabel);

        addAndMakeVisible (slider);
        slider.setSliderStyle (juce::Slider::LinearHorizontal);
        slider.setRange (minimum, maximum, step);
        slider.setValue (initialValue, juce::dontSendNotification);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider.onValueChange = [this]
        {
            if (onValueChanged != nullptr)
                onValueChanged (slider.getValue());
        };
    }

    double getValue() const noexcept { return slider.getValue(); }

    void setValue (double value, juce::NotificationType notification)
    {
        slider.setValue (value, notification);
    }

    /** Live drag notification (fires while the reader drags, not only on
        release) - the host applies the level immediately. */
    std::function<void (double)> onValueChanged;

    // === Test seams =====================================================
    double valueForTest() const noexcept { return slider.getValue(); }
    juce::Rectangle<int> sliderBoundsForTest() const noexcept
    {
        return slider.getLocalBounds().translated (slider.getX(), slider.getY());
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (10, 2);
        titleLabel.setBounds (area.removeFromTop (14));
        slider.setBounds (area);
    }

private:
    juce::Label titleLabel;
    MiniSlider slider;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SliderMenuItem)
};

} // namespace ebs
