// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#include "PianoRollComponent.h"
#include "Theme.h"

#include <algorithm>
#include <cmath>

namespace chordlens
{

PianoRollComponent::PianoRollComponent() = default;

void PianoRollComponent::setData(const AnalysisResult& result, AuditionViewMode viewMode, double activeBpm)
{
    mResult = result;
    mViewMode = viewMode;
    mActiveBpm = activeBpm;
    repaint();
}

void PianoRollComponent::setPlayheadTime(double timeSec)
{
    if (std::abs(timeSec - mPlayhead) > 1.0e-4)
    {
        mPlayhead = timeSec;
        repaint();
    }
}

float PianoRollComponent::timeToX(double t) const
{
    if (mResult.durationSeconds <= 0.0)
        return 4.0f;
    const double norm = std::clamp(t / mResult.durationSeconds, 0.0, 1.0);
    return 4.0f + static_cast<float>(norm) * static_cast<float>(getWidth() - 8);
}

double PianoRollComponent::xToTime(float x) const
{
    if (mResult.durationSeconds <= 0.0 || getWidth() <= 8)
        return 0.0;
    const float norm = std::clamp((x - 4.0f) / static_cast<float>(getWidth() - 8), 0.0f, 1.0f);
    return static_cast<double>(norm) * mResult.durationSeconds;
}

float PianoRollComponent::midiToY(float midiPitch) const
{
    const float gridTop = 4.0f;
    const float gridBottom = static_cast<float>(getHeight() - kRulerHeight - 4);
    const float gridH = std::max(10.0f, gridBottom - gridTop);
    const float norm = std::clamp((midiPitch - static_cast<float>(kLowestMidi)) / static_cast<float>(kHighestMidi - kLowestMidi), 0.0f, 1.0f);
    return gridBottom - norm * gridH;
}

void PianoRollComponent::paint(juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();
    auto gridRect = bounds.withTrimmedBottom(static_cast<float>(kRulerHeight));
    auto rulerRect = bounds.removeFromBottom(static_cast<float>(kRulerHeight));

    g.setColour(ui::kBgPanel);
    g.fillRoundedRectangle(gridRect, 8.0f);
    g.setColour(ui::kBorder);
    g.drawRoundedRectangle(gridRect, 8.0f, 1.0f);

    // Subtle horizontal semitone lanes & octave markers
    const float laneH = std::max(2.0f, gridRect.getHeight() / static_cast<float>(kHighestMidi - kLowestMidi));
    for (int m = kLowestMidi; m <= kHighestMidi; ++m)
    {
        const float y = midiToY(static_cast<float>(m));
        const int pc = m % 12;
        if (pc == 0)
        {
            g.setColour(ui::kGridLine.brighter(0.25f));
            g.drawHorizontalLine(static_cast<int>(y), gridRect.getX() + 4.0f, gridRect.getRight() - 4.0f);
        }
        else if (pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10)
        {
            g.setColour(ui::kBgMain.withAlpha(0.35f));
            g.fillRect(gridRect.getX() + 4.0f, y - laneH * 0.5f, gridRect.getWidth() - 8.0f, laneH);
        }
    }

    if (!mResult.valid || mResult.durationSeconds <= 0.0)
    {
        g.setColour(ui::kTextMuted);
        g.setFont(juce::FontOptions(13.0f));
        g.drawText("Piano roll preview will appear here after analysis", gridRect, juce::Justification::centred);
        return;
    }

    // Vertical beat grid lines
    g.setColour(ui::kGridLine);
    for (double bt : mResult.tempo.beatTimes)
    {
        const float x = timeToX(bt);
        g.drawVerticalLine(static_cast<int>(x), gridRect.getY() + 4.0f, gridRect.getBottom() - 4.0f);
    }

    const float noteBarH = std::max(4.5f, laneH * 1.15f);

    // Helper for glowing note bar
    auto drawGlowingBar = [&](float x0, float x1, float yCenter, juce::Colour glowCol, juce::Colour coreCol) {
        const float w = std::max(3.5f, x1 - x0);
        juce::Rectangle<float> outer(x0 - 1.0f, yCenter - noteBarH * 0.72f, w + 2.0f, noteBarH * 1.44f);
        juce::Rectangle<float> inner(x0, yCenter - noteBarH * 0.5f, w, noteBarH);
        g.setColour(glowCol.withAlpha(0.28f));
        g.fillRoundedRectangle(outer, noteBarH * 0.6f);
        g.setColour(coreCol);
        g.fillRoundedRectangle(inner, noteBarH * 0.45f);
    };

    // 1. Melodic / All Transcribed Notes (green) in AllNotes mode
    if (mViewMode == AuditionViewMode::AllNotes)
    {
        for (const auto& ne : mResult.displayNotes)
        {
            const float x0 = timeToX(ne.startTime);
            const float x1 = timeToX(ne.endTime);
            const float y = midiToY(static_cast<float>(ne.midiPitch));
            drawGlowingBar(x0, x1, y, ui::kNoteGlow, ui::kNoteAccent);
        }
    }
    else
    {
        // 2. Chord voicings (purple glow like screenshot)
        for (const auto& ch : mResult.displayChords)
        {
            if (ch.isNoChord())
                continue;
            const float x0 = timeToX(ch.startTime);
            const float x1 = timeToX(ch.endTime);
            for (int pitch : ch.getMidiVoicing(3))
            {
                const float y = midiToY(static_cast<float>(pitch));
                drawGlowingBar(x0, x1, y, ui::kChordGlow, ui::kChordGlow.brighter(0.25f));
            }
        }

        // 3. Bass notes + 808 slide trajectories (electric cyan/blue glow like screenshot)
        if (mViewMode == AuditionViewMode::ChordsAndBass)
        {
            for (const auto& bn : mResult.displayBassNotes)
            {
                const float x0 = timeToX(bn.startTime);
                const float x1 = timeToX(bn.endTime);
                const float y = midiToY(static_cast<float>(bn.midiPitch));
                drawGlowingBar(x0, x1, y, ui::kBassAccent, ui::kBassGlow.brighter(0.25f));

                if (bn.hasSlide && bn.pitchBends.size() >= 2)
                {
                    juce::Path slidePath;
                    for (size_t i = 0; i < bn.pitchBends.size(); ++i)
                    {
                        const float sx = timeToX(bn.startTime + bn.pitchBends[i].first);
                        const float sy = midiToY(static_cast<float>(bn.midiPitch) + bn.pitchBends[i].second);
                        if (i == 0)
                            slidePath.startNewSubPath(sx, sy);
                        else
                            slidePath.lineTo(sx, sy);
                    }
                    g.setColour(ui::kBassAccent.brighter(0.4f));
                    g.strokePath(slidePath, juce::PathStrokeType(2.0f));
                }
            }
        }
    }

    // Playhead vertical glow
    const float px = timeToX(mPlayhead);
    g.setColour(ui::kChordGlow.withAlpha(0.22f));
    g.fillRect(px - 3.0f, gridRect.getY() + 2.0f, 6.0f, gridRect.getHeight() - 4.0f);
    g.setColour(ui::kPlayhead);
    g.drawLine(px, gridRect.getY() + 2.0f, px, gridRect.getBottom() - 2.0f, 1.5f);

    // Time ruler along bottom (matching 0:00, 0:29, 0:59... style)
    g.setColour(ui::kTextMuted);
    g.setFont(juce::FontOptions(11.0f));
    constexpr int kTicks = 5;
    for (int i = 0; i < kTicks; ++i)
    {
        const double frac = static_cast<double>(i) / static_cast<double>(kTicks - 1);
        const double t = frac * mResult.durationSeconds;
        const float tx = timeToX(t);
        const int drawX = std::clamp(static_cast<int>(tx) - 18, 4, std::max(4, getWidth() - 42));
        const auto just = (i == 0) ? juce::Justification::centredLeft
                                   : (i == kTicks - 1 ? juce::Justification::centredRight : juce::Justification::centred);
        g.drawText(ui::formatTimeMmSs(t), drawX, static_cast<int>(rulerRect.getY()), 38, kRulerHeight, just);
    }
}

void PianoRollComponent::mouseDown(const juce::MouseEvent& e)
{
    if (mResult.valid && mResult.durationSeconds > 0.0 && onSeek)
        onSeek(xToTime(static_cast<float>(e.x)));
}

void PianoRollComponent::mouseDrag(const juce::MouseEvent& e)
{
    if (mResult.valid && mResult.durationSeconds > 0.0 && onSeek)
        onSeek(xToTime(static_cast<float>(e.x)));
}

} // namespace chordlens
