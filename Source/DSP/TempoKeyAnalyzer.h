// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <atomic>
#include <vector>
#include "CqtChroma.h"
#include "Types.h"

namespace chordlens
{

class TempoKeyAnalyzer
{
public:
    static TempoEstimate detectTempo(const float* monoSamples,
                                     size_t numSamples,
                                     double sampleRate,
                                     const std::atomic<bool>* cancelFlag = nullptr);

    static KeyEstimate detectKey(const CqtChromaResult& cqt);

    // Helper to build beat grid for a manual BPM override
    static std::vector<double> buildBeatGrid(double bpm, double firstBeatTime, double durationSeconds);
};

} // namespace chordlens
