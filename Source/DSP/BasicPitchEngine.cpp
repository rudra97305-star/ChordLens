// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#include "BasicPitchEngine.h"

#include <BinaryData.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <onnxruntime_cxx_api.h>
#include "RTNeural/RTNeural.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstring>

namespace chordlens
{

namespace
{

constexpr int kNumHarmonics = 8;
constexpr int kNumFreqIn = 264;
constexpr int kNumFreqOut = 88;
constexpr int kMidiOffset = 21;
constexpr int kMaxNoteIdx = 87;
constexpr float kAnnotationsBaseFreq = 27.5f;
constexpr int kContoursBinsPerSemitone = 3;

constexpr int wrapIndex(int index, int size)
{
    int w = index % size;
    if (w < 0)
        w += size;
    return w;
}

class BasicPitchCNN
{
public:
    BasicPitchCNN()
    {
        using json = nlohmann::json;
        mCNNContour.parseJson(json::parse(BinaryData::cnn_contour_model_json,
                                          BinaryData::cnn_contour_model_json + BinaryData::cnn_contour_model_jsonSize));
        mCNNNote.parseJson(json::parse(BinaryData::cnn_note_model_json,
                                       BinaryData::cnn_note_model_json + BinaryData::cnn_note_model_jsonSize));
        mCNNOnsetInput.parseJson(json::parse(BinaryData::cnn_onset_1_model_json,
                                             BinaryData::cnn_onset_1_model_json + BinaryData::cnn_onset_1_model_jsonSize));
        mCNNOnsetOutput.parseJson(json::parse(BinaryData::cnn_onset_2_model_json,
                                              BinaryData::cnn_onset_2_model_json + BinaryData::cnn_onset_2_model_jsonSize));
        reset();
    }

    static constexpr int getNumFramesLookahead() { return kTotalLookahead; }

    void reset()
    {
        for (auto& a : mContoursCircular) a.fill(0.0f);
        for (auto& a : mNotesCircular) a.fill(0.0f);
        for (auto& a : mConcat2Circular) a.fill(0.0f);

        mCNNContour.reset();
        mCNNNote.reset();
        mCNNOnsetInput.reset();
        mCNNOnsetOutput.reset();

        mContourIdx = 0;
        mNoteIdx = 0;
        mConcat2Idx = 0;
        mInputArray.fill(0.0f);
    }

    void frameInference(const float* inData,
                        std::vector<float>& outContours,
                        std::vector<float>& outNotes,
                        std::vector<float>& outOnsets)
    {
        std::copy(inData, inData + kNumHarmonics * kNumFreqIn, mInputArray.begin());

        mCNNOnsetInput.forward(mInputArray.data());
        std::copy(mCNNOnsetInput.getOutputs(),
                  mCNNOnsetInput.getOutputs() + 32 * kNumFreqOut,
                  mConcat2Circular[static_cast<size_t>(mConcat2Idx)].begin());

        mCNNContour.forward(mInputArray.data());
        std::copy(mCNNContour.getOutputs(),
                  mCNNContour.getOutputs() + kNumFreqIn,
                  mContoursCircular[static_cast<size_t>(mContourIdx)].begin());

        mCNNNote.forward(mCNNContour.getOutputs());
        std::copy(mCNNNote.getOutputs(),
                  mCNNNote.getOutputs() + kNumFreqOut,
                  mNotesCircular[static_cast<size_t>(mNoteIdx)].begin());

        const auto concat2Index = static_cast<size_t>(wrapIndex(mConcat2Idx + 1, kNumConcat2Stored));
        for (size_t i = 0; i < kNumFreqOut; ++i)
        {
            mConcatArray[i * 33] = mCNNNote.getOutputs()[i];
            std::copy(mConcat2Circular[concat2Index].begin() + i * 32,
                      mConcat2Circular[concat2Index].begin() + (i + 1) * 32,
                      mConcatArray.begin() + i * 33 + 1);
        }

        mCNNOnsetOutput.forward(mConcatArray.data());

        std::copy(mCNNOnsetOutput.getOutputs(), mCNNOnsetOutput.getOutputs() + kNumFreqOut, outOnsets.begin());

        const auto noteReadIdx = static_cast<size_t>(wrapIndex(mNoteIdx + 1, kNumNoteStored));
        std::copy(mNotesCircular[noteReadIdx].begin(), mNotesCircular[noteReadIdx].end(), outNotes.begin());

        const auto contourReadIdx = static_cast<size_t>(wrapIndex(mContourIdx + 1, kNumContourStored));
        std::copy(mContoursCircular[contourReadIdx].begin(), mContoursCircular[contourReadIdx].end(), outContours.begin());

        mContourIdx = (mContourIdx == kNumContourStored - 1) ? 0 : mContourIdx + 1;
        mNoteIdx = (mNoteIdx == kNumNoteStored - 1) ? 0 : mNoteIdx + 1;
        mConcat2Idx = (mConcat2Idx == kNumConcat2Stored - 1) ? 0 : mConcat2Idx + 1;
    }

private:
    static constexpr int kLookaheadContour = 3;
    static constexpr int kLookaheadNote = 6;
    static constexpr int kLookaheadOnsetInput = 2;
    static constexpr int kLookaheadOnsetOutput = 1;
    static constexpr int kTotalLookahead = kLookaheadContour + kLookaheadNote + kLookaheadOnsetOutput;

    static constexpr int kNumContourStored = kTotalLookahead - kLookaheadContour + 1;
    static constexpr int kNumNoteStored = kTotalLookahead - (kLookaheadContour + kLookaheadNote) + 1;
    static constexpr int kNumConcat2Stored = kLookaheadContour + kLookaheadNote - kLookaheadOnsetInput + 1;

    alignas(RTNEURAL_DEFAULT_ALIGNMENT) std::array<float, kNumFreqIn * kNumHarmonics> mInputArray {};
    alignas(RTNEURAL_DEFAULT_ALIGNMENT) std::array<float, 33 * kNumFreqOut> mConcatArray {};

    std::array<std::array<float, kNumFreqIn>, kNumContourStored> mContoursCircular {};
    std::array<std::array<float, kNumFreqOut>, kNumNoteStored> mNotesCircular {};
    std::array<std::array<float, 32 * kNumFreqOut>, kNumConcat2Stored> mConcat2Circular {};

    int mContourIdx = 0;
    int mNoteIdx = 0;
    int mConcat2Idx = 0;

    RTNeural::ModelT<float,
                     kNumFreqIn * kNumHarmonics,
                     kNumFreqIn,
                     RTNeural::Conv2DT<float, kNumHarmonics, 8, kNumFreqIn, 3, 39, 1, 1, false>,
                     RTNeural::ReLuActivationT<float, 8 * kNumFreqIn>,
                     RTNeural::Conv2DT<float, 8, 1, kNumFreqIn, 5, 5, 1, 1, false>,
                     RTNeural::SigmoidActivationT<float, kNumFreqIn>>
        mCNNContour;

    RTNeural::ModelT<float,
                     kNumFreqIn,
                     kNumFreqOut,
                     RTNeural::Conv2DT<float, 1, 32, kNumFreqIn, 7, 7, 1, 3, false>,
                     RTNeural::ReLuActivationT<float, 32 * kNumFreqOut>,
                     RTNeural::Conv2DT<float, 32, 1, kNumFreqOut, 7, 3, 1, 1, false>,
                     RTNeural::SigmoidActivationT<float, kNumFreqOut>>
        mCNNNote;

    RTNeural::ModelT<float,
                     kNumFreqIn * kNumHarmonics,
                     32 * kNumFreqOut,
                     RTNeural::Conv2DT<float, 8, 32, kNumFreqIn, 5, 5, 1, 3, false>,
                     RTNeural::ReLuActivationT<float, 32 * kNumFreqOut>>
        mCNNOnsetInput;

    RTNeural::ModelT<float,
                     33 * kNumFreqOut,
                     kNumFreqOut,
                     RTNeural::Conv2DT<float, 33, 1, kNumFreqOut, 3, 3, 1, 1, false>,
                     RTNeural::SigmoidActivationT<float, kNumFreqOut>>
        mCNNOnsetOutput;
};

class OnnxFeatures
{
public:
    OnnxFeatures()
        : mMemoryInfo(Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeCPU))
        , mEnv(ORT_LOGGING_LEVEL_WARNING, "ChordLensFeatures")
        , mSession(nullptr)
    {
        mSessionOptions.SetInterOpNumThreads(1);
        mSessionOptions.SetIntraOpNumThreads(1);
        mSession = Ort::Session(mEnv,
                                BinaryData::features_model_ort,
                                BinaryData::features_model_ortSize,
                                mSessionOptions);
    }

    const float* compute(float* audio, size_t numSamples, size_t& outNumFrames)
    {
        mInputShape = {1, static_cast<int64_t>(numSamples), 1};
        std::array<Ort::Value, 1> inputs = {
            Ort::Value::CreateTensor<float>(mMemoryInfo, audio, numSamples, mInputShape.data(), mInputShape.size())};

        mOutputs = mSession.Run(mRunOptions, mInputNames, inputs.data(), 1, mOutputNames, 1);
        auto shape = mOutputs[0].GetTensorTypeAndShapeInfo().GetShape();
        outNumFrames = static_cast<size_t>(shape[1]);
        return mOutputs[0].GetTensorData<float>();
    }

    void releaseOutput() { mOutputs.clear(); }

private:
    std::array<int64_t, 3> mInputShape {};
    const char* mInputNames[1] = {"input_1"};
    const char* mOutputNames[1] = {"harmonic_stacking"};

    Ort::MemoryInfo mMemoryInfo;
    Ort::SessionOptions mSessionOptions;
    Ort::Env mEnv;
    Ort::Session mSession;
    Ort::RunOptions mRunOptions;
    std::vector<Ort::Value> mOutputs;
};

double modelFrameToTime(int frame)
{
    return (static_cast<double>(frame) * kBasicPitchHop) / kAnalysisSampleRate;
}

// Resamples audio slightly to compensate microtonal tuning offset so notes center cleanly on MIDI bins
std::vector<float> applyTuningCompensation(const float* samples, size_t numSamples, float tuningCents)
{
    const double ratio = std::pow(2.0, -static_cast<double>(tuningCents) / 1200.0);
    std::vector<float> out(numSamples, 0.0f);
    juce::LagrangeInterpolator interp;
    interp.reset();
    const int numOut = static_cast<int>(std::min(numSamples, static_cast<size_t>(std::floor(static_cast<double>(numSamples - 4) / ratio))));
    if (numOut > 0)
        interp.process(ratio, samples, out.data(), numOut);
    return out;
}

// Computes non-destructive per-frame broadband percussive burst indicator, high-res tonal prominence & spectral magnitude
void computeSpectralMasks(const float* audio,
                          size_t numSamples,
                          size_t numFrames,
                          std::vector<float>& outPercussiveMask,
                          std::vector<std::vector<float>>& outTonalConf,
                          std::vector<std::vector<float>>& outSpectralAmp)
{
    outPercussiveMask.assign(numFrames, 0.0f);
    outTonalConf.assign(numFrames, std::vector<float>(kNumFreqOut, 1.0f));
    outSpectralAmp.assign(numFrames, std::vector<float>(kNumFreqOut, 0.0f));
    if (audio == nullptr || numSamples < 256 || numFrames == 0)
        return;

    constexpr int kFftOrder = 11; // 2048 -> ~10.77 Hz (fast temporal resolution for percussive SFM)
    constexpr int kFftSize = 1 << kFftOrder;
    constexpr int kHalfFft = kFftSize / 2;
    constexpr int kNumBins = kHalfFft + 1;

    constexpr int kHiFftOrder = 13; // 8192 -> ~2.69 Hz/bin (resolves individual semitones down to bass)
    constexpr int kHiFftSize = 1 << kHiFftOrder;
    constexpr int kHiWinSize = 4096;
    constexpr int kHiHalfWin = kHiWinSize / 2;
    constexpr int kHiNumBins = kHiFftSize / 2 + 1;
    constexpr int kHiStep = 2; // every 2nd hop (~23ms), interpolated cleanly

    juce::dsp::FFT fft(kFftOrder);
    juce::dsp::FFT hiFft(kHiFftOrder);
    const double twoPi = 2.0 * juce::MathConstants<double>::pi;

    std::vector<float> hann(kFftSize);
    for (int i = 0; i < kFftSize; ++i)
        hann[static_cast<size_t>(i)] = static_cast<float>(0.5 * (1.0 - std::cos(twoPi * i / (kFftSize - 1))));

    std::vector<float> hiHann(kHiWinSize);
    for (int i = 0; i < kHiWinSize; ++i)
        hiHann[static_cast<size_t>(i)] = static_cast<float>(0.5 * (1.0 - std::cos(twoPi * i / (kHiWinSize - 1))));

    std::vector<float> fftBuf(kFftSize * 2, 0.0f);
    std::vector<float> mag(kNumBins, 0.0f);

    std::vector<float> hiFftBuf(kHiFftSize * 2, 0.0f);
    std::vector<float> hiMag(kHiNumBins, 0.0f);
    std::array<float, 64> localScratch {};

    struct NoteBinRange
    {
        int lo = 1;
        int hi = 1;
        int center = 1;
    };
    std::array<NoteBinRange, kNumFreqOut> hiRanges {};
    for (int n = 0; n < kNumFreqOut; ++n)
    {
        const double hz = 440.0 * std::pow(2.0, (static_cast<double>(n + kMidiOffset) - 69.0) / 12.0);
        const int cb = std::clamp(static_cast<int>(std::round(hz * kHiFftSize / kAnalysisSampleRate)), 2, kHiNumBins - 3);
        const int bLo = std::clamp(static_cast<int>(std::floor(hz * 0.980 * kHiFftSize / kAnalysisSampleRate)), 1, cb - 1);
        const int bHi = std::clamp(static_cast<int>(std::ceil(hz * 1.020 * kHiFftSize / kAnalysisSampleRate)), cb + 1, kHiNumBins - 2);
        hiRanges[static_cast<size_t>(n)] = {bLo, bHi, cb};
    }

    const int flatBinLo = std::max(4, static_cast<int>(std::round(1000.0 * kFftSize / kAnalysisSampleRate)));
    const int flatBinHi = std::min(kNumBins - 2, static_cast<int>(std::round(8000.0 * kFftSize / kAnalysisSampleRate)));

    // Pass 1: fast per-frame SFM percussion mask
    for (size_t f = 0; f < numFrames; ++f)
    {
        const int center = static_cast<int>(f * kBasicPitchHop);
        const int start = center - kHalfFft;
        std::fill(fftBuf.begin(), fftBuf.end(), 0.0f);

        for (int i = 0; i < kFftSize; ++i)
        {
            const int si = start + i;
            if (si >= 0 && static_cast<size_t>(si) < numSamples)
                fftBuf[static_cast<size_t>(i)] = audio[si] * hann[static_cast<size_t>(i)];
        }

        fft.performRealOnlyForwardTransform(fftBuf.data(), true);

        for (int b = 0; b < kNumBins; ++b)
            mag[static_cast<size_t>(b)] = std::hypot(fftBuf[static_cast<size_t>(b * 2)], fftBuf[static_cast<size_t>(b * 2 + 1)]);

        double logSum = 0.0;
        double linSum = 0.0;
        int cnt = 0;
        for (int b = flatBinLo; b <= flatBinHi; ++b)
        {
            const double m = std::max(1.0e-7, static_cast<double>(mag[static_cast<size_t>(b)]));
            logSum += std::log(m);
            linSum += m;
            ++cnt;
        }
        const double sfm = (cnt > 0 && linSum > 1.0e-9)
                               ? std::exp(logSum / static_cast<double>(cnt)) / (linSum / static_cast<double>(cnt))
                               : 0.0;
        outPercussiveMask[f] = static_cast<float>(std::clamp((sfm - 0.30) / 0.35, 0.0, 1.0));
    }

    // Pass 2: high-resolution 8192-pt spectral magnitude + valley-based tonal prominence
    const size_t numHiFrames = (numFrames + kHiStep - 1) / kHiStep;
    std::vector<std::array<float, kNumFreqOut>> hiTonal(numHiFrames);
    std::vector<std::array<float, kNumFreqOut>> hiSpecAmp(numHiFrames);
    float globalPeakSpec = 1.0e-6f;

    for (size_t sf = 0; sf < numHiFrames; ++sf)
    {
        const int center = static_cast<int>((sf * kHiStep) * kBasicPitchHop) + 256;
        const int start = center - kHiHalfWin;
        std::fill(hiFftBuf.begin(), hiFftBuf.end(), 0.0f);

        for (int i = 0; i < kHiWinSize; ++i)
        {
            const int si = start + i;
            if (si >= 0 && static_cast<size_t>(si) < numSamples)
                hiFftBuf[static_cast<size_t>(i)] = audio[si] * hiHann[static_cast<size_t>(i)];
        }

        hiFft.performRealOnlyForwardTransform(hiFftBuf.data(), true);

        for (int b = 0; b < kHiNumBins; ++b)
            hiMag[static_cast<size_t>(b)] = std::hypot(hiFftBuf[static_cast<size_t>(b * 2)], hiFftBuf[static_cast<size_t>(b * 2 + 1)]);

        for (int n = 0; n < kNumFreqOut; ++n)
        {
            const auto& r = hiRanges[static_cast<size_t>(n)];
            float peak = 0.0f;
            for (int b = r.lo; b <= r.hi; ++b)
                peak = std::max(peak, hiMag[static_cast<size_t>(b)]);

            hiSpecAmp[sf][static_cast<size_t>(n)] = peak;
            if (peak > globalPeakSpec)
                globalPeakSpec = peak;

            // Sample local spectral valley floor over a proportional pitch neighborhood (~±0.28 * f0, clamped [10..28] bins)
            // excluding ±2 bins around candidate peak so adjacent chord notes stay crisp without letting kicks look narrowband
            const int halfSpan = std::clamp(static_cast<int>(std::round(0.28 * r.center)), 10, 28);
            const int lo = std::max(1, r.center - halfSpan);
            const int hi = std::min(kHiNumBins - 1, r.center + halfSpan);
            int lcnt = 0;
            for (int j = lo; j <= hi && lcnt < 64; ++j)
            {
                if (std::abs(j - r.center) <= 2)
                    continue;
                localScratch[static_cast<size_t>(lcnt++)] = hiMag[static_cast<size_t>(j)];
            }
            float floorVal = 1.0e-6f;
            if (lcnt > 0)
            {
                const int medIdx = lcnt / 2;
                std::nth_element(localScratch.begin(), localScratch.begin() + medIdx, localScratch.begin() + lcnt);
                floorVal = std::max(1.0e-6f, localScratch[static_cast<size_t>(medIdx)]);
            }
            const float ratio = peak / floorVal;
            hiTonal[sf][static_cast<size_t>(n)] = std::clamp((ratio - 1.55f) / 2.25f, 0.0f, 1.0f);
        }
    }

    const float invPeak = 1.0f / std::max(1.0e-6f, globalPeakSpec);
    for (size_t f = 0; f < numFrames; ++f)
    {
        const double sfExact = static_cast<double>(f) / static_cast<double>(kHiStep);
        const size_t s0 = std::min(numHiFrames - 1, static_cast<size_t>(std::floor(sfExact)));
        const size_t s1 = std::min(numHiFrames - 1, s0 + 1);
        const float frac = static_cast<float>(sfExact - static_cast<double>(s0));
        for (int n = 0; n < kNumFreqOut; ++n)
        {
            const size_t ni = static_cast<size_t>(n);
            outTonalConf[f][ni] = (1.0f - frac) * hiTonal[s0][ni] + frac * hiTonal[s1][ni];
            outSpectralAmp[f][ni] = ((1.0f - frac) * hiSpecAmp[s0][ni] + frac * hiSpecAmp[s1][ni]) * invPeak;
        }
    }
}

std::vector<std::vector<float>> computeInferredOnsets(const std::vector<std::vector<float>>& onsetsPG,
                                                      const std::vector<std::vector<float>>& notesPG,
                                                      int numDiffs = 2)
{
    const size_t nFrames = notesPG.size();
    const size_t nNotes = notesPG[0].size();
    auto notesDiff = std::vector<std::vector<float>>(nFrames, std::vector<float>(nNotes, 1.0f));

    float maxMinNotesDiff = 0.0f;
    float maxOnset = 0.0f;

    for (int n = 0; n < numDiffs; ++n)
    {
        const int offset = n + 1;
        for (size_t i = 0; i < nFrames; ++i)
        {
            const int iBehind = static_cast<int>(i) - offset;
            for (size_t j = 0; j < nNotes; ++j)
            {
                float diff = notesPG[i][j] - ((iBehind >= 0) ? notesPG[static_cast<size_t>(iBehind)][j] : 0.0f);
                auto& minVal = notesDiff[i][j];
                if (diff < minVal)
                {
                    diff = (diff < 0.0f) ? 0.0f : diff;
                    minVal = (static_cast<int>(i) >= numDiffs) ? diff : 0.0f;
                }

                if (offset == numDiffs)
                {
                    maxOnset = std::max(maxOnset, onsetsPG[i][j]);
                    maxMinNotesDiff = std::max(maxMinNotesDiff, minVal);
                }
            }
        }
    }

    for (size_t i = 0; i < nFrames; ++i)
    {
        for (size_t j = 0; j < nNotes; ++j)
        {
            float inferred = (maxMinNotesDiff > 1.0e-7f) ? (maxOnset * notesDiff[i][j] / maxMinNotesDiff) : 0.0f;
            notesDiff[i][j] = std::max(inferred, onsetsPG[i][j]);
        }
    }

    return notesDiff;
}

std::vector<NoteEvent> extractNotesFromPosteriorgrams(const std::vector<std::vector<float>>& rawNotesPG,
                                                      const std::vector<std::vector<float>>& rawOnsetsPG,
                                                      const std::vector<std::vector<float>>& contoursPG,
                                                      const std::vector<float>& percussiveMask,
                                                      const std::vector<std::vector<float>>& tonalConf,
                                                      const std::vector<std::vector<float>>& spectralAmp,
                                                      float noteSensitivity,
                                                      float splitSensitivity,
                                                      float minNoteLengthMs,
                                                      bool cleanMusicalMode,
                                                      bool suppressPercussion)
{
    std::vector<NoteEvent> events;
    const int nFrames = static_cast<int>(rawNotesPG.size());
    if (nFrames < 2)
        return events;

    const bool hasTonal = tonalConf.size() == static_cast<size_t>(nFrames);
    const bool hasSpec = spectralAmp.size() == static_cast<size_t>(nFrames);

    // Attenuate ONLY onsetsPG on broadband percussive bursts so snares/hats do not falsely split held chords.
    const auto& notesPG = rawNotesPG;
    std::vector<std::vector<float>> gatedOnsetsStorage;
    const auto* onsetsPtr = &rawOnsetsPG;
    if (suppressPercussion && percussiveMask.size() == static_cast<size_t>(nFrames) && hasTonal)
    {
        gatedOnsetsStorage = rawOnsetsPG;
        for (int f = 0; f < nFrames; ++f)
        {
            const float perc = percussiveMask[static_cast<size_t>(f)];
            if (perc > 0.20f)
            {
                for (int n = 0; n < kNumFreqOut; ++n)
                {
                    const float tonal = tonalConf[static_cast<size_t>(f)][static_cast<size_t>(n)];
                    const float gate = std::clamp(1.0f - perc * (1.0f - tonal * 0.7f) * 0.90f, 0.08f, 1.0f);
                    gatedOnsetsStorage[static_cast<size_t>(f)][static_cast<size_t>(n)] *= gate;
                }
            }
        }
        onsetsPtr = &gatedOnsetsStorage;
    }
    const auto& onsetsPG = *onsetsPtr;

    const float frameThreshold = 1.0f - std::clamp(noteSensitivity, 0.05f, 0.95f);
    const float onsetThreshold = 1.0f - std::clamp(splitSensitivity, 0.05f, 0.95f);
    const float tonalAttackThreshold = std::min(frameThreshold, std::max(0.255f, frameThreshold * 0.57f));
    const float sustainThreshold = std::min(frameThreshold, std::max(0.30f, frameThreshold * 0.67f));
    const int minNoteFrames = std::max(1, static_cast<int>(std::round((minNoteLengthMs / 1000.0f) / (kBasicPitchHop / kAnalysisSampleRate))));
    constexpr int kEnergyThreshold = 11;

    const int minNoteIdx = cleanMusicalMode ? (24 - kMidiOffset) : 0;   // C1 (32.7 Hz)
    const int maxNoteIdx = cleanMusicalMode ? (96 - kMidiOffset) : (kNumFreqOut - 1); // C7 (2093 Hz)

    const auto onsets = computeInferredOnsets(onsetsPG, notesPG);
    auto remainingEnergy = notesPG;

    auto maxRawOnsetNear = [&](int centerF, int nIdx, int radBefore, int radAfter) -> float {
        if (nIdx < 0 || nIdx >= kNumFreqOut)
            return 0.0f;
        float mx = 0.0f;
        const int fLo = std::max(0, centerF - radBefore);
        const int fHi = std::min(nFrames - 1, centerF + radAfter);
        for (int f = fLo; f <= fHi; ++f)
            mx = std::max(mx, rawOnsetsPG[static_cast<size_t>(f)][static_cast<size_t>(nIdx)]);
        return mx;
    };

    auto meanSpecInRange = [&](int nIdx, int f0, int f1) -> float {
        if (!hasSpec || nIdx < 0 || nIdx >= kNumFreqOut)
            return 0.0f;
        const int a = std::clamp(f0, 0, nFrames - 1);
        const int b = std::clamp(f1, a + 1, nFrames);
        double sum = 0.0;
        for (int f = a; f < b; ++f)
            sum += static_cast<double>(spectralAmp[static_cast<size_t>(f)][static_cast<size_t>(nIdx)]);
        return static_cast<float>(sum / static_cast<double>(b - a));
    };

    auto clearFrameEnergy = [&](int f, int nIdx, float curEnergy, float thresh) {
        remainingEnergy[static_cast<size_t>(f)][static_cast<size_t>(nIdx)] = 0.0f;
        for (int adj : {nIdx - 1, nIdx + 1})
        {
            if (adj < 0 || adj > kMaxNoteIdx)
                continue;
            // In cleanMusicalMode, keep adjacent semitone if it has an independent attack or strong tonal peak (e.g. half-step melody G#4->A4)
            bool protectAdj = false;
            if (cleanMusicalMode)
            {
                const float adjOnset = maxRawOnsetNear(f, adj, 3, 2);
                const float adjE = remainingEnergy[static_cast<size_t>(f)][static_cast<size_t>(adj)];
                const float adjTc = hasTonal ? tonalConf[static_cast<size_t>(f)][static_cast<size_t>(adj)] : 0.0f;
                if (adjOnset >= 0.34f || (adjE >= curEnergy * 0.85f && adjE >= thresh * 0.85f && adjTc >= 0.65f))
                    protectAdj = true;
            }
            if (!protectAdj)
                remainingEnergy[static_cast<size_t>(f)][static_cast<size_t>(adj)] = 0.0f;
        }
    };

    struct PgIndex
    {
        float* value;
        int frameIdx;
        int noteIdx;
    };
    std::vector<PgIndex> remainingIndex;
    remainingIndex.reserve(static_cast<size_t>(nFrames) * kNumFreqOut);
    for (int f = 0; f < nFrames; ++f)
    {
        for (int n = minNoteIdx; n <= maxNoteIdx; ++n)
            remainingIndex.push_back({&remainingEnergy[static_cast<size_t>(f)][static_cast<size_t>(n)], f, n});
    }

    const int lastFrame = nFrames - 1;

    // Onset-anchored backward pass
    for (int frameIdx = lastFrame - 1; frameIdx >= 0; --frameIdx)
    {
        for (int noteIdx = maxNoteIdx; noteIdx >= minNoteIdx; --noteIdx)
        {
            const float onset = onsets[static_cast<size_t>(frameIdx)][static_cast<size_t>(noteIdx)];
            const float prev = (frameIdx <= 0) ? onset : onsets[static_cast<size_t>(frameIdx - 1)][static_cast<size_t>(noteIdx)];
            const float next = (frameIdx >= lastFrame) ? onset : onsets[static_cast<size_t>(frameIdx + 1)][static_cast<size_t>(noteIdx)];

            if (onset < onsetThreshold || onset < prev || onset < next)
                continue;

            const float rawOnsetPeak = maxRawOnsetNear(frameIdx, noteIdx, 1, 1);

            // Sustain-continuity & cross-pitch onset bleed guard:
            // suppress weak bleed while allowing genuine strong re-attacks (e.g. bar downbeat bass hits).
            if (cleanMusicalMode && frameIdx >= 6 && frameIdx + 2 < nFrames)
            {
                float prevMean = 0.0f;
                float prevMax = 0.0f;
                for (int pf = frameIdx - 6; pf <= frameIdx - 1; ++pf)
                {
                    const float val = notesPG[static_cast<size_t>(pf)][static_cast<size_t>(noteIdx)];
                    prevMean += val;
                    prevMax = std::max(prevMax, val);
                }
                prevMean /= 6.0f;

                const float afterMean = 0.5f * (notesPG[static_cast<size_t>(frameIdx + 1)][static_cast<size_t>(noteIdx)]
                                                + notesPG[static_cast<size_t>(frameIdx + 2)][static_cast<size_t>(noteIdx)]);
                const float rawOnsetVal = rawOnsetsPG[static_cast<size_t>(frameIdx)][static_cast<size_t>(noteIdx)];
                const float specBefore = meanSpecInRange(noteIdx, frameIdx - 5, frameIdx);
                const float specAfter = meanSpecInRange(noteIdx, frameIdx + 1, frameIdx + 5);
                const bool hasSpecJump = (specAfter > specBefore * 1.18f);

                float maxOtherRawOnset = 0.0f;
                for (int f = std::max(0, frameIdx - 1); f <= std::min(nFrames - 1, frameIdx + 1); ++f)
                {
                    for (int on = minNoteIdx; on <= maxNoteIdx; ++on)
                    {
                        if (std::abs(on - noteIdx) <= 1)
                            continue;
                        maxOtherRawOnset = std::max(maxOtherRawOnset, rawOnsetsPG[static_cast<size_t>(f)][static_cast<size_t>(on)]);
                    }
                }

                const float percHere = (percussiveMask.size() == static_cast<size_t>(nFrames)) ? percussiveMask[static_cast<size_t>(frameIdx)] : 0.0f;
                const bool strongTrueReattack = hasSpecJump && (rawOnsetPeak >= std::max(0.50f, onsetThreshold)) && (percHere < 0.18f);
                const bool alreadySustaining = (prevMean >= frameThreshold * 0.78f) && (prevMax >= frameThreshold);
                const bool weakReattack = (rawOnsetVal < 0.80f)
                                          && (afterMean <= prevMean + 0.10f)
                                          && !strongTrueReattack;
                const bool crossPitchBleed = (prevMax >= frameThreshold * 0.65f)
                                               && (maxOtherRawOnset > rawOnsetVal + 0.08f)
                                               && (afterMean <= prevMean + 0.14f)
                                               && !strongTrueReattack;
                const bool weakInferredOnset = (prevMean >= 0.25f) && (rawOnsetVal < 0.28f);

                if ((alreadySustaining && weakReattack) || crossPitchBleed || weakInferredOnset)
                    continue;
            }

            // Onset-confirmed tonal hysteresis: recovers inner chord voicings (e.g. E3, F#3) and half-steps (A4)
            // whose CNN onset head fired cleanly and spectral peak is sharp, excluding harmonic overtones of active lower notes.
            float tonalPeakStart = 0.0f;
            float percStart = 0.0f;
            if (hasTonal && percussiveMask.size() == static_cast<size_t>(nFrames))
            {
                const int tfHi = std::min(nFrames - 1, frameIdx + 4);
                for (int tf = frameIdx; tf <= tfHi; ++tf)
                    tonalPeakStart = std::max(tonalPeakStart, tonalConf[static_cast<size_t>(tf)][static_cast<size_t>(noteIdx)]);
                percStart = percussiveMask[static_cast<size_t>(frameIdx)];
            }
            bool looksLikeOvertoneOfLower = false;
            if (cleanMusicalMode && hasSpec)
            {
                const float curSpec = meanSpecInRange(noteIdx, frameIdx + 1, frameIdx + 8);
                for (int hDiff : {12, 19, 24})
                {
                    const int lIdx = noteIdx - hDiff;
                    if (lIdx < minNoteIdx)
                        continue;
                    if (notesPG[static_cast<size_t>(std::min(nFrames - 1, frameIdx + 3))][static_cast<size_t>(lIdx)] < sustainThreshold)
                        continue;
                    const float lSpec = meanSpecInRange(lIdx, frameIdx + 1, frameIdx + 8);
                    const float oct2Spec = (hDiff == 19) ? meanSpecInRange(lIdx + 12, frameIdx + 1, frameIdx + 8) : 0.0f;
                    const bool strongFifthExceedsOctave = (hDiff == 19) && (curSpec > oct2Spec * 1.08f);
                    if (lSpec > curSpec * 1.15f && !strongFifthExceedsOctave)
                    {
                        looksLikeOvertoneOfLower = true;
                        break;
                    }
                }
            }
            const bool isTonalOnset = cleanMusicalMode
                                      && !looksLikeOvertoneOfLower
                                      && (rawOnsetPeak >= std::max(0.50f, onsetThreshold))
                                      && (tonalPeakStart >= 0.78f)
                                      && (percStart <= 0.22f);
            const float entryThresh = isTonalOnset ? tonalAttackThreshold : frameThreshold;

            float noteSpecPeak = hasSpec ? spectralAmp[static_cast<size_t>(frameIdx)][static_cast<size_t>(noteIdx)] : 0.0f;
            int i = frameIdx + 1;
            int k = 0;
            int aboveCount = (remainingEnergy[static_cast<size_t>(frameIdx)][static_cast<size_t>(noteIdx)] >= entryThresh) ? 1 : 0;
            float peakNotePG = remainingEnergy[static_cast<size_t>(frameIdx)][static_cast<size_t>(noteIdx)];
            while (i < lastFrame && k < kEnergyThreshold)
            {
                const float e = remainingEnergy[static_cast<size_t>(i)][static_cast<size_t>(noteIdx)];
                peakNotePG = std::max(peakNotePG, e);
                if (e >= entryThresh)
                    ++aboveCount;

                const bool established = isTonalOnset ? (aboveCount >= 2) : (aboveCount >= 4 && peakNotePG >= entryThresh + 0.05f);
                bool keepAlive = (e >= entryThresh);
                if (cleanMusicalMode && established && !keepAlive && e >= sustainThreshold && hasTonal)
                {
                    const float tcNow = tonalConf[static_cast<size_t>(i)][static_cast<size_t>(noteIdx)];
                    const float saNow = hasSpec ? spectralAmp[static_cast<size_t>(i)][static_cast<size_t>(noteIdx)] : 1.0f;
                    noteSpecPeak = std::max(noteSpecPeak, saNow);
                    const bool sigRinging = !hasSpec || (saNow >= noteSpecPeak * 0.31f);
                    if (tcNow >= 0.58f && sigRinging)
                        keepAlive = true;
                }

                if (!keepAlive)
                    ++k;
                else
                    k = 0;
                ++i;
            }
            i -= k;

            if (i - frameIdx <= minNoteFrames || peakNotePG < entryThresh + 0.02f)
                continue;

            double amp = 0.0;
            for (int f = frameIdx; f < i; ++f)
            {
                const float e = remainingEnergy[static_cast<size_t>(f)][static_cast<size_t>(noteIdx)];
                amp += e;
                clearFrameEnergy(f, noteIdx, e, entryThresh);
            }
            amp /= static_cast<double>(i - frameIdx);

            NoteEvent ev;
            ev.startTime = modelFrameToTime(frameIdx);
            ev.endTime = modelFrameToTime(i);
            ev.startFrame = frameIdx;
            ev.endFrame = i;
            ev.midiPitch = noteIdx + kMidiOffset;
            ev.amplitude = static_cast<float>(std::clamp(amp, 0.1, 1.0));
            events.push_back(std::move(ev));
        }
    }

    // Melodia trick for sustained notes without sharp onsets
    std::sort(remainingIndex.begin(), remainingIndex.end(), [](const PgIndex& a, const PgIndex& b) {
        return *a.value > *b.value;
    });

    for (const auto& entry : remainingIndex)
    {
        float energy = *entry.value;
        if (energy == 0.0f)
            continue;
        if (energy <= frameThreshold)
            break;

        const int frameIdx = entry.frameIdx;
        const int noteIdx = entry.noteIdx;
        const float peakSpecAtAnchor = hasSpec ? spectralAmp[static_cast<size_t>(frameIdx)][static_cast<size_t>(noteIdx)] : 1.0f;
        clearFrameEnergy(frameIdx, noteIdx, energy, frameThreshold);

        auto inhibit = [&](int f, int n, int k) {
            const float e = remainingEnergy[static_cast<size_t>(f)][static_cast<size_t>(n)];
            bool keepAlive = (e >= frameThreshold);
            if (cleanMusicalMode && !keepAlive && e >= std::min(sustainThreshold, 0.28f) && hasTonal)
            {
                const float tcNow = tonalConf[static_cast<size_t>(f)][static_cast<size_t>(n)];
                const float saNow = hasSpec ? spectralAmp[static_cast<size_t>(f)][static_cast<size_t>(n)] : 1.0f;
                if (tcNow >= 0.55f && (!hasSpec || saNow >= peakSpecAtAnchor * 0.32f))
                    keepAlive = true;
            }
            if (!keepAlive)
                ++k;
            else
                k = 0;

            clearFrameEnergy(f, n, e, frameThreshold);
            return k;
        };

        int i = frameIdx + 1;
        int k = 0;
        while (i < lastFrame && k < kEnergyThreshold)
        {
            k = inhibit(i, noteIdx, k);
            ++i;
        }
        const int iEnd = i - 1 - k;

        i = frameIdx - 1;
        k = 0;
        while (i > 0 && k < kEnergyThreshold)
        {
            k = inhibit(i, noteIdx, k);
            --i;
        }
        const int iStart = i + 1 + k;

        if (iEnd - iStart <= minNoteFrames)
            continue;

        double amp = 0.0;
        for (int f = iStart; f < iEnd; ++f)
            amp += notesPG[static_cast<size_t>(f)][static_cast<size_t>(noteIdx)];
        amp /= static_cast<double>(iEnd - iStart);

        if (cleanMusicalMode && amp < std::max(0.32, static_cast<double>(frameThreshold) * 0.86))
            continue;

        NoteEvent ev;
        ev.startTime = modelFrameToTime(iStart);
        ev.endTime = modelFrameToTime(iEnd);
        ev.startFrame = iStart;
        ev.endFrame = iEnd;
        ev.midiPitch = noteIdx + kMidiOffset;
        ev.amplitude = static_cast<float>(std::clamp(amp, 0.1, 1.0));
        events.push_back(std::move(ev));
    }

    // Recover octave-masked upper chord tones (e.g. A3 masked beneath A2's harmonic stack when upper FFT amplitude >> lower)
    if (cleanMusicalMode && hasSpec && hasTonal)
    {
        for (int f = 1; f < nFrames - minNoteFrames; ++f)
        {
            for (int lowPitch = 36; lowPitch <= 55; ++lowPitch)
            {
                const int uPitch = lowPitch + 12;
                const int lIdx = lowPitch - kMidiOffset;
                const int uIdx = uPitch - kMidiOffset;
                if (rawOnsetsPG[static_cast<size_t>(f)][static_cast<size_t>(lIdx)] < 0.42f)
                    continue;

                const float uOnset = maxRawOnsetNear(f, uIdx, 3, 3);
                if (uOnset < std::max(0.38f, onsetThreshold * 0.76f))
                    continue;

                bool alreadyHasU = false;
                for (const auto& ev : events)
                {
                    if (ev.midiPitch == uPitch && ev.startFrame <= f + 8 && ev.endFrame >= f + 4)
                    {
                        alreadyHasU = true;
                        break;
                    }
                }
                if (alreadyHasU)
                    continue;

                const float lSpec = meanSpecInRange(lIdx, f + 1, f + 12);
                const float uSpec = meanSpecInRange(uIdx, f + 1, f + 12);
                const float uTc = tonalConf[static_cast<size_t>(std::min(nFrames - 1, f + 3))][static_cast<size_t>(uIdx)];
                if (uSpec < lSpec * 1.45f || uSpec < 0.08f || uTc < 0.78f)
                    continue;

                int endF = f + 1;
                int lowCnt = 0;
                while (endF < lastFrame && lowCnt < 10)
                {
                    const float curSpec = spectralAmp[static_cast<size_t>(endF)][static_cast<size_t>(uIdx)];
                    const float curPg = notesPG[static_cast<size_t>(endF)][static_cast<size_t>(uIdx)];
                    const float curTc = tonalConf[static_cast<size_t>(endF)][static_cast<size_t>(uIdx)];
                    if ((curSpec >= uSpec * 0.42f && curTc >= 0.60f) || curPg >= sustainThreshold)
                        lowCnt = 0;
                    else
                        ++lowCnt;
                    if (endF > f + minNoteFrames && maxRawOnsetNear(endF, uIdx, 0, 0) >= onsetThreshold)
                        break;
                    ++endF;
                }
                endF -= lowCnt;
                if (endF - f > minNoteFrames)
                {
                    double amp = 0.0;
                    for (int ff = f; ff < endF; ++ff)
                        amp += std::max(notesPG[static_cast<size_t>(ff)][static_cast<size_t>(uIdx)], sustainThreshold);
                    amp /= static_cast<double>(endF - f);
                    NoteEvent rec;
                    rec.startTime = modelFrameToTime(f);
                    rec.endTime = modelFrameToTime(endF);
                    rec.startFrame = f;
                    rec.endFrame = endF;
                    rec.midiPitch = uPitch;
                    rec.amplitude = static_cast<float>(std::clamp(std::max(amp, 0.48), 0.1, 1.0));
                    events.push_back(std::move(rec));
                }
            }
        }
    }

    std::sort(events.begin(), events.end(), [](const NoteEvent& a, const NoteEvent& b) {
        return a.startFrame < b.startFrame || (a.startFrame == b.startFrame && a.endFrame < b.endFrame);
    });

    // Merge overlapping duplicates or weak non-onset tail slivers without merging genuine re-attacks
    if (cleanMusicalMode && events.size() > 1)
    {
        std::vector<NoteEvent> merged;
        merged.reserve(events.size());
        for (auto& ev : events)
        {
            const int nIdx = ev.midiPitch - kMidiOffset;
            const float evRawOnset = maxRawOnsetNear(ev.startFrame, nIdx, 1, 1);
            float evInfOnset = 0.0f;
            if (nIdx >= 0 && nIdx < kNumFreqOut)
            {
                for (int f = std::max(0, ev.startFrame - 1); f <= std::min(nFrames - 1, ev.startFrame + 1); ++f)
                    evInfOnset = std::max(evInfOnset, onsets[static_cast<size_t>(f)][static_cast<size_t>(nIdx)]);
            }

            bool mergedIntoPrev = false;
            for (size_t i = merged.size(); i-- > 0;)
            {
                auto& prev = merged[i];
                if (prev.midiPitch != ev.midiPitch)
                    continue;

                const double gapSec = ev.startTime - prev.endTime;
                if (gapSec > 0.16)
                    break;

                const bool strictlyOverlaps = (ev.startFrame < prev.endFrame);
                const bool weakTailSliver = (gapSec >= 0.0
                                             && evInfOnset < onsetThreshold
                                             && evRawOnset < std::max(0.36f, onsetThreshold * 0.72f)
                                             && ((ev.endTime - ev.startTime) < 0.16 || ev.amplitude < prev.amplitude * 0.90f));
                if (strictlyOverlaps || weakTailSliver)
                {
                    prev.endTime = std::max(prev.endTime, ev.endTime);
                    prev.endFrame = std::max(prev.endFrame, ev.endFrame);
                    prev.amplitude = std::max(prev.amplitude, ev.amplitude);
                    mergedIntoPrev = true;
                    break;
                }
            }
            if (!mergedIntoPrev)
                merged.push_back(std::move(ev));
        }
        events = std::move(merged);
    }

    // Note-level broadband percussion ghost pruning
    if (suppressPercussion && percussiveMask.size() == static_cast<size_t>(nFrames) && hasTonal)
    {
        std::vector<NoteEvent> tonalEvents;
        tonalEvents.reserve(events.size());
        for (auto& ev : events)
        {
            const int nIdx = ev.midiPitch - kMidiOffset;
            const int f0 = std::clamp(ev.startFrame, 0, nFrames - 1);
            const int f1 = std::clamp(ev.endFrame, f0 + 1, nFrames);
            const int durFrames = f1 - f0;

            double sumPerc = 0.0;
            double sumTonal = 0.0;
            for (int f = f0; f < f1; ++f)
            {
                sumPerc += static_cast<double>(percussiveMask[static_cast<size_t>(f)]);
                if (nIdx >= 0 && nIdx < kNumFreqOut)
                    sumTonal += static_cast<double>(tonalConf[static_cast<size_t>(f)][static_cast<size_t>(nIdx)]);
            }
            const double meanPerc = sumPerc / static_cast<double>(durFrames);
            const double meanTonal = sumTonal / static_cast<double>(durFrames);
            const float peakRaw = maxRawOnsetNear(ev.startFrame, nIdx, 1, 2);

            const bool isDrumGhost = (durFrames <= 24)
                                     && ((meanPerc > 0.16 && meanTonal < 0.48)
                                         || (ev.amplitude < 0.50f && meanTonal < 0.25));
            const bool strongTonalOnsetNote = (meanTonal >= 0.78)
                                              && (peakRaw >= std::max(0.46f, onsetThreshold * 0.92f))
                                              && (meanPerc < 0.16)
                                              && (ev.amplitude >= tonalAttackThreshold + 0.03f);
            const bool isWeakBleed = cleanMusicalMode
                                     && !strongTonalOnsetNote
                                     && ((ev.amplitude < frameThreshold * 0.90f)
                                         || (ev.amplitude < std::max(0.32f, frameThreshold + 0.08f) && (durFrames <= 32 || meanTonal < 0.55)));
            if (!isDrumGhost && !isWeakBleed)
                tonalEvents.push_back(std::move(ev));
        }
        events = std::move(tonalEvents);
    }

    // Suppress true harmonic overtone ghosts (+12, +19, +24) while preserving genuine chord intervals (5ths, octaves)
    if (cleanMusicalMode && events.size() > 1)
    {
        std::vector<bool> keep(events.size(), true);
        for (size_t hi = 0; hi < events.size(); ++hi)
        {
            const auto& h = events[hi];
            const int hIdx = h.midiPitch - kMidiOffset;
            const float peakOnset = (hIdx >= 0 && hIdx < kNumFreqOut) ? maxRawOnsetNear(h.startFrame, hIdx, 1, 2) : 0.0f;
            float hTonal = 0.0f;
            if (hasTonal && hIdx >= 0 && hIdx < kNumFreqOut)
            {
                const int f0 = std::clamp(h.startFrame, 0, nFrames - 1);
                const int f1 = std::clamp(h.endFrame, f0 + 1, nFrames);
                double sumT = 0.0;
                for (int f = f0; f < f1; ++f)
                    sumT += static_cast<double>(tonalConf[static_cast<size_t>(f)][static_cast<size_t>(hIdx)]);
                hTonal = static_cast<float>(sumT / static_cast<double>(f1 - f0));
            }
            const float hSpec = meanSpecInRange(hIdx, h.startFrame, h.endFrame);

            for (size_t other = 0; other < events.size(); ++other)
            {
                if (other == hi || !keep[other])
                    continue;
                const auto& l = events[other];
                const int overlapStart = std::max(h.startFrame, l.startFrame);
                const int overlapEnd = std::min(h.endFrame, l.endFrame);
                const int hDur = std::max(1, h.endFrame - h.startFrame);
                if (overlapEnd <= overlapStart)
                    continue;
                const double overlapFrac = static_cast<double>(overlapEnd - overlapStart) / static_cast<double>(hDur);

                // 1. Adjacent-semitone bleed (±1): suppress weaker bleed without clear onset
                if (std::abs(h.midiPitch - l.midiPitch) == 1
                    && overlapFrac >= 0.72
                    && h.amplitude < l.amplitude * 0.62f
                    && peakOnset < onsetThreshold + 0.08f)
                {
                    keep[hi] = false;
                    break;
                }

                // 2. Harmonic overtones (+12, +19, +24) verified against acoustic FFT ratios
                const int diff = h.midiPitch - l.midiPitch;
                if (diff > 0)
                {
                    const int lIdx = l.midiPitch - kMidiOffset;
                    const float lSpec = meanSpecInRange(lIdx, overlapStart, overlapEnd);
                    const bool sameAttack = std::abs(h.startFrame - l.startFrame) <= 3;

                    if (diff == 12)
                    {
                        const bool lateTailGhost = (h.startFrame > l.startFrame + 5) && (overlapFrac >= 0.75) && (peakOnset < 0.42f);
                        const bool passiveOctaveHarmonic = hasSpec && (hSpec < lSpec * 0.62f) && (h.amplitude < l.amplitude * 0.78f);
                        const bool weakCoStartingOctave = hasSpec && (h.amplitude < frameThreshold) && (hSpec < lSpec * 0.92f)
                                                          && (std::abs(h.startFrame - l.startFrame) <= 4) && (overlapFrac >= 0.75);
                        const bool weakerOctaveOver = overlapFrac >= 0.65
                                                      && (!hasSpec || hSpec < lSpec * 0.92f)
                                                      && (((h.amplitude < l.amplitude * 0.80f || lateTailGhost) && peakOnset < 0.48f)
                                                          || passiveOctaveHarmonic
                                                          || weakCoStartingOctave);
                        if (weakerOctaveOver)
                        {
                            keep[hi] = false;
                            break;
                        }
                    }
                    else if (diff == 19 || diff == 24)
                    {
                        // Check if physical 2nd harmonic (+12) is smaller than this +19 note or if +19/+24 has strong acoustic energy
                        const float oct2Spec = meanSpecInRange(lIdx + 12, overlapStart, overlapEnd);
                        const bool strongChordFifthOrOct = hasSpec && (hTonal >= 0.72f)
                                                           && ((diff == 19 && hSpec > oct2Spec * 1.08f)
                                                               || (hSpec >= lSpec * 0.42f && peakOnset >= 0.42f));
                        if (!strongChordFifthOrOct
                            && overlapFrac >= 0.70
                            && (sameAttack || overlapFrac >= 0.85)
                            && h.amplitude < l.amplitude * 0.85f
                            && peakOnset < 0.58f)
                        {
                            keep[hi] = false;
                            break;
                        }
                    }
                }
                // 3. Sub-octave (-12) bleed under a stronger upper octave without clear independent attack
                else if (diff == -12 && overlapFrac >= 0.70 && h.amplitude < l.amplitude * 0.80f && peakOnset < 0.50f)
                {
                    keep[hi] = false;
                    break;
                }
            }
        }

        std::vector<NoteEvent> filtered;
        filtered.reserve(events.size());
        for (size_t i = 0; i < events.size(); ++i)
        {
            if (keep[i])
                filtered.push_back(std::move(events[i]));
        }
        events = std::move(filtered);
    }

    // Attach contour pitch bends
    constexpr int kNumBinsTol = 25;
    constexpr int kContourBins = kNumFreqOut * kContoursBinsPerSemitone;
    for (auto& ev : events)
    {
        const int noteIdx = kContoursBinsPerSemitone
                            * (ev.midiPitch - 69 + 12 * static_cast<int>(std::round(std::log2(440.0f / kAnnotationsBaseFreq))));
        const int startIdx = std::max(noteIdx - kNumBinsTol, 0);
        const int endIdx = std::min(kContourBins, noteIdx + kNumBinsTol + 1);
        const float gaussStart = static_cast<float>(std::max(0, kNumBinsTol - noteIdx));
        const int pbShift = kNumBinsTol - std::max(0, kNumBinsTol - noteIdx);

        for (int f = ev.startFrame; f < ev.endFrame && f < nFrames; ++f)
        {
            int bend = 0;
            float maxW = 0.0f;
            for (int j = startIdx; j < endIdx; ++j)
            {
                const int k = j - startIdx;
                const float n = (gaussStart + static_cast<float>(k)) - static_cast<float>(kNumBinsTol);
                const float w = std::exp(-(n * n) / 50.0f) * contoursPG[static_cast<size_t>(f)][static_cast<size_t>(j)];
                if (w > maxW)
                {
                    maxW = w;
                    bend = k;
                }
            }
            ev.bends.push_back(bend - pbShift);
        }
    }

    return events;
}

} // namespace

struct BasicPitchEngine::Impl
{
    OnnxFeatures features;
    BasicPitchCNN cnn;
};

BasicPitchEngine::BasicPitchEngine()
    : mImpl(std::make_unique<Impl>())
{
}

BasicPitchEngine::~BasicPitchEngine() = default;

void BasicPitchEngine::reset()
{
    mImpl->cnn.reset();
    mContoursPG.clear();
    mNotesPG.clear();
    mOnsetsPG.clear();
    mPercussiveMask.clear();
    mTonalConfidence.clear();
    mSpectralAmp.clear();
    mNoteEvents.clear();
}

bool BasicPitchEngine::transcribe(const float* mono22050,
                                  size_t numSamples,
                                  float noteSensitivity,
                                  float splitSensitivity,
                                  float minNoteLengthMs,
                                  const std::atomic<bool>& cancelFlag,
                                  const ProgressCallback& progress,
                                  bool cleanMusicalMode,
                                  bool suppressPercussion,
                                  float tuningOffsetCents)
{
    reset();
    if (mono22050 == nullptr || numSamples < 512)
        return false;

    std::vector<float> tunedBuffer;
    const float* activeAudio = mono22050;
    if (cleanMusicalMode && std::abs(tuningOffsetCents) > 15.0f && std::abs(tuningOffsetCents) <= 55.0f)
    {
        tunedBuffer = applyTuningCompensation(mono22050, numSamples, tuningOffsetCents);
        if (tunedBuffer.size() == numSamples)
            activeAudio = tunedBuffer.data();
    }

    // Process in 30-second chunks (exact multiples of hop=256) with 2-second overlap
    constexpr size_t kStepFrames = 2584u;
    constexpr size_t kOverlapFrames = 172u;
    constexpr size_t kStepSamples = kStepFrames * kBasicPitchHop;       // ~30.00 s
    constexpr size_t kOverlapSamples = kOverlapFrames * kBasicPitchHop; // ~2.00 s
    constexpr size_t kSinglePassLimit = 45u * 22050u;                   // <= 45 s runs in single pass

    const size_t lookahead = static_cast<size_t>(BasicPitchCNN::getNumFramesLookahead());
    std::vector<float> zeroCqt(kNumHarmonics * kNumFreqIn, 0.0f);

    auto runChunk = [&](size_t sampleStart,
                        size_t sampleEnd,
                        size_t leftOverlapSamples,
                        size_t coreSamples,
                        bool isFinalChunk) -> bool {
        const size_t chunkSamples = sampleEnd - sampleStart;
        std::vector<float> chunkAudio(activeAudio + sampleStart, activeAudio + sampleEnd);

        size_t chunkFrames = 0;
        const float* stackedCqt = mImpl->features.compute(chunkAudio.data(), chunkSamples, chunkFrames);
        if (chunkFrames == 0 || cancelFlag.load(std::memory_order_relaxed))
        {
            mImpl->features.releaseOutput();
            return false;
        }

        std::vector<std::vector<float>> cPG(chunkFrames, std::vector<float>(kNumFreqIn, 0.0f));
        std::vector<std::vector<float>> nPG(chunkFrames, std::vector<float>(kNumFreqOut, 0.0f));
        std::vector<std::vector<float>> oPG(chunkFrames, std::vector<float>(kNumFreqOut, 0.0f));

        mImpl->cnn.reset();

        for (size_t i = 0; i < lookahead; ++i)
            mImpl->cnn.frameInference(zeroCqt.data(), cPG[0], nPG[0], oPG[0]);

        const size_t initialFrames = std::min(lookahead, chunkFrames);
        for (size_t f = 0; f < initialFrames; ++f)
            mImpl->cnn.frameInference(stackedCqt + f * kNumHarmonics * kNumFreqIn, cPG[0], nPG[0], oPG[0]);

        for (size_t f = initialFrames; f < chunkFrames; ++f)
        {
            if ((f % 64 == 0) && cancelFlag.load(std::memory_order_relaxed))
            {
                mImpl->features.releaseOutput();
                return false;
            }
            mImpl->cnn.frameInference(stackedCqt + f * kNumHarmonics * kNumFreqIn,
                                      cPG[f - lookahead],
                                      nPG[f - lookahead],
                                      oPG[f - lookahead]);
        }

        for (size_t f = chunkFrames; f < chunkFrames + lookahead; ++f)
        {
            const size_t outIdx = f - lookahead;
            if (outIdx < chunkFrames)
                mImpl->cnn.frameInference(zeroCqt.data(), cPG[outIdx], nPG[outIdx], oPG[outIdx]);
        }

        mImpl->features.releaseOutput();

        const size_t trimL = std::min(chunkFrames, leftOverlapSamples / kBasicPitchHop);
        const size_t expectedCoreFrames = coreSamples / kBasicPitchHop;
        const size_t keepEnd = isFinalChunk ? chunkFrames : std::min(chunkFrames, trimL + expectedCoreFrames);

        for (size_t f = trimL; f < keepEnd; ++f)
        {
            mContoursPG.push_back(std::move(cPG[f]));
            mNotesPG.push_back(std::move(nPG[f]));
            mOnsetsPG.push_back(std::move(oPG[f]));
        }
        return true;
    };

    if (numSamples <= kSinglePassLimit)
    {
        if (progress)
            progress(0.55f, "Transcribing notes (Basic Pitch)...");
        if (!runChunk(0, numSamples, 0, numSamples, true))
            return false;
    }
    else
    {
        const size_t numChunks = (numSamples + kStepSamples - 1) / kStepSamples;
        for (size_t c = 0; c < numChunks; ++c)
        {
            if (cancelFlag.load(std::memory_order_relaxed))
                return false;

            const size_t coreStart = c * kStepSamples;
            const size_t coreEnd = std::min(numSamples, coreStart + kStepSamples);
            const size_t winStart = (coreStart > kOverlapSamples) ? (coreStart - kOverlapSamples) : 0;
            const size_t winEnd = std::min(numSamples, coreEnd + kOverlapSamples);

            if (progress)
            {
                const float frac = static_cast<float>(c) / static_cast<float>(numChunks);
                progress(0.45f + 0.35f * frac,
                         "Transcribing notes (Basic Pitch chunk " + std::to_string(c + 1) + "/" + std::to_string(numChunks) + ")...");
            }

            if (!runChunk(winStart, winEnd, coreStart - winStart, coreEnd - coreStart, coreEnd >= numSamples))
                return false;
        }
    }

    if (cancelFlag.load(std::memory_order_relaxed))
        return false;

    if (progress)
        progress(0.80f, "Computing spectral harmonicity mask...");

    computeSpectralMasks(activeAudio, numSamples, mNotesPG.size(), mPercussiveMask, mTonalConfidence, mSpectralAmp);

    if (progress)
        progress(0.84f, "Extracting note events...");

    updateNoteEvents(noteSensitivity, splitSensitivity, minNoteLengthMs, cleanMusicalMode, suppressPercussion);
    return true;
}

void BasicPitchEngine::updateNoteEvents(float noteSensitivity,
                                        float splitSensitivity,
                                        float minNoteLengthMs,
                                        bool cleanMusicalMode,
                                        bool suppressPercussion)
{
    if (mNotesPG.empty())
    {
        mNoteEvents.clear();
        return;
    }

    mNoteEvents = extractNotesFromPosteriorgrams(mNotesPG,
                                                 mOnsetsPG,
                                                 mContoursPG,
                                                 mPercussiveMask,
                                                 mTonalConfidence,
                                                 mSpectralAmp,
                                                 noteSensitivity,
                                                 splitSensitivity,
                                                 minNoteLengthMs,
                                                 cleanMusicalMode,
                                                 suppressPercussion);
}

} // namespace chordlens
