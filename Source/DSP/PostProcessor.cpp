// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#include "PostProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace chordlens
{

namespace
{

constexpr std::array<int, 7> kMajorIntervals = {0, 2, 4, 5, 7, 9, 11};
constexpr std::array<int, 7> kMinorIntervals = {0, 2, 3, 5, 7, 8, 10};

} // namespace

double PostProcessor::getGridStepSeconds(QuantizeDivision div, double bpm)
{
    if (div == QuantizeDivision::Off || bpm <= 10.0)
        return 0.0;

    const double quarter = 60.0 / bpm;
    switch (div)
    {
        case QuantizeDivision::Off: return 0.0;
        case QuantizeDivision::Quarter: return quarter;
        case QuantizeDivision::Eighth: return quarter * 0.5;
        case QuantizeDivision::EighthTriplet: return quarter / 3.0;
        case QuantizeDivision::Sixteenth: return quarter * 0.25;
        case QuantizeDivision::SixteenthTriplet: return quarter / 6.0;
        case QuantizeDivision::ThirtySecond: return quarter * 0.125;
    }
    return 0.0;
}

double PostProcessor::quantizeTime(double timeSec, QuantizeDivision div, double bpm)
{
    const double step = getGridStepSeconds(div, bpm);
    if (step <= 0.0)
        return std::max(0.0, timeSec);
    return std::max(0.0, std::round(timeSec / step) * step);
}

int PostProcessor::snapMidiToScale(int midiPitch, int rootPitchClass, ScaleType scale)
{
    const auto& intervals = (scale == ScaleType::Minor) ? kMinorIntervals : kMajorIntervals;
    const int pc = ((midiPitch % 12) + 12) % 12;
    const int rel = ((pc - rootPitchClass) % 12 + 12) % 12;

    int bestDelta = 12;
    for (int iv : intervals)
    {
        int diff = iv - rel;
        if (diff > 6) diff -= 12;
        if (diff < -6) diff += 12;
        if (std::abs(diff) < std::abs(bestDelta))
            bestDelta = diff;
    }

    return std::clamp(midiPitch + bestDelta, 0, 127);
}

void PostProcessor::apply(const AnalysisResult& raw,
                          const AnalysisSettings& settings,
                          AnalysisResult& out)
{
    const double activeBpm = settings.manualBpmEnabled
                                 ? std::clamp(settings.manualBpm, 30.0, 300.0)
                                 : std::clamp(raw.tempo.bpm, 30.0, 300.0);

    const double minDurSec = std::max(0.015, static_cast<double>(settings.minNoteLengthMs) / 1000.0);
    const double gridStep = getGridStepSeconds(settings.quantize, activeBpm);

    // 1. Chords (use editedChords as source so chord edits persist across parameter tweaks!)
    out.displayChords.clear();
    const auto& sourceChords = raw.editedChords.empty() ? raw.rawChords : raw.editedChords;
    for (auto ch : sourceChords)
    {
        if (gridStep > 0.0)
        {
            ch.startTime = quantizeTime(ch.startTime, settings.quantize, activeBpm);
            ch.endTime = quantizeTime(ch.endTime, settings.quantize, activeBpm);
            if (ch.endTime <= ch.startTime + 1.0e-4)
                ch.endTime = ch.startTime + gridStep;
        }
        if (ch.endTime > ch.startTime + 0.02)
            out.displayChords.push_back(ch);
    }

    // 2. Bass Notes
    out.displayBassNotes.clear();
    for (auto bn : raw.rawBassNotes)
    {
        if ((bn.endTime - bn.startTime) < minDurSec)
            continue;

        if (settings.keyLock)
            bn.midiPitch = snapMidiToScale(bn.midiPitch, settings.keyLockRoot, settings.keyLockScale);

        if (gridStep > 0.0)
        {
            const double origDur = bn.endTime - bn.startTime;
            bn.startTime = quantizeTime(bn.startTime, settings.quantize, activeBpm);
            bn.endTime = quantizeTime(bn.endTime, settings.quantize, activeBpm);
            if (bn.endTime <= bn.startTime + 1.0e-4)
                bn.endTime = bn.startTime + std::max(gridStep, std::min(origDur, gridStep));
        }

        out.displayBassNotes.push_back(std::move(bn));
    }

    // 3. Melodic / Polyphonic Notes
    out.displayNotes.clear();
    for (auto ne : raw.rawNotes)
    {
        if ((ne.endTime - ne.startTime) < minDurSec)
            continue;

        if (settings.keyLock)
            ne.midiPitch = snapMidiToScale(ne.midiPitch, settings.keyLockRoot, settings.keyLockScale);

        if (gridStep > 0.0)
        {
            ne.startTime = quantizeTime(ne.startTime, settings.quantize, activeBpm);
            ne.endTime = quantizeTime(ne.endTime, settings.quantize, activeBpm);
            if (ne.endTime <= ne.startTime + 1.0e-4)
                ne.endTime = ne.startTime + gridStep;
        }

        out.displayNotes.push_back(std::move(ne));
    }

    // Merge overlapping or micro-gapped (< 25ms) duplicate-pitch melodic notes
    std::sort(out.displayNotes.begin(), out.displayNotes.end(), [](const NoteEvent& a, const NoteEvent& b) {
        if (a.startTime != b.startTime)
            return a.startTime < b.startTime;
        return a.midiPitch < b.midiPitch;
    });

    for (size_t i = 0; i < out.displayNotes.size(); ++i)
    {
        for (size_t j = i + 1; j < out.displayNotes.size();)
        {
            if (out.displayNotes[j].startTime > out.displayNotes[i].endTime + 0.025)
                break;
            if (out.displayNotes[j].midiPitch == out.displayNotes[i].midiPitch)
            {
                out.displayNotes[i].endTime = std::max(out.displayNotes[i].endTime, out.displayNotes[j].endTime);
                out.displayNotes[i].amplitude = std::max(out.displayNotes[i].amplitude, out.displayNotes[j].amplitude);
                out.displayNotes.erase(out.displayNotes.begin() + static_cast<ptrdiff_t>(j));
            }
            else
            {
                ++j;
            }
        }
    }
}

} // namespace chordlens
