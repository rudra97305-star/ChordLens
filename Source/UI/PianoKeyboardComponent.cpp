// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#include "PianoKeyboardComponent.h"
#include "Theme.h"

#include <algorithm>

namespace chordlens
{

PianoKeyboardComponent::PianoKeyboardComponent() = default;

bool PianoKeyboardComponent::isBlackKey(int midi)
{
    const int pc = midi % 12;
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

void PianoKeyboardComponent::setActiveNotes(const ActivePlaybackNotes& active)
{
    mActive = active;
    repaint();
}

juce::Rectangle<float> PianoKeyboardComponent::getKeyRect(int midi) const
{
    int totalWhite = 0;
    for (int m = kStartMidi; m <= kEndMidi; ++m)
    {
        if (!isBlackKey(m))
            ++totalWhite;
    }

    const float whiteW = static_cast<float>(getWidth()) / static_cast<float>(std::max(1, totalWhite));
    const float fullH = static_cast<float>(getHeight());

    int whiteBefore = 0;
    for (int m = kStartMidi; m < midi; ++m)
    {
        if (!isBlackKey(m))
            ++whiteBefore;
    }

    if (!isBlackKey(midi))
    {
        return {static_cast<float>(whiteBefore) * whiteW, 0.0f, whiteW - 1.0f, fullH};
    }
    else
    {
        const float blackW = whiteW * 0.62f;
        const float blackH = fullH * 0.62f;
        return {static_cast<float>(whiteBefore) * whiteW - blackW * 0.5f, 0.0f, blackW, blackH};
    }
}

int PianoKeyboardComponent::hitTestKey(juce::Point<int> pos) const
{
    const auto pt = pos.toFloat();
    // Black keys sit on top of white keys
    for (int m = kStartMidi; m <= kEndMidi; ++m)
    {
        if (isBlackKey(m) && getKeyRect(m).contains(pt))
            return m;
    }
    for (int m = kStartMidi; m <= kEndMidi; ++m)
    {
        if (!isBlackKey(m) && getKeyRect(m).contains(pt))
            return m;
    }
    return -1;
}

void PianoKeyboardComponent::paint(juce::Graphics& g)
{
    g.fillAll(ui::kBgMain);

    auto getHighlight = [&](int midi, juce::Colour& outCol) -> bool {
        if (midi == mPressedKey)
        {
            outCol = ui::kChordGlow;
            return true;
        }
        if (std::find(mActive.bassNotes.begin(), mActive.bassNotes.end(), midi) != mActive.bassNotes.end())
        {
            outCol = ui::kBassAccent;
            return true;
        }
        if (std::find(mActive.chordNotes.begin(), mActive.chordNotes.end(), midi) != mActive.chordNotes.end())
        {
            outCol = ui::kChordAccent;
            return true;
        }
        if (std::find(mActive.melodicNotes.begin(), mActive.melodicNotes.end(), midi) != mActive.melodicNotes.end())
        {
            outCol = ui::kNoteAccent;
            return true;
        }
        return false;
    };

    // Draw white keys first
    for (int m = kStartMidi; m <= kEndMidi; ++m)
    {
        if (isBlackKey(m))
            continue;
        const auto r = getKeyRect(m);
        juce::Colour hl;
        if (getHighlight(m, hl))
        {
            juce::ColourGradient grad(hl.brighter(0.12f), r.getX(), r.getY(), hl.darker(0.10f), r.getX(), r.getBottom(), false);
            g.setGradientFill(grad);
            g.fillRoundedRectangle(r, 3.0f);
            g.setColour(hl.brighter(0.25f));
            g.drawRoundedRectangle(r, 3.0f, 1.2f);
        }
        else
        {
            juce::ColourGradient grad(juce::Colour(0xffeceee6), r.getX(), r.getY(), juce::Colour(0xffd2d6ca), r.getX(), r.getBottom(), false);
            g.setGradientFill(grad);
            g.fillRoundedRectangle(r, 3.0f);
        }

        if (m % 12 == 0)
        {
            g.setColour(getHighlight(m, hl) ? ui::kOnAccentText : ui::kTextMuted);
            g.setFont(juce::FontOptions(10.0f, juce::Font::bold));
            g.drawText(midiNoteName(m), r.withTrimmedTop(r.getHeight() - 18.0f), juce::Justification::centred);
        }
    }

    // Draw black keys
    for (int m = kStartMidi; m <= kEndMidi; ++m)
    {
        if (!isBlackKey(m))
            continue;
        const auto r = getKeyRect(m);
        juce::Colour hl;
        if (getHighlight(m, hl))
        {
            g.setColour(hl);
            g.fillRoundedRectangle(r, 2.5f);
            g.setColour(hl.brighter(0.30f));
            g.drawRoundedRectangle(r, 2.5f, 1.0f);
        }
        else
        {
            juce::ColourGradient grad(juce::Colour(0xff272d26), r.getX(), r.getY(), juce::Colour(0xff121512), r.getX(), r.getBottom(), false);
            g.setGradientFill(grad);
            g.fillRoundedRectangle(r, 2.5f);
            g.setColour(juce::Colour(0xff0b0d0b));
            g.drawRoundedRectangle(r, 2.5f, 1.0f);
        }
    }
}

void PianoKeyboardComponent::mouseDown(const juce::MouseEvent& e)
{
    const int key = hitTestKey(e.getPosition());
    if (key >= 0)
    {
        mPressedKey = key;
        if (onManualKey)
            onManualKey(key, true);
        repaint();
    }
}

void PianoKeyboardComponent::mouseUp(const juce::MouseEvent&)
{
    if (mPressedKey >= 0)
    {
        const int prev = mPressedKey;
        mPressedKey = -1;
        if (onManualKey)
            onManualKey(prev, false);
        repaint();
    }
}

} // namespace chordlens
