// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <atomic>
#include <vector>
#include "BassTracker.h"
#include "CqtChroma.h"
#include "Types.h"

namespace chordlens
{

class ChordAnalyzer
{
public:
    static std::vector<ChordEvent> analyze(const CqtChromaResult& cqt,
                                           const BassAnalysisResult& bass,
                                           const TempoEstimate& tempo,
                                           const KeyEstimate& key,
                                           const std::atomic<bool>* cancelFlag = nullptr);

    // Re-evaluate slash bass inversions from a bass track onto existing chords
    static void applyBassInversions(std::vector<ChordEvent>& chords,
                                    const BassAnalysisResult& bass);
};

} // namespace chordlens
