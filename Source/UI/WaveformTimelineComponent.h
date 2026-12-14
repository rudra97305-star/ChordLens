// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <JuceHeader.h>
#include <functional>
#include <vector>
#include "../DSP/Types.h"

namespace chordlens
{

class WaveformTimelineComponent : public juce::Component
{
public:
    WaveformTimelineComponent();

    void setData(const std::vector<std::pair<float, float>>& peaks,
                 const std::vector<ChordEvent>& chords,
                 const std::vector<double>& beatTimes,
                 double durationSeconds);

    void setPlayheadTime(double timeSec);

    std::function<void(double timeSec)> onSeek;
    std::function<void(size_t chordIndex, juce::Rectangle<int> screenBounds)> onChordClicked;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;

private:
    double xToTime(float x) const;
    float timeToX(double t) const;
    juce::Rectangle<int> getWaveformArea() const;
    juce::Rectangle<int> getChordArea() const;

    std::vector<std::pair<float, float>> mPeaks;
    std::vector<ChordEvent> mChords;
    std::vector<double> mBeatTimes;
    double mDuration = 0.0;
    double mPlayhead = 0.0;
    int mHoveredChord = -1;
};

} // namespace chordlens
