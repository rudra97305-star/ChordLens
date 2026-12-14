// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#include "TempoKeyAnalyzer.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace chordlens
{

namespace
{

// Krumhansl-Kessler cognitive key profiles (C=0 .. B=11)
constexpr std::array<double, 12> kMajorProfile = {
    6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88
};

constexpr std::array<double, 12> kMinorProfile = {
    6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17
};

double pearsonCorrelation(const std::array<double, 12>& a, const std::array<double, 12>& b)
{
    double meanA = 0.0, meanB = 0.0;
    for (int i = 0; i < 12; ++i)
    {
        meanA += a[static_cast<size_t>(i)];
        meanB += b[static_cast<size_t>(i)];
    }
    meanA /= 12.0;
    meanB /= 12.0;

    double num = 0.0, denA = 0.0, denB = 0.0;
    for (int i = 0; i < 12; ++i)
    {
        const double da = a[static_cast<size_t>(i)] - meanA;
        const double db = b[static_cast<size_t>(i)] - meanB;
        num += da * db;
        denA += da * da;
        denB += db * db;
    }

    const double den = std::sqrt(denA * denB);
    return (den > 1.0e-12) ? (num / den) : 0.0;
}

} // namespace

KeyEstimate TempoKeyAnalyzer::detectKey(const CqtChromaResult& cqt)
{
    KeyEstimate best;
    if (cqt.numFrames <= 0 || cqt.chromaFrames.size() < static_cast<size_t>(cqt.numFrames) * 12u)
        return best;

    std::array<double, 12> avgChroma {};
    double totalWeight = 0.0;

    for (int f = 0; f < cqt.numFrames; ++f)
    {
        const float energy = (f < static_cast<int>(cqt.frameEnergy.size())) ? cqt.frameEnergy[static_cast<size_t>(f)] : 1.0f;
        const double w = static_cast<double>(energy);
        if (w < 1.0e-5)
            continue;

        const float* row = cqt.chromaFrames.data() + static_cast<size_t>(f) * 12u;
        for (int pc = 0; pc < 12; ++pc)
            avgChroma[static_cast<size_t>(pc)] += w * static_cast<double>(row[pc]);
        totalWeight += w;
    }

    if (totalWeight <= 1.0e-9)
        return best;

    for (double& v : avgChroma)
        v /= totalWeight;

    double bestCorr = -2.0;
    for (int root = 0; root < 12; ++root)
    {
        std::array<double, 12> rotated {};
        for (int i = 0; i < 12; ++i)
            rotated[static_cast<size_t>(i)] = avgChroma[static_cast<size_t>((root + i) % 12)];

        const double majCorr = pearsonCorrelation(rotated, kMajorProfile);
        if (majCorr > bestCorr)
        {
            bestCorr = majCorr;
            best.rootPitchClass = root;
            best.isMinor = false;
            best.correlation = static_cast<float>(majCorr);
        }

        const double minCorr = pearsonCorrelation(rotated, kMinorProfile);
        if (minCorr > bestCorr)
        {
            bestCorr = minCorr;
            best.rootPitchClass = root;
            best.isMinor = true;
            best.correlation = static_cast<float>(minCorr);
        }
    }

    return best;
}

std::vector<double> TempoKeyAnalyzer::buildBeatGrid(double bpm, double firstBeatTime, double durationSeconds)
{
    std::vector<double> beats;
    if (bpm <= 10.0 || durationSeconds <= 0.0)
        return beats;

    const double spb = 60.0 / bpm;
    double t = firstBeatTime;
    while (t - spb >= 0.0)
        t -= spb;
    while (t < 0.0)
        t += spb;

    for (; t <= durationSeconds + 1.0e-6; t += spb)
        beats.push_back(t);

    return beats;
}

TempoEstimate TempoKeyAnalyzer::detectTempo(const float* monoSamples,
                                            size_t numSamples,
                                            double sampleRate,
                                            const std::atomic<bool>* cancelFlag)
{
    TempoEstimate result;
    result.bpm = 120.0;
    const double duration = (sampleRate > 0.0) ? static_cast<double>(numSamples) / sampleRate : 0.0;

    if (monoSamples == nullptr || numSamples == 0 || sampleRate <= 0.0 || duration < 1.2)
    {
        result.beatTimes = buildBeatGrid(result.bpm, 0.0, duration);
        return result;
    }

    constexpr int kFftOrder = 10;
    constexpr int kFftSize = 1 << kFftOrder; // 1024
    constexpr int kHopSize = 256;            // ~11.61 ms at 22050 Hz
    const double frameRate = sampleRate / static_cast<double>(kHopSize);
    const int numFrames = std::max(1, static_cast<int>((numSamples - kFftSize) / kHopSize) + 1);

    if (numFrames < 16)
    {
        result.beatTimes = buildBeatGrid(result.bpm, 0.0, duration);
        return result;
    }

    juce::dsp::FFT fft(kFftOrder);
    std::vector<float> hann(kFftSize);
    const double twoPi = 2.0 * juce::MathConstants<double>::pi;
    for (int i = 0; i < kFftSize; ++i)
        hann[static_cast<size_t>(i)] = static_cast<float>(0.5 * (1.0 - std::cos(twoPi * i / (kFftSize - 1))));

    const int numBins = kFftSize / 2;
    std::vector<float> fftBuf(kFftSize * 2, 0.0f);
    std::vector<float> logSpec(static_cast<size_t>(numFrames) * static_cast<size_t>(numBins), 0.0f);

    for (int f = 0; f < numFrames; ++f)
    {
        if (cancelFlag != nullptr && (f % 64 == 0) && cancelFlag->load(std::memory_order_relaxed))
            return result;

        const size_t offset = static_cast<size_t>(f) * kHopSize;
        std::fill(fftBuf.begin(), fftBuf.end(), 0.0f);
        for (int i = 0; i < kFftSize; ++i)
            fftBuf[static_cast<size_t>(i)] = monoSamples[offset + static_cast<size_t>(i)] * hann[static_cast<size_t>(i)];

        fft.performRealOnlyForwardTransform(fftBuf.data(), true);

        float* row = logSpec.data() + static_cast<size_t>(f) * static_cast<size_t>(numBins);
        for (int b = 0; b < numBins; ++b)
        {
            const float re = fftBuf[static_cast<size_t>(b * 2)];
            const float im = fftBuf[static_cast<size_t>(b * 2 + 1)];
            row[b] = std::log1p(10.0f * std::hypot(re, im));
        }
    }

    // SuperFlux onset strength with mu=3 lag and +-1 bin local max suppression
    constexpr int kLag = 3;
    std::vector<double> rawFlux(static_cast<size_t>(numFrames), 0.0);
    for (int f = kLag; f < numFrames; ++f)
    {
        const float* curr = logSpec.data() + static_cast<size_t>(f) * static_cast<size_t>(numBins);
        const float* prev = logSpec.data() + static_cast<size_t>(f - kLag) * static_cast<size_t>(numBins);
        double flux = 0.0;
        for (int b = 1; b < numBins - 1; ++b)
        {
            const float ref = std::max({prev[b - 1], prev[b], prev[b + 1]});
            const float diff = curr[b] - ref;
            if (diff > 0.0f)
                flux += static_cast<double>(diff);
        }
        rawFlux[static_cast<size_t>(f)] = flux;
    }

    // Adaptive mean subtraction & normalization
    std::vector<double> oss(static_cast<size_t>(numFrames), 0.0);
    constexpr int kSmoothHalf = 10;
    double meanOss = 0.0;
    for (int f = 0; f < numFrames; ++f)
    {
        const int a = std::max(0, f - kSmoothHalf);
        const int b = std::min(numFrames - 1, f + kSmoothHalf);
        double localSum = 0.0;
        for (int j = a; j <= b; ++j)
            localSum += rawFlux[static_cast<size_t>(j)];
        const double localMean = localSum / static_cast<double>(b - a + 1);
        oss[static_cast<size_t>(f)] = std::max(0.0, rawFlux[static_cast<size_t>(f)] - localMean);
        meanOss += oss[static_cast<size_t>(f)];
    }
    meanOss /= static_cast<double>(numFrames);

    double stdOss = 0.0;
    for (double v : oss)
        stdOss += (v - meanOss) * (v - meanOss);
    stdOss = std::sqrt(stdOss / static_cast<double>(numFrames));
    if (stdOss > 1.0e-9)
    {
        for (double& v : oss)
            v /= stdOss;
    }

    // Tempo estimation via weighted autocorrelation over 60..190 BPM
    const int minLag = std::max(4, static_cast<int>(std::floor(frameRate * 60.0 / 190.0)));
    const int maxLag = std::min(numFrames / 2, static_cast<int>(std::ceil(frameRate * 60.0 / 55.0)));

    if (maxLag <= minLag + 2)
    {
        result.beatTimes = buildBeatGrid(result.bpm, 0.0, duration);
        return result;
    }

    std::vector<double> acf(static_cast<size_t>(maxLag * 2 + 2), 0.0);
    for (int lag = minLag; lag <= std::min(numFrames - 1, maxLag * 2); ++lag)
    {
        double sum = 0.0;
        const int count = numFrames - lag;
        for (int i = 0; i < count; ++i)
            sum += oss[static_cast<size_t>(i)] * oss[static_cast<size_t>(i + lag)];
        acf[static_cast<size_t>(lag)] = sum / static_cast<double>(count);
    }

    int bestLag = minLag;
    double bestScore = -1.0;
    double totalScore = 0.0;
    constexpr double kPriorBpm = 120.0;
    constexpr double kSigmaOct = 0.75;

    for (int lag = minLag; lag <= maxLag; ++lag)
    {
        const double bpm = 60.0 * frameRate / static_cast<double>(lag);
        const double logDist = std::log2(bpm / kPriorBpm);
        const double prior = std::exp(-0.5 * (logDist * logDist) / (kSigmaOct * kSigmaOct));

        double comb = acf[static_cast<size_t>(lag)];
        if (lag * 2 < static_cast<int>(acf.size()))
            comb += 0.45 * acf[static_cast<size_t>(lag * 2)];
        if (lag / 2 >= minLag)
            comb += 0.25 * acf[static_cast<size_t>(lag / 2)];

        const double score = comb * prior;
        totalScore += std::max(0.0, score);
        if (score > bestScore)
        {
            bestScore = score;
            bestLag = lag;
        }
    }

    // Parabolic refinement on raw ACF around bestLag
    double refinedLag = static_cast<double>(bestLag);
    if (bestLag > minLag && bestLag < maxLag)
    {
        const double y0 = acf[static_cast<size_t>(bestLag - 1)];
        const double y1 = acf[static_cast<size_t>(bestLag)];
        const double y2 = acf[static_cast<size_t>(bestLag + 1)];
        const double denom = y0 - 2.0 * y1 + y2;
        if (std::abs(denom) > 1.0e-12)
            refinedLag += std::clamp(0.5 * (y0 - y2) / denom, -0.5, 0.5);
    }

    double estimatedBpm = std::clamp(60.0 * frameRate / refinedLag, 55.0, 195.0);

    // Ellis DP beat tracker
    const double targetPeriodFrames = frameRate * 60.0 / estimatedBpm;
    const int minStep = std::max(2, static_cast<int>(std::round(0.5 * targetPeriodFrames)));
    const int maxStep = std::min(numFrames - 1, static_cast<int>(std::round(2.0 * targetPeriodFrames)));

    std::vector<double> dpScore(static_cast<size_t>(numFrames), 0.0);
    std::vector<int> backPtr(static_cast<size_t>(numFrames), -1);
    constexpr double kAlpha = 35.0;

    for (int t = 0; t < numFrames; ++t)
    {
        double bestPrev = oss[static_cast<size_t>(t)];
        int bestIdx = -1;

        const int startTau = minStep;
        const int endTau = std::min(t, maxStep);
        for (int tau = startTau; tau <= endTau; ++tau)
        {
            const double logErr = std::log(static_cast<double>(tau) / targetPeriodFrames);
            const double candidate = oss[static_cast<size_t>(t)] + dpScore[static_cast<size_t>(t - tau)] - kAlpha * logErr * logErr;
            if (candidate > bestPrev)
            {
                bestPrev = candidate;
                bestIdx = t - tau;
            }
        }
        dpScore[static_cast<size_t>(t)] = bestPrev;
        backPtr[static_cast<size_t>(t)] = bestIdx;
    }

    // Backtrack from best ending frame in final beat window
    const int tailStart = std::max(0, numFrames - static_cast<int>(std::ceil(2.0 * targetPeriodFrames)));
    int endFrame = numFrames - 1;
    double maxEndScore = dpScore[static_cast<size_t>(endFrame)];
    for (int t = tailStart; t < numFrames; ++t)
    {
        if (dpScore[static_cast<size_t>(t)] > maxEndScore)
        {
            maxEndScore = dpScore[static_cast<size_t>(t)];
            endFrame = t;
        }
    }

    std::vector<double> trackedBeats;
    for (int cur = endFrame; cur >= 0; cur = backPtr[static_cast<size_t>(cur)])
    {
        trackedBeats.push_back((static_cast<double>(cur) * kHopSize + kFftSize * 0.5) / sampleRate);
        if (backPtr[static_cast<size_t>(cur)] < 0)
            break;
    }
    std::reverse(trackedBeats.begin(), trackedBeats.end());

    // Refine BPM from median inter-beat interval if we have enough tracked beats
    if (trackedBeats.size() >= 4)
    {
        std::vector<double> ibis;
        ibis.reserve(trackedBeats.size() - 1);
        for (size_t i = 1; i < trackedBeats.size(); ++i)
        {
            const double dt = trackedBeats[i] - trackedBeats[i - 1];
            if (dt > 0.25 && dt < 1.3)
                ibis.push_back(dt);
        }
        if (ibis.size() >= 3)
        {
            std::sort(ibis.begin(), ibis.end());
            const double medIbi = ibis[ibis.size() / 2];
            const double ibiBpm = 60.0 / medIbi;
            // Only refine within ±8% of ACF tempo so DP doesn't jump octaves
            if (std::abs(ibiBpm - estimatedBpm) / estimatedBpm < 0.08)
                estimatedBpm = 0.5 * estimatedBpm + 0.5 * ibiBpm;
        }
    }

    // Round to 0.1 BPM for clean display (like "80.7 BPM" in reference UI)
    result.bpm = std::round(estimatedBpm * 10.0) / 10.0;
    result.confidence = (totalScore > 1.0e-9) ? static_cast<float>(std::clamp(bestScore / (totalScore * 0.15), 0.0, 1.0)) : 0.0f;
    result.firstDownbeatTime = trackedBeats.empty() ? 0.0 : trackedBeats.front();
    result.beatTimes = trackedBeats.size() >= 4 ? trackedBeats : buildBeatGrid(result.bpm, result.firstDownbeatTime, duration);
    return result;
}

} // namespace chordlens
