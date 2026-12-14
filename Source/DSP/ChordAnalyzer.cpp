// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#include "ChordAnalyzer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace chordlens
{

namespace
{

constexpr int kNumRoots = 12;
constexpr int kNumChordStates = kNumRoots * kNumChordQualities + 1; // 108 chord states + 1 NoChord
constexpr int kNoChordState = kNumRoots * kNumChordQualities;

std::array<float, 12> buildTemplate(ChordQuality q, int root)
{
    std::array<float, 12> t {};
    t.fill(-0.15f); // mild penalty for non-chord tones to disambiguate triads vs 7ths

    auto setTone = [&](int interval, float weight) {
        t[static_cast<size_t>((root + interval) % 12)] = weight;
    };

    setTone(0, 1.00f);
    switch (q)
    {
        case ChordQuality::Major:
            setTone(4, 0.88f);
            setTone(7, 0.85f);
            break;
        case ChordQuality::Minor:
            setTone(3, 0.88f);
            setTone(7, 0.85f);
            break;
        case ChordQuality::Dominant7:
            setTone(4, 0.85f);
            setTone(7, 0.78f);
            setTone(10, 0.76f);
            break;
        case ChordQuality::Major7:
            setTone(4, 0.85f);
            setTone(7, 0.78f);
            setTone(11, 0.76f);
            break;
        case ChordQuality::Minor7:
            setTone(3, 0.85f);
            setTone(7, 0.78f);
            setTone(10, 0.76f);
            break;
        case ChordQuality::Sus2:
            setTone(2, 0.84f);
            setTone(7, 0.84f);
            break;
        case ChordQuality::Sus4:
            setTone(5, 0.84f);
            setTone(7, 0.84f);
            break;
        case ChordQuality::Dim:
            setTone(3, 0.86f);
            setTone(6, 0.86f);
            break;
        case ChordQuality::Aug:
            setTone(4, 0.86f);
            setTone(8, 0.86f);
            break;
        case ChordQuality::NoChord:
            t.fill(0.0f);
            break;
    }

    // Normalize positive energy to unit L2 norm while preserving slight negative contrast
    double posSq = 0.0;
    for (float v : t)
    {
        if (v > 0.0f)
            posSq += static_cast<double>(v) * static_cast<double>(v);
    }
    const float invNorm = (posSq > 1.0e-8) ? (1.0f / static_cast<float>(std::sqrt(posSq))) : 1.0f;
    for (float& v : t)
        v *= invNorm;

    return t;
}

bool isDiatonicChord(int root, ChordQuality q, const KeyEstimate& key)
{
    const int deg = ((root - key.rootPitchClass) % 12 + 12) % 12;
    if (!key.isMinor)
    {
        // Major key: I, ii, iii, IV, V(7), vi, vii°
        if (deg == 0) return q == ChordQuality::Major || q == ChordQuality::Major7 || q == ChordQuality::Sus2 || q == ChordQuality::Sus4;
        if (deg == 2) return q == ChordQuality::Minor || q == ChordQuality::Minor7 || q == ChordQuality::Sus2 || q == ChordQuality::Sus4;
        if (deg == 4) return q == ChordQuality::Minor || q == ChordQuality::Minor7;
        if (deg == 5) return q == ChordQuality::Major || q == ChordQuality::Major7 || q == ChordQuality::Sus2;
        if (deg == 7) return q == ChordQuality::Major || q == ChordQuality::Dominant7 || q == ChordQuality::Sus4;
        if (deg == 9) return q == ChordQuality::Minor || q == ChordQuality::Minor7;
        if (deg == 11) return q == ChordQuality::Dim;
        return false;
    }
    else
    {
        // Minor key (natural + harmonic V/V7): i, ii°, III, iv, v/V7, VI, VII
        if (deg == 0) return q == ChordQuality::Minor || q == ChordQuality::Minor7 || q == ChordQuality::Sus2 || q == ChordQuality::Sus4;
        if (deg == 2) return q == ChordQuality::Dim || q == ChordQuality::Minor7;
        if (deg == 3) return q == ChordQuality::Major || q == ChordQuality::Major7;
        if (deg == 5) return q == ChordQuality::Minor || q == ChordQuality::Minor7;
        if (deg == 7) return q == ChordQuality::Minor || q == ChordQuality::Minor7 || q == ChordQuality::Major || q == ChordQuality::Dominant7;
        if (deg == 8) return q == ChordQuality::Major || q == ChordQuality::Major7;
        if (deg == 10) return q == ChordQuality::Major || q == ChordQuality::Dominant7;
        return false;
    }
}

float qualityComplexityPenalty(ChordQuality q)
{
    // Slight parsimony prior so clean triads win over 7ths/altered unless 7th tone is clearly present
    switch (q)
    {
        case ChordQuality::Major:
        case ChordQuality::Minor:
            return 0.0f;
        case ChordQuality::Dominant7:
        case ChordQuality::Major7:
        case ChordQuality::Minor7:
            return -0.055f;
        case ChordQuality::Sus2:
        case ChordQuality::Sus4:
            return -0.065f;
        case ChordQuality::Dim:
        case ChordQuality::Aug:
            return -0.085f;
        case ChordQuality::NoChord:
            return 0.0f;
    }
    return 0.0f;
}

} // namespace

std::vector<ChordEvent> ChordAnalyzer::analyze(const CqtChromaResult& cqt,
                                               const BassAnalysisResult& bass,
                                               const TempoEstimate& tempo,
                                               const KeyEstimate& key,
                                               const std::atomic<bool>* cancelFlag)
{
    std::vector<ChordEvent> chords;
    if (cqt.numFrames <= 0 || cqt.frameRate <= 0.0)
        return chords;

    const double totalDuration = static_cast<double>(cqt.numFrames) / cqt.frameRate;

    // Build segmentation grid: half-beat intervals from beat grid, or uniform ~0.22s segments
    std::vector<double> boundaries;
    if (tempo.beatTimes.size() >= 2)
    {
        boundaries.push_back(0.0);
        for (size_t i = 0; i < tempo.beatTimes.size(); ++i)
        {
            const double t = tempo.beatTimes[i];
            if (t > boundaries.back() + 0.05)
                boundaries.push_back(t);
            if (i + 1 < tempo.beatTimes.size())
            {
                const double mid = 0.5 * (t + tempo.beatTimes[i + 1]);
                if (mid > boundaries.back() + 0.08 && (tempo.beatTimes[i + 1] - t) > 0.35)
                    boundaries.push_back(mid);
            }
        }
        if (totalDuration > boundaries.back() + 0.05)
            boundaries.push_back(totalDuration);
    }
    else
    {
        const double step = 0.25;
        for (double t = 0.0; t < totalDuration; t += step)
            boundaries.push_back(t);
        boundaries.push_back(totalDuration);
    }

    if (boundaries.size() < 2)
        return chords;

    const int numSegs = static_cast<int>(boundaries.size()) - 1;

    // Pool chroma + bass pitch class per segment
    std::vector<std::array<float, 12>> segChroma(static_cast<size_t>(numSegs));
    std::vector<float> segEnergy(static_cast<size_t>(numSegs), 0.0f);
    std::vector<int> segBassPc(static_cast<size_t>(numSegs), -1);

    float maxEnergy = 0.0f;
    for (float e : cqt.frameEnergy)
        maxEnergy = std::max(maxEnergy, e);
    const float silenceEnergyThresh = std::max(1.0e-5f, maxEnergy * 0.03f);

    for (int s = 0; s < numSegs; ++s)
    {
        if (cancelFlag != nullptr && (s % 64 == 0) && cancelFlag->load(std::memory_order_relaxed))
            return {};

        const double t0 = boundaries[static_cast<size_t>(s)];
        const double t1 = boundaries[static_cast<size_t>(s + 1)];

        const int fStart = std::clamp(static_cast<int>(std::floor(t0 * cqt.frameRate)), 0, cqt.numFrames - 1);
        const int fEnd = std::clamp(static_cast<int>(std::ceil(t1 * cqt.frameRate)), fStart + 1, cqt.numFrames);

        std::array<double, 12> sumChroma {};
        double sumE = 0.0;
        for (int f = fStart; f < fEnd; ++f)
        {
            const float e = (f < static_cast<int>(cqt.frameEnergy.size())) ? cqt.frameEnergy[static_cast<size_t>(f)] : 1.0f;
            const float* row = cqt.chromaFrames.data() + static_cast<size_t>(f) * 12u;
            for (int pc = 0; pc < 12; ++pc)
                sumChroma[static_cast<size_t>(pc)] += static_cast<double>(e) * static_cast<double>(row[pc]);
            sumE += static_cast<double>(e);
        }

        segEnergy[static_cast<size_t>(s)] = static_cast<float>(sumE / static_cast<double>(fEnd - fStart));

        // Dominant bass pitch class in this segment (if voiced)
        if (!bass.frameMidiPitch.empty() && bass.frameRate > 0.0)
        {
            const int bStart = std::clamp(static_cast<int>(std::floor(t0 * bass.frameRate)), 0, static_cast<int>(bass.frameMidiPitch.size()) - 1);
            const int bEnd = std::clamp(static_cast<int>(std::ceil(t1 * bass.frameRate)), bStart + 1, static_cast<int>(bass.frameMidiPitch.size()));
            std::array<int, 12> bassHist {};
            int voicedCnt = 0;
            for (int bf = bStart; bf < bEnd; ++bf)
            {
                const float mp = bass.frameMidiPitch[static_cast<size_t>(bf)];
                if (mp > 0.0f)
                {
                    const int pc = ((static_cast<int>(std::round(mp)) % 12) + 12) % 12;
                    bassHist[static_cast<size_t>(pc)]++;
                    ++voicedCnt;
                }
            }
            if (voicedCnt >= std::max(1, (bEnd - bStart) / 3))
            {
                int bestPc = 0;
                for (int pc = 1; pc < 12; ++pc)
                    if (bassHist[static_cast<size_t>(pc)] > bassHist[static_cast<size_t>(bestPc)])
                        bestPc = pc;
                segBassPc[static_cast<size_t>(s)] = bestPc;
            }
        }

        double normSq = 0.0;
        for (int pc = 0; pc < 12; ++pc)
            normSq += sumChroma[static_cast<size_t>(pc)] * sumChroma[static_cast<size_t>(pc)];
        const float invNorm = (normSq > 1.0e-10) ? static_cast<float>(1.0 / std::sqrt(normSq)) : 0.0f;
        for (int pc = 0; pc < 12; ++pc)
            segChroma[static_cast<size_t>(s)][static_cast<size_t>(pc)] = static_cast<float>(sumChroma[static_cast<size_t>(pc)]) * invNorm;
    }

    // Precompute all 108 chord templates
    std::array<std::array<float, 12>, kNumRoots * kNumChordQualities> templates {};
    for (int r = 0; r < kNumRoots; ++r)
    {
        for (int q = 0; q < kNumChordQualities; ++q)
            templates[static_cast<size_t>(r * kNumChordQualities + q)] = buildTemplate(static_cast<ChordQuality>(q), r);
    }

    // Compute emission log-likelihoods for each segment
    std::vector<std::array<double, kNumChordStates>> emission(static_cast<size_t>(numSegs));
    constexpr double kEmitScale = 8.0;

    for (int s = 0; s < numSegs; ++s)
    {
        const bool isQuiet = segEnergy[static_cast<size_t>(s)] < silenceEnergyThresh;
        if (isQuiet)
        {
            emission[static_cast<size_t>(s)].fill(-12.0);
            emission[static_cast<size_t>(s)][kNoChordState] = 0.0;
            continue;
        }

        emission[static_cast<size_t>(s)][kNoChordState] = -6.0;
        const auto& chroma = segChroma[static_cast<size_t>(s)];
        const int bassPc = segBassPc[static_cast<size_t>(s)];

        for (int r = 0; r < kNumRoots; ++r)
        {
            for (int qIdx = 0; qIdx < kNumChordQualities; ++qIdx)
            {
                const int st = r * kNumChordQualities + qIdx;
                const auto& tmpl = templates[static_cast<size_t>(st)];
                double dot = 0.0;
                for (int pc = 0; pc < 12; ++pc)
                    dot += static_cast<double>(chroma[static_cast<size_t>(pc)]) * static_cast<double>(tmpl[static_cast<size_t>(pc)]);

                const auto quality = static_cast<ChordQuality>(qIdx);
                double score = dot + static_cast<double>(qualityComplexityPenalty(quality));

                // Diatonic key bonus
                if (isDiatonicChord(r, quality, key))
                    score += 0.06;

                // Bass-note support bonus (root position strongest, chord tone inversion next)
                if (bassPc >= 0)
                {
                    if (bassPc == r)
                        score += 0.14;
                    else if (tmpl[static_cast<size_t>(bassPc)] > 0.1f)
                        score += 0.05;
                }

                emission[static_cast<size_t>(s)][static_cast<size_t>(st)] = kEmitScale * score;
            }
        }
    }

    // Viterbi smoothing over chord states
    std::vector<double> prevV(kNumChordStates, 0.0);
    std::vector<double> currV(kNumChordStates, 0.0);
    std::vector<int> backPtr(static_cast<size_t>(numSegs) * kNumChordStates, kNoChordState);

    for (int st = 0; st < kNumChordStates; ++st)
        prevV[static_cast<size_t>(st)] = emission[0][static_cast<size_t>(st)];

    constexpr double kSelfStayBonus = 0.0;
    constexpr double kChangePenalty = -1.85;
    constexpr double kFifthChangePenalty = -1.35; // Circle-of-fifths motion is musically smoother

    for (int s = 1; s < numSegs; ++s)
    {
        if (cancelFlag != nullptr && (s % 128 == 0) && cancelFlag->load(std::memory_order_relaxed))
            return {};

        // Best overall previous state
        double bestPrevVal = prevV[0];
        int bestPrevIdx = 0;
        for (int st = 1; st < kNumChordStates; ++st)
        {
            if (prevV[static_cast<size_t>(st)] > bestPrevVal)
            {
                bestPrevVal = prevV[static_cast<size_t>(st)];
                bestPrevIdx = st;
            }
        }

        for (int st = 0; st < kNumChordStates; ++st)
        {
            // Default transition from global best
            double bestScore = bestPrevVal + kChangePenalty;
            int bestFrom = bestPrevIdx;

            // Self-transition
            const double stayScore = prevV[static_cast<size_t>(st)] + kSelfStayBonus;
            if (stayScore > bestScore)
            {
                bestScore = stayScore;
                bestFrom = st;
            }

            // Circle-of-fifths / relative transitions between roots
            if (st != kNoChordState)
            {
                const int targetRoot = st / kNumChordQualities;
                for (int deltaRoot : {5, 7, 3, 4, 8, 9})
                {
                    const int prevRoot = (targetRoot + deltaRoot) % 12;
                    for (int pq = 0; pq < 2; ++pq) // major/minor cores
                    {
                        const int pst = prevRoot * kNumChordQualities + pq;
                        const double cand = prevV[static_cast<size_t>(pst)] + kFifthChangePenalty;
                        if (cand > bestScore)
                        {
                            bestScore = cand;
                            bestFrom = pst;
                        }
                    }
                }
            }

            currV[static_cast<size_t>(st)] = bestScore + emission[static_cast<size_t>(s)][static_cast<size_t>(st)];
            backPtr[static_cast<size_t>(s) * kNumChordStates + static_cast<size_t>(st)] = bestFrom;
        }

        std::swap(prevV, currV);
    }

    std::vector<int> statePath(static_cast<size_t>(numSegs), kNoChordState);
    int bestEnd = 0;
    for (int st = 1; st < kNumChordStates; ++st)
    {
        if (prevV[static_cast<size_t>(st)] > prevV[static_cast<size_t>(bestEnd)])
            bestEnd = st;
    }
    statePath[static_cast<size_t>(numSegs - 1)] = bestEnd;
    for (int s = numSegs - 1; s >= 1; --s)
        statePath[static_cast<size_t>(s - 1)] = backPtr[static_cast<size_t>(s) * kNumChordStates + static_cast<size_t>(statePath[static_cast<size_t>(s)])];

    // Merge consecutive identical chord states into ChordEvents
    for (int s = 0; s < numSegs; ++s)
    {
        const int st = statePath[static_cast<size_t>(s)];
        const double t0 = boundaries[static_cast<size_t>(s)];
        const double t1 = boundaries[static_cast<size_t>(s + 1)];

        const int root = (st == kNoChordState) ? -1 : (st / kNumChordQualities);
        const ChordQuality q = (st == kNoChordState) ? ChordQuality::NoChord : static_cast<ChordQuality>(st % kNumChordQualities);
        const float conf = (st == kNoChordState)
                               ? 0.0f
                               : static_cast<float>(std::clamp(emission[static_cast<size_t>(s)][static_cast<size_t>(st)] / kEmitScale, 0.0, 1.0));

        if (!chords.empty() && chords.back().rootPitchClass == root && chords.back().quality == q)
        {
            chords.back().endTime = t1;
            chords.back().confidence = 0.5f * (chords.back().confidence + conf);
        }
        else
        {
            ChordEvent ev;
            ev.startTime = t0;
            ev.endTime = t1;
            ev.rootPitchClass = root;
            ev.quality = q;
            ev.confidence = conf;
            chords.push_back(ev);
        }
    }

    // Absorb tiny < 0.18s orphan chords into neighbor if flanked
    if (chords.size() >= 3)
    {
        std::vector<ChordEvent> cleaned;
        cleaned.reserve(chords.size());
        for (size_t i = 0; i < chords.size(); ++i)
        {
            const double dur = chords[i].endTime - chords[i].startTime;
            if (!cleaned.empty() && dur < 0.18)
            {
                cleaned.back().endTime = chords[i].endTime;
            }
            else
            {
                cleaned.push_back(chords[i]);
            }
        }
        chords = std::move(cleaned);
    }

    applyBassInversions(chords, bass);
    return chords;
}

void ChordAnalyzer::applyBassInversions(std::vector<ChordEvent>& chords, const BassAnalysisResult& bass)
{
    if (bass.frameMidiPitch.empty() || bass.frameRate <= 0.0)
        return;

    for (auto& ch : chords)
    {
        ch.bassPitchClass = -1;
        if (ch.isNoChord())
            continue;

        const int fStart = std::clamp(static_cast<int>(std::floor(ch.startTime * bass.frameRate)), 0, static_cast<int>(bass.frameMidiPitch.size()) - 1);
        const int fEnd = std::clamp(static_cast<int>(std::ceil(ch.endTime * bass.frameRate)), fStart + 1, static_cast<int>(bass.frameMidiPitch.size()));

        std::array<int, 12> hist {};
        int voiced = 0;
        for (int f = fStart; f < fEnd; ++f)
        {
            const float mp = bass.frameMidiPitch[static_cast<size_t>(f)];
            if (mp > 0.0f)
            {
                const int pc = ((static_cast<int>(std::round(mp)) % 12) + 12) % 12;
                hist[static_cast<size_t>(pc)]++;
                ++voiced;
            }
        }

        if (voiced < std::max(3, (fEnd - fStart) / 3))
            continue;

        int bestPc = 0;
        for (int pc = 1; pc < 12; ++pc)
        {
            if (hist[static_cast<size_t>(pc)] > hist[static_cast<size_t>(bestPc)])
                bestPc = pc;
        }

        // Assign slash bass if dominant bass pitch class differs from chord root and holds >= 45% of voiced frames
        if (bestPc != ch.rootPitchClass && hist[static_cast<size_t>(bestPc)] * 100 >= voiced * 45)
            ch.bassPitchClass = bestPc;
    }
}

} // namespace chordlens
