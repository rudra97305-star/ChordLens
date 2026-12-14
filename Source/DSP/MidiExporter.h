// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include "Types.h"

namespace chordlens
{

enum class MidiClipTrack
{
    Chords = 0,
    Bass,
    Notes
};

class MidiExporter
{
public:
    static constexpr int kTicksPerQuarterNote = 960;
    // Standard ±12 semitone pitch bend range for 808 slides (with RPN 0,0 emitted at start)
    static constexpr float kBassPitchBendRangeSemitones = 12.0f;

    static juce::MidiMessageSequence buildSequence(const AnalysisResult& result,
                                                   MidiClipTrack track,
                                                   double exportBpm);

    static bool writeMidiFile(const AnalysisResult& result,
                              MidiClipTrack track,
                              double exportBpm,
                              const juce::File& outFile);
};

} // namespace chordlens
