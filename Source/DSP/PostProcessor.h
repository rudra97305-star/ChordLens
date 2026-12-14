// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <vector>
#include "Types.h"

namespace chordlens
{

class PostProcessor
{
public:
    static double getGridStepSeconds(QuantizeDivision div, double bpm);

    static double quantizeTime(double timeSec, QuantizeDivision div, double bpm);

    static int snapMidiToScale(int midiPitch, int rootPitchClass, ScaleType scale);

    static void apply(const AnalysisResult& raw,
                      const AnalysisSettings& settings,
                      AnalysisResult& out);
};

} // namespace chordlens
