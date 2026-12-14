// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#include <JuceHeader.h>
#include "../Source/DSP/AudioDecoder.h"
#include "../Source/DSP/BasicPitchEngine.h"
#include "../Source/DSP/BassTracker.h"
#include "../Source/DSP/ChordAnalyzer.h"
#include "../Source/DSP/CqtChroma.h"
#include "../Source/DSP/MidiExporter.h"
#include "../Source/DSP/PostProcessor.h"
#include "../Source/DSP/TempoKeyAnalyzer.h"
#include "../Source/Plugin/PluginProcessor.h"

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>

using namespace chordlens;

#define TEST_CHECK(cond, msg)                                                                   \
    do                                                                                          \
    {                                                                                           \
        if (!(cond))                                                                            \
        {                                                                                       \
            std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "] " << (msg) << "\n";     \
            std::exit(1);                                                                       \
        }                                                                                       \
    } while (false)

namespace
{

constexpr double kTwoPi = 6.28318530717958647692;

double midiHz(double midi)
{
    return 440.0 * std::pow(2.0, (midi - 69.0) / 12.0);
}

void addAdditiveTone(std::vector<float>& buf,
                     double sr,
                     double startSec,
                     double endSec,
                     double midiPitch,
                     float amp,
                     int harmonics = 3)
{
    const size_t i0 = static_cast<size_t>(std::max(0.0, startSec) * sr);
    const size_t i1 = std::min(buf.size(), static_cast<size_t>(endSec * sr));
    const double f0 = midiHz(midiPitch);
    for (size_t i = i0; i < i1; ++i)
    {
        const double t = static_cast<double>(i - i0) / sr;
        const double dur = std::max(0.01, endSec - startSec);
        double env = 1.0;
        if (t < 0.015) env = t / 0.015;
        else if (dur - t < 0.025) env = std::max(0.0, (dur - t) / 0.025);

        double s = 0.0;
        for (int h = 1; h <= harmonics; ++h)
            s += (1.0 / static_cast<double>(h)) * std::sin(kTwoPi * f0 * h * t);
        buf[i] += static_cast<float>(amp * env * s);
    }
}

void writeTempWav(const juce::File& file, const std::vector<float>& mono, double sr)
{
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer(
        wav.createWriterFor(new juce::FileOutputStream(file), sr, 1, 16, {}, 0));
    TEST_CHECK(writer != nullptr, "Failed to create WAV writer");
    juce::AudioBuffer<float> buf(1, static_cast<int>(mono.size()));
    std::copy(mono.begin(), mono.end(), buf.getWritePointer(0));
    writer->writeFromAudioSampleBuffer(buf, 0, static_cast<int>(mono.size()));
}

void testAllNineChordQualitiesAndInversion()
{
    std::cout << "[Test] Key + All 9 Chord Qualities + Bass Inversion (C/E)...\n";
    const double sr = kAnalysisSampleRate;
    const double segDur = 2.0;
    const double totalDur = 18.0;
    std::vector<float> audio(static_cast<size_t>(totalDur * sr), 0.0f);

    struct TargetChord
    {
        int root;
        ChordQuality q;
        int bassPc;
        std::vector<int> intervals;
    };
    const std::vector<TargetChord> seq = {
        {0, ChordQuality::Major, 4, {0, 4, 7}},       // C/E
        {9, ChordQuality::Minor, 9, {0, 3, 7}},       // Am
        {7, ChordQuality::Dominant7, 7, {0, 4, 7, 10}}, // G7
        {5, ChordQuality::Major7, 5, {0, 4, 7, 11}},  // Fmaj7
        {2, ChordQuality::Minor7, 2, {0, 3, 7, 10}},  // Dm7
        {0, ChordQuality::Sus2, 0, {0, 2, 7}},        // Csus2
        {7, ChordQuality::Sus4, 7, {0, 5, 7}},        // Gsus4
        {11, ChordQuality::Dim, 11, {0, 3, 6}},       // Bdim
        {0, ChordQuality::Aug, 0, {0, 4, 8}},         // Caug
    };

    for (size_t idx = 0; idx < seq.size(); ++idx)
    {
        const double t0 = static_cast<double>(idx) * segDur;
        const double t1 = t0 + segDur;
        const auto& tc = seq[idx];
        addAdditiveTone(audio, sr, t0, t1, 36 + tc.bassPc, 0.45f, 2);
        for (int iv : tc.intervals)
            addAdditiveTone(audio, sr, t0, t1, 60 + ((tc.root + iv) % 12), 0.24f, 3);
    }

    std::atomic<bool> cancel {false};
    const auto cqt = CqtChroma::compute(audio.data(), audio.size(), sr, &cancel);
    TEST_CHECK(cqt.numFrames > 100, "CQT computed frames");

    const auto key = TempoKeyAnalyzer::detectKey(cqt);
    std::cout << "  Detected Key: " << key.getLabel() << " (r=" << key.correlation << ")\n";
    TEST_CHECK(key.correlation > 0.5f, "Key correlation positive");

    const auto bass = BassTracker::track(audio.data(), audio.size(), sr, 60.0f, &cancel);
    TempoEstimate tempo;
    tempo.bpm = 120.0;
    tempo.beatTimes = TempoKeyAnalyzer::buildBeatGrid(120.0, 0.0, totalDur);

    const auto chords = ChordAnalyzer::analyze(cqt, bass, tempo, key, &cancel);
    std::cout << "  Detected Chords:";
    for (const auto& ch : chords)
        std::cout << " [" << ch.getLabel() << " " << ch.startTime << "-" << ch.endTime << "s]";
    std::cout << "\n";

    int matched = 0;
    for (size_t idx = 0; idx < seq.size(); ++idx)
    {
        const double midT = (static_cast<double>(idx) + 0.5) * segDur;
        for (const auto& ch : chords)
        {
            if (midT >= ch.startTime && midT < ch.endTime)
            {
                if (ch.rootPitchClass == seq[idx].root && ch.quality == seq[idx].q)
                    ++matched;
                if (idx == 0)
                    TEST_CHECK(ch.bassPitchClass == 4, "Expected C/E inversion in first segment");
                break;
            }
        }
    }
    std::cout << "  Matched " << matched << "/" << seq.size() << " chord qualities\n";
    TEST_CHECK(matched >= 7, "Expected high accuracy across all 9 chord qualities");
}

void testTempoBeatTracking()
{
    std::cout << "[Test] Tempo & Beat Tracking (124 BPM)...\n";
    const double sr = kAnalysisSampleRate;
    const double dur = 8.0;
    const double trueBpm = 124.0;
    const double spb = 60.0 / trueBpm;
    std::vector<float> audio(static_cast<size_t>(dur * sr), 0.0f);

    for (double t = 0.0; t < dur - 0.1; t += spb)
    {
        const size_t i0 = static_cast<size_t>(t * sr);
        for (size_t k = 0; k < static_cast<size_t>(0.06 * sr) && i0 + k < audio.size(); ++k)
        {
            const double dt = static_cast<double>(k) / sr;
            const double freq = 140.0 * std::exp(-35.0 * dt) + 50.0;
            audio[i0 + k] += static_cast<float>(0.8 * std::exp(-45.0 * dt) * std::sin(kTwoPi * freq * dt));
        }
    }

    std::atomic<bool> cancel {false};
    const auto tempo = TempoKeyAnalyzer::detectTempo(audio.data(), audio.size(), sr, &cancel);
    std::cout << "  Detected BPM: " << tempo.bpm << " (" << tempo.beatTimes.size() << " beats)\n";
    TEST_CHECK(std::abs(tempo.bpm - trueBpm) < 3.0, "BPM within 3 BPM of 124");
    TEST_CHECK(tempo.beatTimes.size() >= 10, "Tracked beat grid");
}

void testBassPyin808SlideWithKick()
{
    std::cout << "[Test] pYIN Bass + 808 Slide (C2 -> G2) under kick sweep...\n";
    const double sr = kAnalysisSampleRate;
    const double dur = 2.5;
    std::vector<float> audio(static_cast<size_t>(dur * sr), 0.0f);

    double phase = 0.0;
    const size_t i0 = static_cast<size_t>(0.1 * sr);
    const size_t i1 = static_cast<size_t>(2.1 * sr);
    for (size_t i = i0; i < i1; ++i)
    {
        const double t = static_cast<double>(i) / sr;
        double midi = 36.0;
        if (t > 0.8 && t <= 1.3)
            midi = 36.0 + 7.0 * ((t - 0.8) / 0.5);
        else if (t > 1.3)
            midi = 43.0;

        // Add brief 25ms downward kick pitch sweep on top of 808 attack
        double kick = 0.0;
        if (t - 0.1 < 0.035)
        {
            const double kt = t - 0.1;
            const double kf = 150.0 * std::exp(-55.0 * kt) + 65.0;
            kick = 0.35 * std::exp(-50.0 * kt) * std::sin(kTwoPi * kf * kt);
        }

        const double hz = midiHz(midi);
        phase += hz / sr;
        if (phase >= 1.0) phase -= 1.0;
        const double env = (t < 0.14) ? (t - 0.1) / 0.04 : ((t > 2.0) ? (2.1 - t) / 0.1 : 1.0);
        audio[i] = static_cast<float>(
            0.70 * env * (0.85 * std::sin(kTwoPi * phase) + 0.15 * std::sin(2.0 * kTwoPi * phase)) + kick);
    }

    std::atomic<bool> cancel {false};
    const auto bass = BassTracker::track(audio.data(), audio.size(), sr, 60.0f, &cancel);
    TEST_CHECK(!bass.notes.empty(), "Expected tracked bass notes");
    bool foundSlide = false;
    for (const auto& bn : bass.notes)
    {
        std::cout << "   - pitch=" << midiNoteName(bn.midiPitch) << " dur=" << (bn.endTime - bn.startTime)
                  << "s slide=" << (bn.hasSlide ? "YES" : "no") << " bends=" << bn.pitchBends.size() << "\n";
        if (bn.hasSlide && bn.midiPitch == 36)
            foundSlide = true;
    }
    TEST_CHECK(foundSlide, "Expected exact C2 -> G2 808 slide anchored on C2 despite kick sweep");
}

void testBasicPitchPolyphonyAndFastMelodyWithDrums()
{
    std::cout << "[Test] Basic Pitch triad + fast melody + broadband drum burst masking...\n";
    const double sr = kAnalysisSampleRate;
    const double dur = 3.5;
    std::vector<float> audio(static_cast<size_t>(dur * sr), 0.0f);

    // Held C major triad (C4, E4, G4) + fast 150ms melodic notes (A4, B4, C5, D5)
    addAdditiveTone(audio, sr, 0.2, 1.4, 60, 0.25f, 3);
    addAdditiveTone(audio, sr, 0.2, 1.4, 64, 0.25f, 3);
    addAdditiveTone(audio, sr, 0.2, 1.4, 67, 0.25f, 3);

    addAdditiveTone(audio, sr, 1.6, 1.85, 69, 0.35f, 2); // A4
    addAdditiveTone(audio, sr, 1.9, 2.15, 71, 0.35f, 2); // B4
    addAdditiveTone(audio, sr, 2.2, 2.45, 72, 0.35f, 2); // C5
    addAdditiveTone(audio, sr, 2.5, 2.90, 74, 0.35f, 2); // D5

    // Inject loud broadband snare/hi-hat bursts every 0.35s
    uint32_t rng = 9876543u;
    for (double t = 0.3; t < 3.2; t += 0.35)
    {
        const size_t i0 = static_cast<size_t>(t * sr);
        for (size_t k = 0; k < static_cast<size_t>(0.03 * sr) && i0 + k < audio.size(); ++k)
        {
            rng = rng * 1664525u + 1013904223u;
            const float noise = (static_cast<float>(rng & 0xffffu) / 32768.0f) - 1.0f;
            const float env = std::exp(-90.0f * static_cast<float>(k) / static_cast<float>(sr));
            audio[i0 + k] += 0.45f * env * noise;
        }
    }

    std::atomic<bool> cancel {false};
    BasicPitchEngine unmasked;
    unmasked.transcribe(audio.data(), audio.size(), 0.55f, 0.50f, 90.0f, cancel, nullptr, true, false, 0.0f);

    BasicPitchEngine masked;
    masked.transcribe(audio.data(), audio.size(), 0.55f, 0.50f, 90.0f, cancel, nullptr, true, true, 0.0f);

    std::cout << "  Unmasked notes=" << unmasked.getNoteEvents().size()
              << ", Spectral-masked notes=" << masked.getNoteEvents().size() << " [";
    for (const auto& n : masked.getNoteEvents())
        std::cout << " " << midiNoteName(n.midiPitch);
    std::cout << " ]\n";

    std::vector<int> expectedPitches = {60, 64, 67, 69, 71, 72, 74};
    for (int ep : expectedPitches)
    {
        bool found = false;
        for (const auto& n : masked.getNoteEvents())
        {
            if (n.midiPitch == ep)
                found = true;
        }
        TEST_CHECK(found, "Expected spectral-masked Basic Pitch to preserve every chord & fast melodic note");
    }
    TEST_CHECK(masked.getNoteEvents().size() <= unmasked.getNoteEvents().size(),
               "Spectral drum masking should reduce or equal false notes");
}

void testDetunedPitchCompensation()
{
    std::cout << "[Test] Detuned (+35 cents) tuning estimation & pitch compensation...\n";
    const double sr = kAnalysisSampleRate;
    const double dur = 2.5;
    std::vector<float> audio(static_cast<size_t>(dur * sr), 0.0f);
    // C4 + E4 + G4 shifted up +35 cents
    addAdditiveTone(audio, sr, 0.2, 2.0, 60.35, 0.30f, 3);
    addAdditiveTone(audio, sr, 0.2, 2.0, 64.35, 0.28f, 3);
    addAdditiveTone(audio, sr, 0.2, 2.0, 67.35, 0.28f, 3);

    std::atomic<bool> cancel {false};
    const auto cqt = CqtChroma::compute(audio.data(), audio.size(), sr, &cancel);
    std::cout << "  Estimated tuning offset: " << cqt.estimatedTuningCents << " cents\n";
    TEST_CHECK(cqt.estimatedTuningCents > 15.0f && cqt.estimatedTuningCents < 50.0f,
               "Expected tuning estimator to detect ~+35 cents");

    BasicPitchEngine bp;
    bp.transcribe(audio.data(), audio.size(), 0.55f, 0.50f, 90.0f, cancel, nullptr, true, false, cqt.estimatedTuningCents);
    bool hasC = false, hasE = false, hasG = false;
    for (const auto& n : bp.getNoteEvents())
    {
        if (n.midiPitch == 60) hasC = true;
        if (n.midiPitch == 64) hasE = true;
        if (n.midiPitch == 67) hasG = true;
    }
    TEST_CHECK(hasC && hasE && hasG, "Tuning compensation should keep detuned triad locked on C4/E4/G4");
}

void testLongAudioChunkAlignment()
{
    std::cout << "[Test] Long-audio (>45s) Basic Pitch chunk alignment...\n";
    const double sr = kAnalysisSampleRate;
    const double dur = 48.0;
    std::vector<float> audio(static_cast<size_t>(dur * sr), 0.0f);
    addAdditiveTone(audio, sr, 2.0, 3.0, 60, 0.35f, 2);
    addAdditiveTone(audio, sr, 42.0, 43.0, 69, 0.35f, 2);

    BasicPitchEngine bp;
    std::atomic<bool> cancel {false};
    const bool ok = bp.transcribe(audio.data(), audio.size(), 0.55f, 0.50f, 100.0f, cancel, nullptr, true, false, 0.0f);
    TEST_CHECK(ok, "Long-audio transcribe succeeded");

    bool foundChunk2A4 = false;
    for (const auto& n : bp.getNoteEvents())
    {
        if (n.midiPitch == 69 && std::abs(n.startTime - 42.0) < 0.12)
            foundChunk2A4 = true;
    }
    TEST_CHECK(foundChunk2A4, "Expected A4 in chunk 2 aligned accurately at t=42.0s");
}

void testBasicPitchGoldenNeuralNote()
{
    const juce::File refAudio("C:/Users/rudra/.gemini/antigravity/scratch/_ref/NeuralNote/Tests/test_data/input_audio.csv");
    if (!refAudio.existsAsFile())
        return;

    std::cout << "[Test] Basic Pitch vs NeuralNote golden input_audio.csv...\n";
    juce::StringArray lines;
    refAudio.readLines(lines);
    std::vector<float> audio;
    audio.reserve(static_cast<size_t>(lines.size()));
    for (const auto& l : lines)
    {
        if (l.trim().isNotEmpty())
            audio.push_back(l.getFloatValue());
    }

    BasicPitchEngine bp;
    std::atomic<bool> cancel {false};
    const bool ok = bp.transcribe(audio.data(), audio.size(), 0.70f, 0.50f, 58.05f, cancel, nullptr, false, false, 0.0f);
    TEST_CHECK(ok, "Golden transcribe succeeded");
    TEST_CHECK(bp.getNoteEvents().size() == 18, "Expected exact 18 golden notes from NeuralNote reference");
}

void testPluginProcessorAudioMidiAndState()
{
    std::cout << "[Test] JUCE PluginProcessor processBlock + state roundtrip...\n";
    ChordLensAudioProcessor proc;
    proc.prepareToPlay(48000.0, 512);

    juce::AudioBuffer<float> audioBuf(2, 512);
    audioBuf.clear();
    juce::MidiBuffer midiBuf;
    proc.processBlock(audioBuf, midiBuf);

    // Save state & verify roundtrip
    if (auto* p = proc.getAPVTS().getParameter(ParamIds::manualBpm))
        p->setValueNotifyingHost(p->convertTo0to1(138.5f));
    if (auto* p = proc.getAPVTS().getParameter(ParamIds::keyLock))
        p->setValueNotifyingHost(1.0f);

    juce::MemoryBlock stateBlock;
    proc.getStateInformation(stateBlock);
    TEST_CHECK(stateBlock.getSize() > 20, "State saved");

    ChordLensAudioProcessor restored;
    restored.prepareToPlay(48000.0, 512);
    restored.setStateInformation(stateBlock.getData(), static_cast<int>(stateBlock.getSize()));
    const auto settings = restored.getCurrentSettings();
    TEST_CHECK(settings.keyLock, "Key lock restored from state");
    TEST_CHECK(std::abs(settings.manualBpm - 138.5) < 0.2, "Manual BPM restored from state");
}

void addRealisticInstrumentNote(std::vector<float>& buf,
                                double sr,
                                double startSec,
                                double endSec,
                                double midiPitch,
                                float amp)
{
    const size_t i0 = static_cast<size_t>(std::max(0.0, startSec) * sr);
    const size_t i1 = std::min(buf.size(), static_cast<size_t>((endSec + 0.18) * sr)); // include realistic release tail
    const double f0 = midiHz(midiPitch);
    for (size_t i = i0; i < i1; ++i)
    {
        const double t = static_cast<double>(i - i0) / sr;
        const double noteDur = std::max(0.02, endSec - startSec);
        double env = 1.0;
        if (t < 0.008)
            env = t / 0.008;
        else if (t <= noteDur)
            env = std::exp(-1.4 * (t - 0.008)); // natural piano/guitar decay
        else
            env = std::exp(-1.4 * (noteDur - 0.008)) * std::exp(-18.0 * (t - noteDur));

        double s = 0.0;
        // Realistic 5-harmonic rolloff (brighter at attack, warmer on decay)
        for (int h = 1; h <= 5; ++h)
        {
            const double hDecay = std::exp(-0.7 * (h - 1) * t);
            s += (1.0 / std::pow(static_cast<double>(h), 1.35)) * hDecay * std::sin(kTwoPi * f0 * h * t);
        }
        buf[i] += static_cast<float>(amp * env * s);
    }
}

void printF1Stats(const char* name,
                  const std::vector<std::tuple<double, double, int>>& gt,
                  const std::vector<NoteEvent>& pred)
{
    std::vector<bool> matchedGt(gt.size(), false);
    int tp = 0;
    for (const auto& p : pred)
    {
        for (size_t gi = 0; gi < gt.size(); ++gi)
        {
            if (matchedGt[gi])
                continue;
            const auto [gs, ge, gp] = gt[gi];
            if (p.midiPitch == gp && std::abs(p.startTime - gs) <= 0.08)
            {
                matchedGt[gi] = true;
                ++tp;
                break;
            }
        }
    }
    const double prec = pred.empty() ? 0.0 : static_cast<double>(tp) / static_cast<double>(pred.size());
    const double rec = gt.empty() ? 0.0 : static_cast<double>(tp) / static_cast<double>(gt.size());
    const double f1 = (prec + rec > 0.0) ? (2.0 * prec * rec / (prec + rec)) : 0.0;
    std::cout << "  [Benchmark: " << name << "] TP=" << tp << "/" << gt.size()
              << " Pred=" << pred.size()
              << " Prec=" << prec << " Rec=" << rec << " F1=" << f1 << "\n";
    if (tp < static_cast<int>(gt.size()) || pred.size() != gt.size())
    {
        std::cout << "    Missing GT:";
        for (size_t gi = 0; gi < gt.size(); ++gi)
            if (!matchedGt[gi])
                std::cout << " " << midiNoteName(std::get<2>(gt[gi])) << "@" << std::get<0>(gt[gi]) << "s";
        std::cout << "\n    Pred notes:";
        for (const auto& p : pred)
            std::cout << " " << midiNoteName(p.midiPitch) << "@" << p.startTime << "s(a=" << p.amplitude << ")";
        std::cout << "\n";
    }
}

void testRealisticAllNotesBenchmark()
{
    std::cout << "[Test] Realistic All-Notes Accuracy Benchmark...\n";
    const double sr = kAnalysisSampleRate;
    std::atomic<bool> cancel {false};

    // Case A: Piano/Guitar progression + varied velocity melody + quiet soft notes
    {
        const double dur = 5.0;
        std::vector<float> audio(static_cast<size_t>(dur * sr), 0.0f);
        std::vector<std::tuple<double, double, int>> gt = {
            // Bar 1: Cmaj (soft left hand + melody)
            {0.2, 2.0, 48}, {0.2, 2.0, 55}, {0.2, 2.0, 60}, {0.2, 2.0, 64},
            {0.7, 1.15, 67}, {1.2, 1.65, 69}, {1.7, 2.15, 71},
            // Bar 2: Am7 + fast 16th/8th melody
            {2.2, 4.2, 45}, {2.2, 4.2, 52}, {2.2, 4.2, 60}, {2.2, 4.2, 64},
            {2.45, 2.65, 72}, {2.70, 2.90, 71}, {2.95, 3.15, 69}, {3.20, 3.80, 67}
        };
        for (size_t i = 0; i < gt.size(); ++i)
        {
            const auto [s, e, p] = gt[i];
            const float amp = (p < 58) ? 0.14f : 0.22f; // realistic dynamic balance
            addRealisticInstrumentNote(audio, sr, s, e, p, amp);
        }

        // Add realistic drum loop (kick + snare + closed hi-hats)
        uint32_t rng = 424242u;
        for (double t = 0.2; t < 4.5; t += 0.25)
        {
            const size_t i0 = static_cast<size_t>(t * sr);
            const bool isKick = (static_cast<int>(std::round((t - 0.2) * 4.0)) % 2 == 0);
            for (size_t k = 0; k < static_cast<size_t>(0.04 * sr) && i0 + k < audio.size(); ++k)
            {
                const double dt = static_cast<double>(k) / sr;
                if (isKick)
                {
                    const double kf = 130.0 * std::exp(-45.0 * dt) + 52.0;
                    audio[i0 + k] += static_cast<float>(0.32 * std::exp(-35.0 * dt) * std::sin(kTwoPi * kf * dt));
                }
                else
                {
                    rng = rng * 1664525u + 1013904223u;
                    const float noise = (static_cast<float>(rng & 0xffffu) / 32768.0f) - 1.0f;
                    audio[i0 + k] += static_cast<float>(0.22 * std::exp(-65.0 * dt) * noise);
                }
            }
        }

        BasicPitchEngine bp;
        bp.transcribe(audio.data(), audio.size(), 0.55f, 0.50f, 100.0f, cancel, nullptr, true, true, 0.0f);
        printF1Stats("Piano+Melody+Drums (default 0.55)", gt, bp.getNoteEvents());
        TEST_CHECK(bp.getNoteEvents().size() <= 19, "Expected high precision on Piano+Melody+Drums");
    }

    // Case B: Rapid repeated same-pitch piano notes (must NOT merge true re-attacks!)
    {
        const double dur = 3.0;
        std::vector<float> audio(static_cast<size_t>(dur * sr), 0.0f);
        std::vector<std::tuple<double, double, int>> gt = {
            {0.20, 0.55, 60}, {0.65, 1.00, 60}, {1.10, 1.45, 60}, {1.55, 2.05, 60},
            {0.20, 2.05, 48} // held C3 bass underneath repeated C4!
        };
        for (const auto& [s, e, p] : gt)
            addRealisticInstrumentNote(audio, sr, s, e, p, p == 60 ? 0.30f : 0.18f);

        BasicPitchEngine bp;
        bp.transcribe(audio.data(), audio.size(), 0.55f, 0.50f, 80.0f, cancel, nullptr, true, true, 0.0f);
        printF1Stats("Repeated C4 over held C3", gt, bp.getNoteEvents());
        int c4Count = 0;
        for (const auto& n : bp.getNoteEvents())
            if (n.midiPitch == 60) ++c4Count;
        TEST_CHECK(c4Count >= 4, "Repeated same-pitch C4 re-attacks must stay separated");
    }

    // Case C: Quiet -22 dBFS recording
    {
        const double dur = 2.5;
        std::vector<float> audio(static_cast<size_t>(dur * sr), 0.0f);
        std::vector<std::tuple<double, double, int>> gt = {
            {0.2, 1.8, 60}, {0.2, 1.8, 64}, {0.2, 1.8, 67}, {0.8, 1.6, 72}
        };
        for (const auto& [s, e, p] : gt)
            addRealisticInstrumentNote(audio, sr, s, e, p, 0.03f); // very quiet!

        BasicPitchEngine bp;
        bp.transcribe(audio.data(), audio.size(), 0.55f, 0.50f, 90.0f, cancel, nullptr, true, true, 0.0f);
        printF1Stats("Quiet -22 dBFS track", gt, bp.getNoteEvents());
    }
}

void testAudioEdgeCasesAndMidiExport()
{
    std::cout << "[Test] Edge cases (96kHz, silent, corrupt, missing, cancel) & MIDI export...\n";
    const juce::File tmpDir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ChordLensTestTmp");
    tmpDir.createDirectory();
    std::atomic<bool> cancel {false};

    {
        const double sr = 96000.0;
        std::vector<float> mono(static_cast<size_t>(1.5 * sr), 0.0f);
        addAdditiveTone(mono, sr, 0.1, 1.3, 60, 0.5f, 2);
        const auto wav96 = tmpDir.getChildFile("tone_96k.wav");
        writeTempWav(wav96, mono, sr);
        const auto dec = AudioDecoder::loadAndPrepare(wav96, cancel);
        TEST_CHECK(dec.success && !dec.isSilent && std::abs(dec.sourceSampleRate - 96000.0) < 1.0, "96kHz decode");
    }

    {
        std::vector<float> silent(22050, 0.0f);
        const auto silentFile = tmpDir.getChildFile("silent.wav");
        writeTempWav(silentFile, silent, 22050.0);
        const auto dec = AudioDecoder::loadAndPrepare(silentFile, cancel);
        TEST_CHECK(!dec.success && dec.isSilent, "Silent detection");
    }

    {
        const auto corrupt = tmpDir.getChildFile("corrupt.mp3");
        corrupt.replaceWithText("NOT_AN_MP3_OR_WAV_FILE_12345");
        const auto dec = AudioDecoder::loadAndPrepare(corrupt, cancel);
        TEST_CHECK(!dec.success && !dec.errorMessage.empty(), "Corrupt handling");
    }

    {
        const auto missing = tmpDir.getChildFile("does_not_exist.wav");
        const auto dec = AudioDecoder::loadAndPrepare(missing, cancel);
        TEST_CHECK(!dec.success, "Missing handling");
    }

    {
        std::atomic<bool> immediateCancel {true};
        std::vector<float> audio(22050 * 4, 0.1f);
        const auto cqt = CqtChroma::compute(audio.data(), audio.size(), 22050.0, &immediateCancel);
        TEST_CHECK(cqt.numFrames == 0, "Immediate cancellation");
    }

    {
        AnalysisResult raw;
        raw.valid = true;
        raw.durationSeconds = 4.0;
        raw.tempo.bpm = 120.0;
        raw.key = {0, false, 0.9f};
        raw.editedChords.push_back({0.03, 1.98, 0, ChordQuality::Major, 4, 0.9f});
        BassNote bn;
        bn.startTime = 0.02;
        bn.endTime = 1.95;
        bn.midiPitch = 40;
        bn.hasSlide = true;
        bn.pitchBends = {{0.0, 0.0f}, {0.5, 3.0f}};
        raw.rawBassNotes.push_back(bn);
        raw.rawNotes.push_back({0.04, 0.96, 0, 10, 61, 0.8f, {}});

        AnalysisSettings settings;
        settings.quantize = QuantizeDivision::ThirtySecond;
        settings.keyLock = true;
        settings.keyLockRoot = 0;
        settings.keyLockScale = ScaleType::Major;

        AnalysisResult processed = raw;
        PostProcessor::apply(raw, settings, processed);
        TEST_CHECK(processed.displayNotes[0].midiPitch == 60 || processed.displayNotes[0].midiPitch == 62, "Key lock");

        const auto fChords = tmpDir.getChildFile("out_chords.mid");
        const auto fBass = tmpDir.getChildFile("out_bass.mid");
        const auto fNotes = tmpDir.getChildFile("out_notes.mid");
        TEST_CHECK(MidiExporter::writeMidiFile(processed, MidiClipTrack::Chords, 120.0, fChords), "Write chords");
        TEST_CHECK(MidiExporter::writeMidiFile(processed, MidiClipTrack::Bass, 120.0, fBass), "Write bass");
        TEST_CHECK(MidiExporter::writeMidiFile(processed, MidiClipTrack::Notes, 120.0, fNotes), "Write notes");
    }

    tmpDir.deleteRecursively();
}

void inspectAudioFile(const juce::File& file)
{
    std::atomic<bool> cancel {false};
    DecodedAudio decoded = AudioDecoder::loadAndPrepare(file, cancel, nullptr);
    if (!decoded.success || decoded.isSilent)
    {
        std::cerr << "Decode failed: " << decoded.errorMessage << "\n";
        std::exit(1);
    }

    CqtChromaResult cqt = CqtChroma::compute(decoded.monoAnalysis.data(), decoded.monoAnalysis.size(), kAnalysisSampleRate, &cancel);
    TempoEstimate tempo = TempoKeyAnalyzer::detectTempo(decoded.monoAnalysis.data(), decoded.monoAnalysis.size(), kAnalysisSampleRate, &cancel);
    KeyEstimate key = TempoKeyAnalyzer::detectKey(cqt);
    BassAnalysisResult bass = BassTracker::track(decoded.monoAnalysis.data(), decoded.monoAnalysis.size(), kAnalysisSampleRate, 80.0f, &cancel);
    std::vector<ChordEvent> chords = ChordAnalyzer::analyze(cqt, bass, tempo, key, &cancel);

    std::cout << "=== FILE: " << decoded.fileName << " dur=" << decoded.durationSeconds
              << "s tuningCents=" << cqt.estimatedTuningCents << "\n";
    std::cout << "BPM: " << tempo.bpm << " conf=" << tempo.confidence
              << " Key: " << key.getLabel() << " corr=" << key.correlation << "\n";
    std::cout << "Chords (" << chords.size() << "):\n";
    for (const auto& ch : chords)
        std::cout << "  [" << ch.startTime << " - " << ch.endTime << "] " << ch.getLabel() << " conf=" << ch.confidence << "\n";
    std::cout << "Bass (" << bass.notes.size() << "):\n";
    for (const auto& bn : bass.notes)
        std::cout << "  [" << bn.startTime << " - " << bn.endTime << "] " << midiNoteName(bn.midiPitch)
                  << " (" << bn.midiPitch << ") vel=" << bn.velocity << (bn.hasSlide ? " SLIDE" : "") << "\n";

    auto dumpNotes = [&](const char* label, float sens, float split, float minMs, bool clean, bool perc) {
        BasicPitchEngine bp;
        bp.transcribe(decoded.monoAnalysis.data(), decoded.monoAnalysis.size(), sens, split, minMs, cancel, nullptr, clean, perc, cqt.estimatedTuningCents);
        const auto& notes = bp.getNoteEvents();
        std::cout << "\n--- " << label << " (count=" << notes.size() << ") ---\n";
        for (const auto& n : notes)
            std::cout << "  t=" << n.startTime << ".." << n.endTime
                      << " dur=" << (n.endTime - n.startTime)
                      << " " << midiNoteName(n.midiPitch) << "(" << n.midiPitch << ")"
                      << " amp=" << n.amplitude << "\n";
    };

    dumpNotes("ChordLens DEFAULT (clean=1, perc=1, sens=0.55, split=0.50, min=80ms)", 0.55f, 0.50f, 80.0f, true, true);
    dumpNotes("NeuralNote RAW (clean=0, perc=0, sens=0.50, split=0.50, min=80ms)", 0.50f, 0.50f, 80.0f, false, false);
}

} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    if (argc >= 3 && std::string(argv[1]) == "--analyze")
    {
        inspectAudioFile(juce::File(juce::String::fromUTF8(argv[2])));
        return 0;
    }

    testAllNineChordQualitiesAndInversion();
    testTempoBeatTracking();
    testBassPyin808SlideWithKick();
    testBasicPitchPolyphonyAndFastMelodyWithDrums();
    testDetunedPitchCompensation();
    testLongAudioChunkAlignment();
    testBasicPitchGoldenNeuralNote();
    testPluginProcessorAudioMidiAndState();
    testRealisticAllNotesBenchmark();
    testAudioEdgeCasesAndMidiExport();

    std::cout << "\nALL CHORDLENS DSP, ACCURACY & JUCE TESTS PASSED!\n";
    return 0;
}
