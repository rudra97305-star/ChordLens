// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <JuceHeader.h>
#include <algorithm>
#include <cmath>

namespace chordlens::ui
{

// Sonder-inspired deep forest obsidian & luminous sage-mint palette
inline const juce::Colour kBgMain {0xff121512};
inline const juce::Colour kBgPanel {0xff181d18};
inline const juce::Colour kBgCard {0xff1f261f};
inline const juce::Colour kBgPill {0xff262e26};
inline const juce::Colour kBorder {0xff2e382e};
inline const juce::Colour kGridLine {0xff212821};

inline const juce::Colour kTextPrimary {0xffeceee8};
inline const juce::Colour kTextSecondary {0xff9aa496};
inline const juce::Colour kTextMuted {0xff636d60};
inline const juce::Colour kOnAccentText {0xff121512};

// Chords: luminous sage / pistachio mint (hero accent)
inline const juce::Colour kChordAccent {0xffa8c686};
inline const juce::Colour kChordGlow {0xffc4daa8};
inline const juce::Colour kChordFill {0xff2a3829};

// Bass: muted eucalyptus teal
inline const juce::Colour kBassAccent {0xff7ec4b6};
inline const juce::Colour kBassGlow {0xff9cd8cc};

// All Notes: warm amber sand
inline const juce::Colour kNoteAccent {0xffe0b46b};
inline const juce::Colour kNoteGlow {0xffedc98a};

inline const juce::Colour kPlayhead {0xffeceee8};
inline const juce::Colour kDanger {0xffd96b5c};

inline juce::String formatTimeMmSs(double seconds)
{
    if (seconds < 0.0 || !std::isfinite(seconds))
        seconds = 0.0;
    const int totalSec = static_cast<int>(std::floor(seconds));
    const int mins = totalSec / 60;
    const int secs = totalSec % 60;
    return juce::String(mins) + ":" + juce::String(secs).paddedLeft('0', 2);
}

class DarkLookAndFeel : public juce::LookAndFeel_V4
{
public:
    DarkLookAndFeel()
    {
        setColour(juce::ComboBox::backgroundColourId, kBgPill);
        setColour(juce::ComboBox::textColourId, kTextPrimary);
        setColour(juce::ComboBox::outlineColourId, kBorder);
        setColour(juce::ComboBox::arrowColourId, kTextSecondary);
        setColour(juce::PopupMenu::backgroundColourId, kBgCard);
        setColour(juce::PopupMenu::textColourId, kTextPrimary);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, kChordFill);
        setColour(juce::PopupMenu::highlightedTextColourId, kChordGlow);
        setColour(juce::TextButton::buttonColourId, kBgPill);
        setColour(juce::TextButton::buttonOnColourId, kChordFill);
        setColour(juce::TextButton::textColourOffId, kTextSecondary);
        setColour(juce::TextButton::textColourOnId, kChordGlow);
        setColour(juce::ToggleButton::textColourId, kTextSecondary);
        setColour(juce::ToggleButton::tickColourId, kChordGlow);
        setColour(juce::ToggleButton::tickDisabledColourId, kTextMuted);
        setColour(juce::Slider::thumbColourId, kChordGlow);
        setColour(juce::Slider::trackColourId, kChordAccent);
        setColour(juce::Slider::backgroundColourId, kBgPill);
        setColour(juce::Slider::textBoxTextColourId, kTextPrimary);
        setColour(juce::Slider::textBoxBackgroundColourId, kBgPanel);
        setColour(juce::Slider::textBoxOutlineColourId, kBorder);
        setColour(juce::TextEditor::backgroundColourId, kBgPill);
        setColour(juce::TextEditor::textColourId, kTextPrimary);
        setColour(juce::TextEditor::outlineColourId, kBorder);
    }

    void drawButtonBackground(juce::Graphics& g,
                              juce::Button& button,
                              const juce::Colour& backgroundColour,
                              bool shouldDrawButtonAsHighlighted,
                              bool shouldDrawButtonAsDown) override
    {
        auto bounds = button.getLocalBounds().toFloat().reduced(0.5f);
        auto base = backgroundColour;
        if (shouldDrawButtonAsDown)
            base = base.brighter(0.10f);
        else if (shouldDrawButtonAsHighlighted)
            base = base.brighter(0.06f);

        g.setColour(base);
        g.fillRoundedRectangle(bounds, 6.0f);
        g.setColour(kBorder);
        g.drawRoundedRectangle(bounds, 6.0f, 1.0f);
    }

    void drawToggleButton(juce::Graphics& g,
                          juce::ToggleButton& button,
                          bool shouldDrawButtonAsHighlighted,
                          bool /*shouldDrawButtonAsDown*/) override
    {
        const float boxSize = 15.0f;
        const float cy = static_cast<float>(button.getHeight()) * 0.5f;
        const juce::Rectangle<float> box(2.0f, cy - boxSize * 0.5f, boxSize, boxSize);

        const bool ticked = button.getToggleState();
        g.setColour(ticked ? kChordFill : kBgPill);
        g.fillRoundedRectangle(box, 4.0f);
        g.setColour(ticked ? kChordAccent : (shouldDrawButtonAsHighlighted ? kTextSecondary : kBorder));
        g.drawRoundedRectangle(box, 4.0f, 1.1f);

        if (ticked)
        {
            juce::Path tick;
            tick.startNewSubPath(box.getX() + 3.5f, box.getCentreY() + 0.5f);
            tick.lineTo(box.getX() + 6.5f, box.getBottom() - 4.0f);
            tick.lineTo(box.getRight() - 3.2f, box.getY() + 3.8f);
            g.setColour(kChordGlow);
            g.strokePath(tick, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        g.setColour(ticked ? kTextPrimary : kTextSecondary);
        g.setFont(juce::FontOptions(11.5f));
        g.drawFittedText(button.getButtonText(),
                         button.getLocalBounds().withTrimmedLeft(22),
                         juce::Justification::centredLeft,
                         1);
    }

    void drawLinearSlider(juce::Graphics& g,
                          int x,
                          int y,
                          int width,
                          int height,
                          float sliderPos,
                          float /*minSliderPos*/,
                          float /*maxSliderPos*/,
                          juce::Slider::SliderStyle style,
                          juce::Slider& slider) override
    {
        if (style != juce::Slider::LinearHorizontal)
        {
            LookAndFeel_V4::drawLinearSlider(g, x, y, width, height, sliderPos, 0.0f, 0.0f, style, slider);
            return;
        }

        const float trackH = 4.0f;
        const float cy = static_cast<float>(y) + static_cast<float>(height) * 0.5f;
        const float left = static_cast<float>(x);
        const float right = left + static_cast<float>(width);

        g.setColour(kBgPill);
        g.fillRoundedRectangle(left, cy - trackH * 0.5f, static_cast<float>(width), trackH, 2.0f);

        const float fillW = std::clamp(sliderPos - left, 0.0f, static_cast<float>(width));
        if (fillW > 0.5f)
        {
            juce::ColourGradient grad(kChordAccent, left, cy, kChordGlow, right, cy, false);
            g.setGradientFill(grad);
            g.fillRoundedRectangle(left, cy - trackH * 0.5f, fillW, trackH, 2.0f);
        }

        const float thumbR = 5.5f;
        g.setColour(kTextPrimary);
        g.fillEllipse(sliderPos - thumbR, cy - thumbR, thumbR * 2.0f, thumbR * 2.0f);
    }
};

} // namespace chordlens::ui
