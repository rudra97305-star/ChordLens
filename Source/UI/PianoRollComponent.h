// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <JuceHeader.h>
#include <functional>
#include <vector>
#include "../Audio/AuditionEngine.h"
#include "../DSP/Types.h"

namespace chordlens
{

class PianoRollComponent : public juce::Component
{
public:
    PianoRollComponent();

    void setData(const AnalysisResult& result, AuditionViewMode viewMode, double activeBpm);
    void setPlayheadTime(double timeSec);

    std::function<void(double timeSec)> onSeek;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;

private:
    static constexpr int kLowestMidi = 24;   // C1
    static constexpr int kHighestMidi = 96;  // C7
    static constexpr int kRulerHeight = 20;

    float timeToX(double t) const;
    double xToTime(float x) const;
    float midiToY(float midiPitch) const;

    AnalysisResult mResult;
    AuditionViewMode mViewMode = AuditionViewMode::ChordsAndBass;
    double mActiveBpm = 120.0;
    double mPlayhead = 0.0;
};

} // namespace chordlens
