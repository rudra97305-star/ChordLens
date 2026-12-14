// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include "Types.h"

namespace chordlens
{

struct DecodedAudio
{
    bool success = false;
    bool isSilent = false;
    bool cancelled = false;
    std::string errorMessage;
    std::string fileName;

    double sourceSampleRate = 0.0;
    double durationSeconds = 0.0;

    // Original channel audio at sourceSampleRate (for resampling to host playback rate)
    juce::AudioBuffer<float> sourceBuffer;
    // Mono audio resampled to kAnalysisSampleRate (22050 Hz) for DSP & Basic Pitch
    std::vector<float> monoAnalysis;
};

class AudioDecoder
{
public:
    static constexpr double kMaxDurationSeconds = 45.0 * 60.0; // 45-minute safety limit

    static DecodedAudio loadAndPrepare(const juce::File& file,
                                       const std::atomic<bool>& cancelFlag,
                                       const ProgressCallback& progress = nullptr);

    static bool decodeFileRaw(const juce::File& file,
                              juce::AudioBuffer<float>& outBuffer,
                              double& outSampleRate,
                              std::string& outError);

    static bool resampleBuffer(const juce::AudioBuffer<float>& input,
                               juce::AudioBuffer<float>& output,
                               double sourceSampleRate,
                               double targetSampleRate,
                               const std::atomic<bool>* cancelFlag = nullptr);

    static std::vector<float> downmixAndResampleToMono(const juce::AudioBuffer<float>& input,
                                                       double sourceSampleRate,
                                                       double targetSampleRate,
                                                       const std::atomic<bool>* cancelFlag = nullptr);

    static bool isBufferSilent(const float* samples, size_t numSamples);

    static juce::StringArray getSupportedExtensions();
};

} // namespace chordlens
