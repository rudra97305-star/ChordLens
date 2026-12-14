// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#include "BassTracker.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>
#include <limits>

namespace chordlens
{

namespace
{

// Zero-phase forward-backward Butterworth bandpass (28 Hz .. 220 Hz)
std::vector<float> extractLowBand(const float* monoSamples, size_t numSamples, double sampleRate)
{
    std::vector<float> band(monoSamples, monoSamples + numSamples);

    auto lpCoeffs = juce::dsp::FilterDesign<float>::designIIRLowpassHighOrderButterworthMethod(220.0f, sampleRate, 4);
    auto hpCoeffs = juce::dsp::FilterDesign<float>::designIIRHighpassHighOrderButterworthMethod(28.0f, sampleRate, 2);

    auto runStages = [&](std::vector<juce::dsp::IIR::Filter<float>>& stages, bool reverse) {
        for (auto& st : stages)
            st.reset();
        if (!reverse)
        {
            for (size_t i = 0; i < numSamples; ++i)
            {
                float s = band[i];
                for (auto& st : stages)
                    s = st.processSample(s);
                band[i] = s;
            }
        }
        else
        {
            for (size_t i = numSamples; i-- > 0;)
            {
                float s = band[i];
                for (auto& st : stages)
                    s = st.processSample(s);
                band[i] = s;
            }
        }
    };

    std::vector<juce::dsp::IIR::Filter<float>> lpStages(lpCoeffs.size());
    for (size_t i = 0; i < lpCoeffs.size(); ++i)
        lpStages[i].coefficients = lpCoeffs[static_cast<int>(i)];

    std::vector<juce::dsp::IIR::Filter<float>> hpStages(hpCoeffs.size());
    for (size_t i = 0; i < hpCoeffs.size(); ++i)
        hpStages[i].coefficients = hpCoeffs[static_cast<int>(i)];

    runStages(hpStages, false);
    runStages(hpStages, true);
    runStages(lpStages, false);
    runStages(lpStages, true);

    return band;
}

double freqToMidi(double hz)
{
    return 69.0 + 12.0 * std::log2(hz / 440.0);
}

double midiToFreq(double midi)
{
    return 440.0 * std::pow(2.0, (midi - 69.0) / 12.0);
}

// Beta PDF-like weight for pYIN thresholds (centered around ~0.10)
double betaThresholdWeight(double cmndfVal)
{
    if (cmndfVal <= 0.0 || cmndfVal >= 0.45)
        return 0.0;
    const double u = cmndfVal / 0.45;
    return std::pow(u, 1.2) * std::pow(1.0 - u, 6.0);
}

constexpr int kSpecFftOrder = 13; // 8192 -> ~2.69 Hz/bin at 22050 Hz
constexpr int kSpecFftSize = 1 << kSpecFftOrder;
constexpr int kSpecWinSize = 4096; // 185 ms Hann window gives crisp semitone resolution down to E1/B1

struct SubBassSpectrum
{
    int frameStep = 2; // compute every 2nd hop (~23ms)
    int numSpecFrames = 0;
    int maxUsefulBin = 0;
    double binHz = 1.0;
    std::vector<float> magFlat; // [numSpecFrames * maxUsefulBin]
    std::vector<float> peakMag; // per spec frame peak in [28..180 Hz]

    float sampleMagAtHz(int bassFrame, double hz) const
    {
        if (numSpecFrames <= 0 || maxUsefulBin < 4)
            return 0.0f;
        const double sf = static_cast<double>(bassFrame) / static_cast<double>(frameStep);
        const int s0 = std::clamp(static_cast<int>(std::floor(sf)), 0, numSpecFrames - 1);
        const int s1 = std::min(s0 + 1, numSpecFrames - 1);
        const float frac = static_cast<float>(sf - s0);

        const double bExact = hz / binHz;
        const int bCenter = std::clamp(static_cast<int>(std::round(bExact)), 1, maxUsefulBin - 2);
        auto peakInFrame = [&](int sIdx) {
            const size_t base = static_cast<size_t>(sIdx) * static_cast<size_t>(maxUsefulBin);
            return std::max({magFlat[base + static_cast<size_t>(bCenter - 1)],
                             magFlat[base + static_cast<size_t>(bCenter)],
                             magFlat[base + static_cast<size_t>(bCenter + 1)]});
        };
        return (1.0f - frac) * peakInFrame(s0) + frac * peakInFrame(s1);
    }

    float maxLowMag(int bassFrame) const
    {
        if (numSpecFrames <= 0)
            return 0.0f;
        const int s0 = std::clamp(bassFrame / frameStep, 0, numSpecFrames - 1);
        return peakMag[static_cast<size_t>(s0)];
    }

    // Finds strongest spectral peak in sub-bass [28..130 Hz] first when sub-bass energy is clearly active,
    // preventing mid-register chord fifths (e.g. E3 165Hz) from hijacking true A1/B1 bass notes.
    double dominantSubBassMidi(int bassFrame, float& outRelSalience) const
    {
        outRelSalience = 0.0f;
        if (numSpecFrames <= 0 || maxUsefulBin < 8)
            return -1.0;
        const int s = std::clamp(bassFrame / frameStep, 0, numSpecFrames - 1);
        const size_t base = static_cast<size_t>(s) * static_cast<size_t>(maxUsefulBin);
        const int minBin = std::max(2, static_cast<int>(std::floor(28.0 / binHz)));
        const int subMaxBin = std::min(maxUsefulBin - 2, static_cast<int>(std::ceil(132.0 / binHz)));
        const int midMaxBin = std::min(maxUsefulBin - 2, static_cast<int>(std::ceil(175.0 / binHz)));

        int bestSubB = -1;
        float bestSubM = 0.0f;
        for (int b = minBin; b <= subMaxBin; ++b)
        {
            const float m = magFlat[base + static_cast<size_t>(b)];
            if (m > bestSubM)
            {
                bestSubM = m;
                bestSubB = b;
            }
        }

        int bestAllB = bestSubB;
        float bestAllM = bestSubM;
        for (int b = subMaxBin + 1; b <= midMaxBin; ++b)
        {
            const float m = magFlat[base + static_cast<size_t>(b)];
            if (m > bestAllM)
            {
                bestAllM = m;
                bestAllB = b;
            }
        }

        // Prefer clear sub-bass peak [28..132 Hz] whenever it reaches >= 42% of mid-bass max
        const int bestB = (bestSubB >= minBin && bestSubM >= bestAllM * 0.42f) ? bestSubB : bestAllB;
        const float bestM = (bestB == bestSubB) ? bestSubM : bestAllM;
        if (bestB < minBin || bestM < 1.0e-5f)
            return -1.0;

        // Parabolic interpolation for sub-bin frequency accuracy
        const double mL = magFlat[base + static_cast<size_t>(bestB - 1)];
        const double mC = magFlat[base + static_cast<size_t>(bestB)];
        const double mR = magFlat[base + static_cast<size_t>(bestB + 1)];
        const double denom = mL - 2.0 * mC + mR;
        double delta = 0.0;
        if (std::abs(denom) > 1.0e-9)
            delta = std::clamp(0.5 * (mL - mR) / denom, -0.5, 0.5);

        const double hz = (static_cast<double>(bestB) + delta) * binHz;
        const double floorL = magFlat[base + static_cast<size_t>(std::max(1, bestB - 3))];
        const double floorR = magFlat[base + static_cast<size_t>(std::min(maxUsefulBin - 1, bestB + 3))];
        const double localFloor = std::max(1.0e-6, 0.5 * (floorL + floorR));
        outRelSalience = static_cast<float>(mC / localFloor);
        return freqToMidi(hz);
    }
};

SubBassSpectrum computeSubBassSpectrum(const float* monoSamples,
                                       size_t numSamples,
                                       int numBassFrames,
                                       double sampleRate,
                                       int hopSize)
{
    SubBassSpectrum spec;
    spec.frameStep = 2;
    spec.binHz = sampleRate / static_cast<double>(kSpecFftSize);
    spec.maxUsefulBin = std::min(kSpecFftSize / 2, static_cast<int>(std::ceil(380.0 / spec.binHz)) + 4);
    spec.numSpecFrames = std::max(1, (numBassFrames + spec.frameStep - 1) / spec.frameStep);
    spec.magFlat.assign(static_cast<size_t>(spec.numSpecFrames) * static_cast<size_t>(spec.maxUsefulBin), 0.0f);
    spec.peakMag.assign(static_cast<size_t>(spec.numSpecFrames), 0.0f);

    juce::dsp::FFT fft(kSpecFftOrder);
    std::vector<float> hann(kSpecWinSize);
    const double twoPi = 2.0 * juce::MathConstants<double>::pi;
    for (int i = 0; i < kSpecWinSize; ++i)
        hann[static_cast<size_t>(i)] = static_cast<float>(0.5 * (1.0 - std::cos(twoPi * i / (kSpecWinSize - 1))));

    std::vector<float> fftBuf(kSpecFftSize * 2, 0.0f);
    const int halfWin = kSpecWinSize / 2;
    const int bin28 = std::max(2, static_cast<int>(std::floor(28.0 / spec.binHz)));
    const int bin180 = std::min(spec.maxUsefulBin - 1, static_cast<int>(std::ceil(180.0 / spec.binHz)));

    for (int sf = 0; sf < spec.numSpecFrames; ++sf)
    {
        const int f = sf * spec.frameStep;
        const int center = f * hopSize + hopSize * 2;
        const int start = center - halfWin;
        std::fill(fftBuf.begin(), fftBuf.end(), 0.0f);
        for (int i = 0; i < kSpecWinSize; ++i)
        {
            const int si = start + i;
            if (si >= 0 && static_cast<size_t>(si) < numSamples)
                fftBuf[static_cast<size_t>(i)] = monoSamples[si] * hann[static_cast<size_t>(i)];
        }
        fft.performRealOnlyForwardTransform(fftBuf.data(), true);

        const size_t base = static_cast<size_t>(sf) * static_cast<size_t>(spec.maxUsefulBin);
        float pk = 0.0f;
        for (int b = 0; b < spec.maxUsefulBin; ++b)
        {
            const float m = std::hypot(fftBuf[static_cast<size_t>(b * 2)], fftBuf[static_cast<size_t>(b * 2 + 1)]);
            spec.magFlat[base + static_cast<size_t>(b)] = m;
            if (b >= bin28 && b <= bin180 && m > pk)
                pk = m;
        }
        spec.peakMag[static_cast<size_t>(sf)] = pk;
    }
    return spec;
}

} // namespace

BassAnalysisResult BassTracker::track(const float* monoSamples,
                                      size_t numSamples,
                                      double sampleRate,
                                      float minNoteLengthMs,
                                      const std::atomic<bool>* cancelFlag)
{
    BassAnalysisResult result;
    result.frameRate = sampleRate / static_cast<double>(kHopSize);

    if (monoSamples == nullptr || numSamples < static_cast<size_t>(kWindowSize) || sampleRate <= 0.0)
        return result;

    const std::vector<float> lowBand = extractLowBand(monoSamples, numSamples, sampleRate);

    const int halfWin = kWindowSize / 2;
    const int minLag = std::max(8, static_cast<int>(std::floor(sampleRate / midiToFreq(kMaxMidi + 1.0))));
    const int maxLag = std::min(halfWin - 2, static_cast<int>(std::ceil(sampleRate / midiToFreq(kMinMidi - 1.0))));

    if (maxLag <= minLag + 4)
        return result;

    const int numFrames = static_cast<int>((numSamples - kWindowSize) / kHopSize) + 1;
    if (numFrames <= 0)
        return result;

    const SubBassSpectrum subSpec = computeSubBassSpectrum(monoSamples, numSamples, numFrames, sampleRate, kHopSize);

    // 0.5-semitone HMM states from kMinMidi..kMaxMidi, plus 1 unvoiced state
    constexpr int kBinsPerSemi = 2;
    constexpr int kNumPitchStates = (kMaxMidi - kMinMidi) * kBinsPerSemi + 1; // 73
    constexpr int kUnvoicedState = kNumPitchStates;
    constexpr int kTotalStates = kNumPitchStates + 1;

    std::vector<float> frameRms(static_cast<size_t>(numFrames), 0.0f);
    float peakRms = 0.0f;

    // Store per-frame exact fractional MIDI candidates mapped to state index
    std::vector<std::vector<double>> obsLogProb(
        static_cast<size_t>(numFrames), std::vector<double>(kTotalStates, -14.0));
    std::vector<std::vector<double>> stateExactMidi(
        static_cast<size_t>(numFrames), std::vector<double>(kNumPitchStates, -1.0));

    std::vector<double> diff(static_cast<size_t>(maxLag + 2), 0.0);
    std::vector<double> cmndf(static_cast<size_t>(maxLag + 2), 1.0);

    for (int f = 0; f < numFrames; ++f)
    {
        if (cancelFlag != nullptr && (f % 64 == 0) && cancelFlag->load(std::memory_order_relaxed))
            return {};

        const size_t start = static_cast<size_t>(f) * kHopSize;
        double sumSq = 0.0;
        for (int i = 0; i < halfWin; ++i)
        {
            const double s = lowBand[start + static_cast<size_t>(i)];
            sumSq += s * s;
        }
        const float rms = static_cast<float>(std::sqrt(sumSq / static_cast<double>(halfWin)));
        frameRms[static_cast<size_t>(f)] = rms;
        if (rms > peakRms)
            peakRms = rms;
    }

    const float silenceFloor = std::max(1.0e-4f, peakRms * 0.015f);

    for (int f = 0; f < numFrames; ++f)
    {
        if (cancelFlag != nullptr && (f % 64 == 0) && cancelFlag->load(std::memory_order_relaxed))
            return {};

        const float rms = frameRms[static_cast<size_t>(f)];
        if (rms < silenceFloor)
        {
            obsLogProb[static_cast<size_t>(f)][kUnvoicedState] = -0.05;
            continue;
        }

        const size_t start = static_cast<size_t>(f) * kHopSize;
        std::fill(diff.begin(), diff.end(), 0.0);

        for (int tau = 1; tau <= maxLag + 1; ++tau)
        {
            double d = 0.0;
            for (int j = 0; j < halfWin; ++j)
            {
                const double delta = static_cast<double>(lowBand[start + static_cast<size_t>(j)])
                                     - static_cast<double>(lowBand[start + static_cast<size_t>(j + tau)]);
                d += delta * delta;
            }
            diff[static_cast<size_t>(tau)] = d;
        }

        cmndf[0] = 1.0;
        double runningSum = 0.0;
        for (int tau = 1; tau <= maxLag + 1; ++tau)
        {
            runningSum += diff[static_cast<size_t>(tau)];
            cmndf[static_cast<size_t>(tau)] = (runningSum > 1.0e-12) ? (diff[static_cast<size_t>(tau)] * tau / runningSum) : 1.0;
        }

        // pYIN candidate extraction: collect local minima + global min
        struct Cand
        {
            double exactMidi;
            double prob;
        };
        std::vector<Cand> cands;
        double minCmndf = 1.0;
        int minTau = minLag;

        for (int tau = minLag + 1; tau < maxLag; ++tau)
        {
            const double v = cmndf[static_cast<size_t>(tau)];
            if (v < minCmndf)
            {
                minCmndf = v;
                minTau = tau;
            }

            if (v < cmndf[static_cast<size_t>(tau - 1)] && v <= cmndf[static_cast<size_t>(tau + 1)] && v < 0.42)
            {
                double refinedTau = static_cast<double>(tau);
                const double denom = cmndf[static_cast<size_t>(tau - 1)] - 2.0 * v + cmndf[static_cast<size_t>(tau + 1)];
                if (std::abs(denom) > 1.0e-12)
                    refinedTau += std::clamp(0.5 * (cmndf[static_cast<size_t>(tau - 1)] - cmndf[static_cast<size_t>(tau + 1)]) / denom, -0.5, 0.5);

                const double midi = freqToMidi(sampleRate / refinedTau);
                if (midi >= kMinMidi - 0.5 && midi <= kMaxMidi + 0.5)
                {
                    double w = betaThresholdWeight(v) + 0.05 * std::max(0.0, 0.42 - v);

                    // Suppress subharmonic octave-down valleys (e.g. 2*T when T is already periodic)
                    const int halfTau = tau / 2;
                    if (halfTau >= minLag)
                    {
                        double bestHalf = 1.0;
                        for (int dt = -2; dt <= 2; ++dt)
                        {
                            const int ht = std::clamp(halfTau + dt, minLag, maxLag);
                            bestHalf = std::min(bestHalf, cmndf[static_cast<size_t>(ht)]);
                        }
                        if (bestHalf < 0.34)
                            w *= 0.04;
                    }
                    // Also check 1/3 subharmonic (3*T)
                    const int thirdTau = tau / 3;
                    if (thirdTau >= minLag)
                    {
                        double bestThird = 1.0;
                        for (int dt = -2; dt <= 2; ++dt)
                        {
                            const int tt = std::clamp(thirdTau + dt, minLag, maxLag);
                            bestThird = std::min(bestThird, cmndf[static_cast<size_t>(tt)]);
                        }
                        if (bestThird < 0.34)
                            w *= 0.04;
                    }

                    const float peakLow = subSpec.maxLowMag(f);
                    if (peakLow > 1.0e-5f)
                    {
                        const double hz = midiToFreq(midi);
                        const float specMag = subSpec.sampleMagAtHz(f, hz);
                        const float octUpMag = subSpec.sampleMagAtHz(f, hz * 2.0);
                        if (specMag < peakLow * 0.25f && octUpMag > specMag * 2.0f)
                            w *= 0.03;
                        // Give sub-bass fundamentals (<= 132 Hz) fair priority against loud chord fifths (>140 Hz)
                        const double octavePosBoost = (hz <= 132.0) ? 1.55 : 0.65;
                        const double ratio = std::clamp(static_cast<double>(specMag / peakLow), 0.0, 1.0);
                        w *= octavePosBoost * (0.15 + 1.85 * ratio * ratio);
                    }

                    cands.push_back({midi, w});
                }
            }
        }

        // Inject crisp high-res FFT sub-bass peak when YIN is slightly pulled by mid-band chord intervals
        float domSalience = 0.0f;
        const double domMidi = subSpec.dominantSubBassMidi(f, domSalience);
        if (domMidi >= kMinMidi - 0.5 && domMidi <= 49.0 && domSalience >= 2.0f)
        {
            const double domW = 0.34 * std::clamp((static_cast<double>(domSalience) - 1.4) / 2.5, 0.35, 1.0);
            cands.push_back({domMidi, domW});
        }

        // Fallback to global minimum if no deep valley found
        if (cands.empty() && minCmndf < 0.55)
        {
            const double midi = freqToMidi(sampleRate / static_cast<double>(minTau));
            if (midi >= kMinMidi - 0.5 && midi <= kMaxMidi + 0.5)
                cands.push_back({midi, std::max(0.02, 0.55 - minCmndf)});
        }

        double candSum = 0.0;
        for (const auto& c : cands)
            candSum += c.prob;

        // Higher RMS & cleaner periodicity => higher voiced prior
        const double voicedRatio = std::clamp((1.0 - minCmndf * 1.45), 0.05, 0.96);
        const double unvoicedProb = std::clamp(1.0 - voicedRatio, 0.04, 0.95);
        obsLogProb[static_cast<size_t>(f)][kUnvoicedState] = std::log(unvoicedProb);

        if (candSum > 1.0e-9)
        {
            for (const auto& c : cands)
            {
                const double p = voicedRatio * (c.prob / candSum);
                const int centerState = std::clamp(
                    static_cast<int>(std::round((c.exactMidi - kMinMidi) * kBinsPerSemi)),
                    0,
                    kNumPitchStates - 1);

                const double lp = std::log(std::max(1.0e-6, p));
                if (lp > obsLogProb[static_cast<size_t>(f)][static_cast<size_t>(centerState)])
                {
                    obsLogProb[static_cast<size_t>(f)][static_cast<size_t>(centerState)] = lp;
                    stateExactMidi[static_cast<size_t>(f)][static_cast<size_t>(centerState)] = c.exactMidi;
                }
                // Soften adjacent half-semitone state so 808 slides bridge cleanly
                for (int dState : {-1, 1})
                {
                    const int ns = centerState + dState;
                    if (ns >= 0 && ns < kNumPitchStates)
                    {
                        const double adjLp = lp - 0.9;
                        if (adjLp > obsLogProb[static_cast<size_t>(f)][static_cast<size_t>(ns)])
                        {
                            obsLogProb[static_cast<size_t>(f)][static_cast<size_t>(ns)] = adjLp;
                            stateExactMidi[static_cast<size_t>(f)][static_cast<size_t>(ns)] = c.exactMidi;
                        }
                    }
                }
            }
        }
    }

    // Viterbi HMM smoothing over pitch states + unvoiced
    std::vector<double> prevViterbi(kTotalStates, -1.0e9);
    std::vector<double> currViterbi(kTotalStates, -1.0e9);
    std::vector<int> backPtr(static_cast<size_t>(numFrames) * kTotalStates, kUnvoicedState);

    for (int s = 0; s < kTotalStates; ++s)
        prevViterbi[static_cast<size_t>(s)] = obsLogProb[0][static_cast<size_t>(s)];

    for (int f = 1; f < numFrames; ++f)
    {
        if (cancelFlag != nullptr && (f % 128 == 0) && cancelFlag->load(std::memory_order_relaxed))
            return {};

        // Find best voiced state in previous frame for rare large-jump transitions
        double bestPrevVoiced = -1.0e9;
        int bestPrevVoicedIdx = kUnvoicedState;
        for (int s = 0; s < kNumPitchStates; ++s)
        {
            if (prevViterbi[static_cast<size_t>(s)] > bestPrevVoiced)
            {
                bestPrevVoiced = prevViterbi[static_cast<size_t>(s)];
                bestPrevVoicedIdx = s;
            }
        }

        // Unvoiced target state
        {
            double bestScore = prevViterbi[kUnvoicedState] - 0.05;
            int bestFrom = kUnvoicedState;
            if (bestPrevVoiced - 3.2 > bestScore)
            {
                bestScore = bestPrevVoiced - 3.2;
                bestFrom = bestPrevVoicedIdx;
            }
            currViterbi[kUnvoicedState] = bestScore + obsLogProb[static_cast<size_t>(f)][kUnvoicedState];
            backPtr[static_cast<size_t>(f) * kTotalStates + kUnvoicedState] = bestFrom;
        }

        // Voiced target states
        for (int s = 0; s < kNumPitchStates; ++s)
        {
            // Stay or glide within ±4 half-semitones (±2 semitones per 11.6 ms hop)
            double bestScore = bestPrevVoiced - 6.8;
            int bestFrom = bestPrevVoicedIdx;

            const int lo = std::max(0, s - 4);
            const int hi = std::min(kNumPitchStates - 1, s + 4);
            for (int ps = lo; ps <= hi; ++ps)
            {
                const int diffStates = std::abs(s - ps);
                const double trans = (diffStates == 0) ? -0.02 : (-0.35 * diffStates);
                const double cand = prevViterbi[static_cast<size_t>(ps)] + trans;
                if (cand > bestScore)
                {
                    bestScore = cand;
                    bestFrom = ps;
                }
            }

            // Transition from unvoiced
            const double fromUnvoiced = prevViterbi[kUnvoicedState] - 2.6;
            if (fromUnvoiced > bestScore)
            {
                bestScore = fromUnvoiced;
                bestFrom = kUnvoicedState;
            }

            currViterbi[static_cast<size_t>(s)] = bestScore + obsLogProb[static_cast<size_t>(f)][static_cast<size_t>(s)];
            backPtr[static_cast<size_t>(f) * kTotalStates + static_cast<size_t>(s)] = bestFrom;
        }

        std::swap(prevViterbi, currViterbi);
    }

    std::vector<int> path(static_cast<size_t>(numFrames), kUnvoicedState);
    int bestLast = kUnvoicedState;
    double bestLastScore = prevViterbi[kUnvoicedState];
    for (int s = 0; s < kTotalStates; ++s)
    {
        if (prevViterbi[static_cast<size_t>(s)] > bestLastScore)
        {
            bestLastScore = prevViterbi[static_cast<size_t>(s)];
            bestLast = s;
        }
    }

    path[static_cast<size_t>(numFrames - 1)] = bestLast;
    for (int f = numFrames - 1; f >= 1; --f)
        path[static_cast<size_t>(f - 1)] = backPtr[static_cast<size_t>(f) * kTotalStates + static_cast<size_t>(path[static_cast<size_t>(f)])];

    // Build fractional MIDI pitch curve
    result.frameMidiPitch.assign(static_cast<size_t>(numFrames), -1.0f);
    for (int f = 0; f < numFrames; ++f)
    {
        const int st = path[static_cast<size_t>(f)];
        if (st == kUnvoicedState)
            continue;
        double exact = stateExactMidi[static_cast<size_t>(f)][static_cast<size_t>(st)];
        if (exact < 0.0)
            exact = static_cast<double>(kMinMidi) + static_cast<double>(st) / kBinsPerSemi;
        result.frameMidiPitch[static_cast<size_t>(f)] = static_cast<float>(exact);
    }

    // Segment into BassNotes while keeping smooth 808 slides intact
    const double hopSec = static_cast<double>(kHopSize) / sampleRate;
    const int minFrames = std::max(2, static_cast<int>(std::round((minNoteLengthMs / 1000.0) / hopSec)));

    int runStart = -1;
    float localMinRms = 0.0f;

    auto flushRun = [&](int startF, int endF) {
        if (startF < 0 || endF - startF < minFrames)
            return;

        // Compute smoothed per-frame pitch trajectory across note run
        std::vector<float> smoothPitches;
        smoothPitches.reserve(static_cast<size_t>(endF - startF));
        float minP = 999.0f;
        float maxP = -999.0f;
        for (int k = startF; k < endF; ++k)
        {
            float sum = 0.0f;
            int cnt = 0;
            for (int d = -1; d <= 1; ++d)
            {
                const int idx = std::clamp(k + d, startF, endF - 1);
                if (result.frameMidiPitch[static_cast<size_t>(idx)] > 0.0f)
                {
                    sum += result.frameMidiPitch[static_cast<size_t>(idx)];
                    ++cnt;
                }
            }
            if (cnt > 0)
            {
                const float sm = sum / static_cast<float>(cnt);
                smoothPitches.push_back(sm);
                if (k >= startF + 2)
                {
                    minP = std::min(minP, sm);
                    maxP = std::max(maxP, sm);
                }
            }
        }
        if (smoothPitches.empty())
            return;

        const bool isTrueSlide = (maxP > minP) && ((maxP - minP) >= 1.15f) && (endF - startF >= 6);

        int baseMidi = kMinMidi;
        if (isTrueSlide)
        {
            // Initial anchor pitch for 808 slide: skip first 2 frames if kick transient sweeps down >1.2 semitones
            int anchorStart = startF;
            if (endF - startF >= 6 && result.frameMidiPitch[static_cast<size_t>(startF)] > 0.0f
                && result.frameMidiPitch[static_cast<size_t>(startF + 2)] > 0.0f
                && (result.frameMidiPitch[static_cast<size_t>(startF)] - result.frameMidiPitch[static_cast<size_t>(startF + 2)]) > 1.2f)
            {
                anchorStart = startF + 2;
            }
            const int anchorEnd = std::min(endF, anchorStart + 5);
            std::vector<float> initPitches;
            for (int k = anchorStart; k < anchorEnd; ++k)
            {
                if (result.frameMidiPitch[static_cast<size_t>(k)] > 0.0f)
                    initPitches.push_back(result.frameMidiPitch[static_cast<size_t>(k)]);
            }
            if (initPitches.empty())
                return;
            std::sort(initPitches.begin(), initPitches.end());
            baseMidi = std::clamp(static_cast<int>(std::round(initPitches[initPitches.size() / 2])), kMinMidi, kMaxMidi);
        }
        else
        {
            // Non-sliding bass note: use whole-body median (skip first 2 transient frames if long enough)
            const int bodyStart = (endF - startF >= 8) ? (startF + 2) : startF;
            std::vector<float> bodyPitches;
            for (int k = bodyStart; k < endF; ++k)
            {
                if (result.frameMidiPitch[static_cast<size_t>(k)] > 0.0f)
                    bodyPitches.push_back(result.frameMidiPitch[static_cast<size_t>(k)]);
            }
            if (bodyPitches.empty())
                bodyPitches = smoothPitches;
            std::sort(bodyPitches.begin(), bodyPitches.end());
            baseMidi = std::clamp(static_cast<int>(std::round(bodyPitches[bodyPitches.size() / 2])), kMinMidi, kMaxMidi);
        }

        float sumRms = 0.0f;
        for (int k = startF; k < endF; ++k)
            sumRms += frameRms[static_cast<size_t>(k)];
        const float avgRms = sumRms / static_cast<float>(endF - startF);

        BassNote note;
        note.startTime = static_cast<double>(startF) * hopSec;
        note.endTime = static_cast<double>(endF) * hopSec;
        note.midiPitch = baseMidi;
        note.velocity = std::clamp(0.35f + 0.65f * (avgRms / std::max(1.0e-5f, peakRms)), 0.15f, 1.0f);

        if (isTrueSlide)
        {
            float maxBend = 0.0f;
            for (int k = startF; k < endF; ++k)
            {
                float sum = 0.0f;
                int cnt = 0;
                for (int d = -1; d <= 1; ++d)
                {
                    const int idx = std::clamp(k + d, startF, endF - 1);
                    if (result.frameMidiPitch[static_cast<size_t>(idx)] > 0.0f)
                    {
                        sum += result.frameMidiPitch[static_cast<size_t>(idx)];
                        ++cnt;
                    }
                }
                if (cnt > 0)
                {
                    const float bend = (sum / static_cast<float>(cnt)) - static_cast<float>(baseMidi);
                    maxBend = std::max(maxBend, std::abs(bend));
                    if ((k - startF) % 2 == 0 || k == endF - 1)
                        note.pitchBends.emplace_back(static_cast<double>(k - startF) * hopSec, bend);
                }
            }
            note.hasSlide = (maxBend >= 0.65f);
            if (!note.hasSlide)
                note.pitchBends.clear();
        }

        result.notes.push_back(std::move(note));
    };

    for (int f = 0; f < numFrames; ++f)
    {
        const float pitch = result.frameMidiPitch[static_cast<size_t>(f)];
        const float rms = frameRms[static_cast<size_t>(f)];

        if (pitch < 0.0f)
        {
            if (runStart >= 0)
            {
                flushRun(runStart, f);
                runStart = -1;
            }
            continue;
        }

        if (runStart < 0)
        {
            runStart = f;
            localMinRms = rms;
            continue;
        }

        if (rms < localMinRms)
            localMinRms = rms;

        const float prevPitch = result.frameMidiPitch[static_cast<size_t>(f - 1)];
        const bool sharpPitchJump = (prevPitch > 0.0f) && (std::abs(pitch - prevPitch) > 1.35f);
        const bool reAttack = (f - runStart >= std::max(minFrames, 12))
                              && (rms > localMinRms * 1.55f)
                              && (rms > peakRms * 0.14f);

        if (sharpPitchJump || reAttack)
        {
            flushRun(runStart, f);
            runStart = f;
            localMinRms = rms;
        }
    }

    if (runStart >= 0)
        flushRun(runStart, numFrames);

    return result;
}

} // namespace chordlens
