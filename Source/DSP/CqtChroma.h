// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <array>
#include <atomic>
#include <vector>
#include "Types.h"

namespace chordlens
{

struct CqtChromaResult
{
    double frameRate = 0.0; // frames per second
    int numFrames = 0;
    int numBins = 0; // 180 bins (36 bins/octave across 5 octaves: C2..B6)
    float estimatedTuningCents = 0.0f; // -50..+50 cents relative to A4=440 Hz
    // Flat row-major [frame * 12 + pc]
    std::vector<float> chromaFrames;
    // Per-frame RMS/energy for silent-frame gating
    std::vector<float> frameEnergy;
};

class CqtChroma
{
public:
    static constexpr int kBinsPerOctave = 36;
    static constexpr int kNumOctaves = 5;
    static constexpr int kTotalBins = kBinsPerOctave * kNumOctaves; // 180
    static constexpr float kMinFreqHz = 65.40639132514966f;        // C2 (MIDI 36)
    static constexpr int kFftOrder = 15;                           // 32768
    static constexpr int kFftSize = 1 << kFftOrder;
    static constexpr int kHopSize = 1024; // ~46.44 ms at 22050 Hz

    static CqtChromaResult compute(const float* monoSamples,
                                   size_t numSamples,
                                   double sampleRate,
                                   const std::atomic<bool>* cancelFlag = nullptr);
};

} // namespace chordlens
