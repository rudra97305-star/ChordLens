// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#include "CqtChroma.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>
#include <complex>
#include <mutex>

namespace chordlens
{

namespace
{

struct SparseKernelBin
{
    struct Entry
    {
        int fftBin;
        float real;
        float imag;
    };
    std::vector<Entry> entries;
};

const std::vector<SparseKernelBin>& getCqtKernel(double sampleRate)
{
    static double cachedSr = 0.0;
    static std::mutex kernelMutex;
    static std::vector<SparseKernelBin> kernel;

    std::lock_guard<std::mutex> lock(kernelMutex);
    if (!kernel.empty() && std::abs(cachedSr - sampleRate) < 1e-3)
        return kernel;

    cachedSr = sampleRate;
    kernel.clear();
    kernel.resize(CqtChroma::kTotalBins);

    const double q = 1.0 / (std::pow(2.0, 1.0 / CqtChroma::kBinsPerOctave) - 1.0);
    const double twoPi = 2.0 * juce::MathConstants<double>::pi;

    juce::dsp::FFT fft(CqtChroma::kFftOrder);
    std::vector<float> timeDomain(static_cast<size_t>(CqtChroma::kFftSize * 2), 0.0f);
    std::vector<float> freqDomain(static_cast<size_t>(CqtChroma::kFftSize * 2), 0.0f);

    for (int k = 0; k < CqtChroma::kTotalBins; ++k)
    {
        const double fk = static_cast<double>(CqtChroma::kMinFreqHz)
                          * std::pow(2.0, static_cast<double>(k) / CqtChroma::kBinsPerOctave);
        int nk = static_cast<int>(std::ceil(q * sampleRate / fk));
        if (nk > CqtChroma::kFftSize)
            nk = CqtChroma::kFftSize;
        if (nk < 16)
            nk = 16;

        std::fill(timeDomain.begin(), timeDomain.end(), 0.0f);
        std::fill(freqDomain.begin(), freqDomain.end(), 0.0f);
        const int start = (CqtChroma::kFftSize - nk) / 2;
        const double norm = 1.0 / static_cast<double>(nk);

        for (int n = 0; n < nk; ++n)
        {
            // Hann window; +phase aligns with forward DFT e^{-j 2 pi b n / N} at positive bin b = fk * N / fs
            const double w = 0.5 * (1.0 - std::cos(twoPi * static_cast<double>(n) / static_cast<double>(nk - 1)));
            const double phase = twoPi * fk * static_cast<double>(n) / sampleRate;
            const int idx = start + n;
            timeDomain[static_cast<size_t>(idx * 2)] = static_cast<float>(w * norm * std::cos(phase));
            timeDomain[static_cast<size_t>(idx * 2 + 1)] = static_cast<float>(w * norm * std::sin(phase));
        }

        // Complex FFT MUST be out-of-place in JUCE dsp::FFT
        fft.perform(reinterpret_cast<const juce::dsp::Complex<float>*>(timeDomain.data()),
                    reinterpret_cast<juce::dsp::Complex<float>*>(freqDomain.data()),
                    false);

        const int halfBins = CqtChroma::kFftSize / 2;
        double maxMag = 0.0;
        for (int b = 0; b < halfBins; ++b)
        {
            const float re = freqDomain[static_cast<size_t>(b * 2)];
            const float im = freqDomain[static_cast<size_t>(b * 2 + 1)];
            const double mag = std::hypot(re, im);
            if (mag > maxMag)
                maxMag = mag;
        }

        const double thresh = maxMag * 0.005;
        auto& sparse = kernel[static_cast<size_t>(k)].entries;
        for (int b = 0; b < halfBins; ++b)
        {
            const float re = freqDomain[static_cast<size_t>(b * 2)];
            const float im = freqDomain[static_cast<size_t>(b * 2 + 1)];
            const double mag = std::hypot(re, im);
            if (mag >= thresh)
            {
                const float invN = 1.0f / static_cast<float>(CqtChroma::kFftSize);
                sparse.push_back({b, re * invN, -im * invN});
            }
        }
    }

    return kernel;
}

} // namespace

CqtChromaResult CqtChroma::compute(const float* monoSamples,
                                   size_t numSamples,
                                   double sampleRate,
                                   const std::atomic<bool>* cancelFlag)
{
    CqtChromaResult out;
    out.numBins = kTotalBins;
    out.frameRate = sampleRate / static_cast<double>(kHopSize);

    if (monoSamples == nullptr || numSamples == 0 || sampleRate <= 0.0)
        return out;

    const auto& kernel = getCqtKernel(sampleRate);

    const int numFrames = std::max(1, static_cast<int>((numSamples + kHopSize - 1) / kHopSize));
    out.numFrames = numFrames;
    out.chromaFrames.assign(static_cast<size_t>(numFrames) * 12u, 0.0f);
    out.frameEnergy.assign(static_cast<size_t>(numFrames), 0.0f);

    juce::dsp::FFT fft(kFftOrder);
    std::vector<float> fftBuffer(static_cast<size_t>(kFftSize * 2), 0.0f);
    std::vector<float> rawCqt(static_cast<size_t>(numFrames) * kTotalBins, 0.0f);
    std::array<float, 3> tuningFold {};
    std::array<float, 37> medScratch {};

    const int halfFft = kFftSize / 2;

    // Pass 1: Compute log-CQT spectrogram and accumulate global sub-bin tuning profile
    for (int f = 0; f < numFrames; ++f)
    {
        if (cancelFlag != nullptr && (f % 32 == 0) && cancelFlag->load(std::memory_order_relaxed))
            return {};

        const int center = f * kHopSize;
        const int start = center - halfFft;

        std::fill(fftBuffer.begin(), fftBuffer.end(), 0.0f);
        double frameSumSq = 0.0;

        for (int i = 0; i < kFftSize; ++i)
        {
            const int sampleIdx = start + i;
            if (sampleIdx >= 0 && static_cast<size_t>(sampleIdx) < numSamples)
            {
                const float s = monoSamples[sampleIdx];
                fftBuffer[static_cast<size_t>(i)] = s;
                if (std::abs(i - halfFft) < kHopSize)
                    frameSumSq += static_cast<double>(s) * static_cast<double>(s);
            }
        }

        const float energy = static_cast<float>(std::sqrt(frameSumSq / static_cast<double>(kHopSize * 2)));
        out.frameEnergy[static_cast<size_t>(f)] = energy;

        fft.performRealOnlyForwardTransform(fftBuffer.data(), true);

        float* cqtRow = rawCqt.data() + static_cast<size_t>(f) * kTotalBins;
        for (int k = 0; k < kTotalBins; ++k)
        {
            float sumRe = 0.0f;
            float sumIm = 0.0f;
            for (const auto& e : kernel[static_cast<size_t>(k)].entries)
            {
                const float xRe = fftBuffer[static_cast<size_t>(e.fftBin * 2)];
                const float xIm = fftBuffer[static_cast<size_t>(e.fftBin * 2 + 1)];
                sumRe += xRe * e.real - xIm * e.imag;
                sumIm += xRe * e.imag + xIm * e.real;
            }
            const float mag = std::sqrt(sumRe * sumRe + sumIm * sumIm);
            cqtRow[k] = std::log1p(15.0f * mag);

            // Fold sub-semitone bins (mod 3: 0=center, 1=+33c, 2=-33c) weighted by energy
            if (energy > 1.0e-4f)
                tuningFold[static_cast<size_t>(k % 3)] += cqtRow[k];
        }
    }

    // Estimate microtonal tuning offset in cents via circular vector mean over 3 sub-bins
    {
        const double twoPi = 2.0 * juce::MathConstants<double>::pi;
        const double c0 = static_cast<double>(tuningFold[0]);
        const double c1 = static_cast<double>(tuningFold[1]); // +1/3 semitone
        const double c2 = static_cast<double>(tuningFold[2]); // -1/3 semitone
        const double vx = c0 + c1 * std::cos(twoPi / 3.0) + c2 * std::cos(-twoPi / 3.0);
        const double vy = c1 * std::sin(twoPi / 3.0) + c2 * std::sin(-twoPi / 3.0);
        if (std::hypot(vx, vy) > 1.0e-6)
        {
            const double angle = std::atan2(vy, vx); // -pi..pi maps to -50..+50 cents
            out.estimatedTuningCents = static_cast<float>(angle * (50.0 / juce::MathConstants<double>::pi));
        }
    }

    const int tuningBinShift = static_cast<int>(std::round(out.estimatedTuningCents / 33.3333f));

    // Pass 2: Local spectral whitening (suppresses broadband drum/cymbal noise) + tuning-aligned chroma folding
    for (int f = 0; f < numFrames; ++f)
    {
        const float* cqtRow = rawCqt.data() + static_cast<size_t>(f) * kTotalBins;
        std::array<float, kTotalBins> whitened {};

        for (int k = 0; k < kTotalBins; ++k)
        {
            const int lo = std::max(0, k - 18);
            const int hi = std::min(kTotalBins - 1, k + 18);
            int cnt = 0;
            for (int j = lo; j <= hi; ++j)
                medScratch[static_cast<size_t>(cnt++)] = cqtRow[j];
            std::nth_element(medScratch.begin(), medScratch.begin() + cnt / 2, medScratch.begin() + cnt);
            const float localMed = medScratch[static_cast<size_t>(cnt / 2)];
            whitened[static_cast<size_t>(k)] = std::max(0.0f, cqtRow[k] - 0.62f * localMed);
        }

        float* chromaRow = out.chromaFrames.data() + static_cast<size_t>(f) * 12u;
        for (int oct = 0; oct < kNumOctaves; ++oct)
        {
            const float octWeight = (oct == 0) ? 0.85f : (oct <= 3 ? 1.0f : 0.72f);
            for (int pc = 0; pc < 12; ++pc)
            {
                const int centerBin = std::clamp(oct * kBinsPerOctave + pc * 3 + tuningBinShift, 0, kTotalBins - 1);
                float val = whitened[static_cast<size_t>(centerBin)];
                if (centerBin > 0)
                    val += 0.25f * whitened[static_cast<size_t>(centerBin - 1)];
                if (centerBin + 1 < kTotalBins)
                    val += 0.25f * whitened[static_cast<size_t>(centerBin + 1)];
                chromaRow[pc] += octWeight * val;
            }
        }

        float normSq = 0.0f;
        for (int pc = 0; pc < 12; ++pc)
            normSq += chromaRow[pc] * chromaRow[pc];
        if (normSq > 1.0e-8f)
        {
            const float invNorm = 1.0f / std::sqrt(normSq);
            for (int pc = 0; pc < 12; ++pc)
                chromaRow[pc] *= invNorm;
        }
    }

    return out;
}

} // namespace chordlens
