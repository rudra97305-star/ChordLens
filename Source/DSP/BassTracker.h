// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <atomic>
#include <vector>
#include "Types.h"

namespace chordlens
{

struct BassAnalysisResult
{
    std::vector<BassNote> notes;
    // Frame-level tracked MIDI pitch (-1.0f if unvoiced) at hop=256 / 22050 Hz
    std::vector<float> frameMidiPitch;
    double frameRate = 0.0;
};

class BassTracker
{
public:
    static constexpr int kWindowSize = 2048;
    static constexpr int kHopSize = 256; // Matches Basic Pitch frame rate (~86.13 Hz)
    static constexpr int kMinMidi = 24;  // C1 (~32.7 Hz)
    static constexpr int kMaxMidi = 60;  // C4 (~261.6 Hz)

    static BassAnalysisResult track(const float* monoSamples,
                                    size_t numSamples,
                                    double sampleRate,
                                    float minNoteLengthMs = 60.0f,
                                    const std::atomic<bool>* cancelFlag = nullptr);
};

} // namespace chordlens
