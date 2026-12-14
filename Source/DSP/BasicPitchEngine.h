// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <atomic>
#include <memory>
#include <vector>
#include "Types.h"

namespace chordlens
{

class BasicPitchEngine
{
public:
    BasicPitchEngine();
    ~BasicPitchEngine();

    BasicPitchEngine(const BasicPitchEngine&) = delete;
    BasicPitchEngine& operator=(const BasicPitchEngine&) = delete;

    void reset();

    // Runs ONNX feature extraction + RTNeural CNN + Basic Pitch note extraction.
    // Input must be mono at 22050 Hz. Safe to call from a background worker thread.
    bool transcribe(const float* mono22050,
                    size_t numSamples,
                    float noteSensitivity,
                    float splitSensitivity,
                    float minNoteLengthMs,
                    const std::atomic<bool>& cancelFlag,
                    const ProgressCallback& progress = nullptr,
                    bool cleanMusicalMode = true,
                    bool suppressPercussion = true,
                    float tuningOffsetCents = 0.0f);

    // Re-runs only posteriorgram -> note conversion without re-running ONNX/CNN.
    void updateNoteEvents(float noteSensitivity,
                          float splitSensitivity,
                          float minNoteLengthMs,
                          bool cleanMusicalMode = true,
                          bool suppressPercussion = true);

    const std::vector<NoteEvent>& getNoteEvents() const { return mNoteEvents; }
    bool hasPosteriorgrams() const { return !mNotesPG.empty(); }
    const std::vector<std::vector<float>>& getNotesPosteriorgram() const { return mNotesPG; }
    const std::vector<std::vector<float>>& getOnsetsPosteriorgram() const { return mOnsetsPG; }
    const std::vector<float>& getPercussiveMask() const { return mPercussiveMask; }
    const std::vector<std::vector<float>>& getTonalConfidence() const { return mTonalConfidence; }
    const std::vector<std::vector<float>>& getSpectralAmp() const { return mSpectralAmp; }

private:
    struct Impl;
    std::unique_ptr<Impl> mImpl;

    std::vector<std::vector<float>> mContoursPG;
    std::vector<std::vector<float>> mNotesPG;
    std::vector<std::vector<float>> mOnsetsPG;
    // Per-frame broadband percussive confidence (0=tonal, 1=percussive noise burst)
    std::vector<float> mPercussiveMask;
    // Per-frame, per-note tonal peak-to-valley ratio confidence (0..1)
    std::vector<std::vector<float>> mTonalConfidence;
    // Per-frame, per-note normalized physical FFT magnitude (0..1) from 8192-pt STFT
    std::vector<std::vector<float>> mSpectralAmp;
    std::vector<NoteEvent> mNoteEvents;
};

} // namespace chordlens
