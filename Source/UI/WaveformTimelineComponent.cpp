// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#include "WaveformTimelineComponent.h"
#include "Theme.h"

#include <algorithm>
#include <cmath>

namespace chordlens
{

WaveformTimelineComponent::WaveformTimelineComponent() = default;

void WaveformTimelineComponent::setData(const std::vector<std::pair<float, float>>& peaks,
                                        const std::vector<ChordEvent>& chords,
                                        const std::vector<double>& beatTimes,
                                        double durationSeconds)
{
    mPeaks = peaks;
    mChords = chords;
    mBeatTimes = beatTimes;
    mDuration = std::max(0.0, durationSeconds);
    repaint();
}

void WaveformTimelineComponent::setPlayheadTime(double timeSec)
{
    if (std::abs(timeSec - mPlayhead) > 1.0e-4)
    {
        mPlayhead = timeSec;
        repaint();
    }
}

juce::Rectangle<int> WaveformTimelineComponent::getWaveformArea() const
{
    auto r = getLocalBounds().reduced(2, 2);
    return r.removeFromTop(std::max(34, static_cast<int>(r.getHeight() * 0.54f)));
}

juce::Rectangle<int> WaveformTimelineComponent::getChordArea() const
{
    auto r = getLocalBounds().reduced(2, 2);
    r.removeFromTop(std::max(34, static_cast<int>(r.getHeight() * 0.54f)) + 4);
    return r;
}

double WaveformTimelineComponent::xToTime(float x) const
{
    if (mDuration <= 0.0 || getWidth() <= 4)
        return 0.0;
    const float norm = std::clamp((x - 2.0f) / static_cast<float>(getWidth() - 4), 0.0f, 1.0f);
    return static_cast<double>(norm) * mDuration;
}

float WaveformTimelineComponent::timeToX(double t) const
{
    if (mDuration <= 0.0)
        return 2.0f;
    const double norm = std::clamp(t / mDuration, 0.0, 1.0);
    return 2.0f + static_cast<float>(norm) * static_cast<float>(getWidth() - 4);
}

void WaveformTimelineComponent::paint(juce::Graphics& g)
{
    const auto wf = getWaveformArea();
    const auto chArea = getChordArea();

    // Waveform background card
    g.setColour(ui::kBgPanel);
    g.fillRoundedRectangle(wf.toFloat(), 6.0f);
    g.setColour(ui::kBorder);
    g.drawRoundedRectangle(wf.toFloat(), 6.0f, 1.0f);

    if (mDuration <= 0.0)
    {
        g.setColour(ui::kTextMuted);
        g.setFont(juce::FontOptions(13.0f));
        g.drawText("Drag & drop a WAV or MP3 file anywhere in this window", wf, juce::Justification::centred);
    }
    else
    {
        // Beat grid lines
        g.setColour(ui::kGridLine.brighter(0.15f));
        for (double bt : mBeatTimes)
        {
            const float bx = timeToX(bt);
            g.drawVerticalLine(static_cast<int>(bx), static_cast<float>(wf.getY() + 2), static_cast<float>(wf.getBottom() - 2));
        }

        // Waveform peaks
        if (!mPeaks.empty())
        {
            const float cy = static_cast<float>(wf.getCentreY());
            const float halfH = static_cast<float>(wf.getHeight()) * 0.44f;
            const int w = std::max(1, wf.getWidth() - 4);

            juce::ColourGradient wfGrad(ui::kBassAccent.withAlpha(0.75f),
                                        static_cast<float>(wf.getX()),
                                        cy,
                                        ui::kChordGlow.withAlpha(0.85f),
                                        static_cast<float>(wf.getRight()),
                                        cy,
                                        false);
            g.setGradientFill(wfGrad);

            for (int px = 0; px < w; ++px)
            {
                const size_t idx = (static_cast<size_t>(px) * mPeaks.size()) / static_cast<size_t>(w);
                const auto& pk = mPeaks[std::min(idx, mPeaks.size() - 1)];
                const float top = cy - std::max(0.02f, pk.second) * halfH;
                const float bot = cy - std::min(-0.02f, pk.first) * halfH;
                g.drawVerticalLine(wf.getX() + 2 + px, top, bot);
            }
        }
    }

    // Chord Timeline strip
    g.setColour(ui::kBgPanel);
    g.fillRoundedRectangle(chArea.toFloat(), 6.0f);
    g.setColour(ui::kBorder);
    g.drawRoundedRectangle(chArea.toFloat(), 6.0f, 1.0f);

    if (mDuration > 0.0)
    {
        for (size_t i = 0; i < mChords.size(); ++i)
        {
            const auto& ch = mChords[i];
            const float x0 = timeToX(ch.startTime) + 1.0f;
            const float x1 = timeToX(ch.endTime) - 1.0f;
            const float w = std::max(4.0f, x1 - x0);
            juce::Rectangle<float> pill(x0, static_cast<float>(chArea.getY() + 3), w, static_cast<float>(chArea.getHeight() - 6));

            if (ch.isNoChord())
            {
                g.setColour(ui::kBgCard.withAlpha(0.6f));
                g.fillRoundedRectangle(pill, 4.0f);
                g.setColour(ui::kTextMuted);
                g.setFont(juce::FontOptions(11.0f));
                if (w > 22.0f)
                    g.drawText("N.C.", pill, juce::Justification::centred, false);
            }
            else
            {
                const bool isActive = (mPlayhead >= ch.startTime && mPlayhead < ch.endTime);
                g.setColour(isActive ? ui::kChordGlow.withAlpha(0.28f) : ui::kChordFill.withAlpha(0.65f));
                g.fillRoundedRectangle(pill, 5.0f);
                g.setColour(isActive ? ui::kChordGlow : ui::kChordAccent.withAlpha(0.65f));
                g.drawRoundedRectangle(pill, 5.0f, isActive ? 1.5f : 1.0f);

                g.setColour(isActive ? ui::kChordGlow : ui::kTextPrimary);
                g.setFont(juce::FontOptions(12.5f, juce::Font::bold));
                if (w > 20.0f)
                    g.drawText(ch.getLabel(), pill.reduced(3.0f, 0.0f), juce::Justification::centred, true);
            }
        }

        // Playhead across waveform + chord timeline
        const float px = timeToX(mPlayhead);
        g.setColour(ui::kPlayhead.withAlpha(0.9f));
        g.drawLine(px, static_cast<float>(wf.getY()), px, static_cast<float>(chArea.getBottom()), 1.5f);
    }
}

void WaveformTimelineComponent::mouseDown(const juce::MouseEvent& e)
{
    if (mDuration <= 0.0)
        return;

    const auto chArea = getChordArea();
    if (chArea.contains(e.getPosition()))
    {
        const double clickTime = xToTime(static_cast<float>(e.x));
        for (size_t i = 0; i < mChords.size(); ++i)
        {
            if (clickTime >= mChords[i].startTime && clickTime <= mChords[i].endTime)
            {
                if (onChordClicked)
                {
                    const float x0 = timeToX(mChords[i].startTime);
                    const float x1 = timeToX(mChords[i].endTime);
                    juce::Rectangle<int> localRect(
                        static_cast<int>(x0), chArea.getY(), std::max(40, static_cast<int>(x1 - x0)), chArea.getHeight());
                    onChordClicked(i, localRect);
                }
                return;
            }
        }
    }

    if (onSeek)
        onSeek(xToTime(static_cast<float>(e.x)));
}

void WaveformTimelineComponent::mouseDrag(const juce::MouseEvent& e)
{
    if (mDuration <= 0.0)
        return;
    if (getWaveformArea().contains(e.x, getWaveformArea().getCentreY()) && onSeek)
        onSeek(xToTime(static_cast<float>(e.x)));
}

} // namespace chordlens
