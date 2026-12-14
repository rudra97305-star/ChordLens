// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <array>
#include <atomic>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace chordlens
{

inline constexpr double kAnalysisSampleRate = 22050.0;
inline constexpr int kBasicPitchHop = 256;
inline constexpr int kMinMidiNote = 21;   // A0
inline constexpr int kMaxMidiNote = 108;  // C8

enum class ChordQuality
{
    Major = 0,
    Minor,
    Dominant7,
    Major7,
    Minor7,
    Sus2,
    Sus4,
    Dim,
    Aug,
    NoChord
};

inline constexpr int kNumChordQualities = 9; // excluding NoChord

enum class QuantizeDivision
{
    Off = 0,
    Quarter,
    Eighth,
    EighthTriplet,
    Sixteenth,
    SixteenthTriplet,
    ThirtySecond
};

enum class ScaleType
{
    Major = 0,
    Minor
};

inline const char* pitchClassName(int pc)
{
    static constexpr const char* kNames[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    if (pc < 0)
        return "?";
    return kNames[((pc % 12) + 12) % 12];
}

inline std::string midiNoteName(int midi)
{
    if (midi < 0 || midi > 127)
        return "-";
    const int pc = midi % 12;
    const int oct = (midi / 12) - 1;
    return std::string(pitchClassName(pc)) + std::to_string(oct);
}

inline const char* chordQualitySuffix(ChordQuality q)
{
    switch (q)
    {
        case ChordQuality::Major: return "";
        case ChordQuality::Minor: return "m";
        case ChordQuality::Dominant7: return "7";
        case ChordQuality::Major7: return "maj7";
        case ChordQuality::Minor7: return "m7";
        case ChordQuality::Sus2: return "sus2";
        case ChordQuality::Sus4: return "sus4";
        case ChordQuality::Dim: return "dim";
        case ChordQuality::Aug: return "aug";
        case ChordQuality::NoChord: return "N";
    }
    return "";
}

inline const char* chordQualityDisplayName(ChordQuality q)
{
    switch (q)
    {
        case ChordQuality::Major: return "maj";
        case ChordQuality::Minor: return "min";
        case ChordQuality::Dominant7: return "7";
        case ChordQuality::Major7: return "maj7";
        case ChordQuality::Minor7: return "min7";
        case ChordQuality::Sus2: return "sus2";
        case ChordQuality::Sus4: return "sus4";
        case ChordQuality::Dim: return "dim";
        case ChordQuality::Aug: return "aug";
        case ChordQuality::NoChord: return "N";
    }
    return "";
}

struct ChordEvent
{
    double startTime = 0.0;
    double endTime = 0.0;
    int rootPitchClass = -1; // 0..11, -1 = NoChord
    ChordQuality quality = ChordQuality::NoChord;
    int bassPitchClass = -1; // 0..11 if inversion/slash bass differs from root, else -1
    float confidence = 0.0f;

    bool isNoChord() const
    {
        return quality == ChordQuality::NoChord || rootPitchClass < 0;
    }

    std::string getLabel() const
    {
        if (isNoChord())
            return "N.C.";
        std::string label = std::string(pitchClassName(rootPitchClass)) + chordQualitySuffix(quality);
        if (bassPitchClass >= 0 && (bassPitchClass % 12) != (rootPitchClass % 12))
            label += "/" + std::string(pitchClassName(bassPitchClass));
        return label;
    }

    std::vector<int> getMidiVoicing(int rootOctave = 3) const
    {
        std::vector<int> notes;
        if (isNoChord())
            return notes;

        const int base = (rootOctave + 1) * 12 + (rootPitchClass % 12);
        auto addInterval = [&](int semis) {
            int n = base + semis;
            if (n >= 0 && n <= 127)
                notes.push_back(n);
        };

        addInterval(0);
        switch (quality)
        {
            case ChordQuality::Major:
                addInterval(4);
                addInterval(7);
                break;
            case ChordQuality::Minor:
                addInterval(3);
                addInterval(7);
                break;
            case ChordQuality::Dominant7:
                addInterval(4);
                addInterval(7);
                addInterval(10);
                break;
            case ChordQuality::Major7:
                addInterval(4);
                addInterval(7);
                addInterval(11);
                break;
            case ChordQuality::Minor7:
                addInterval(3);
                addInterval(7);
                addInterval(10);
                break;
            case ChordQuality::Sus2:
                addInterval(2);
                addInterval(7);
                break;
            case ChordQuality::Sus4:
                addInterval(5);
                addInterval(7);
                break;
            case ChordQuality::Dim:
                addInterval(3);
                addInterval(6);
                break;
            case ChordQuality::Aug:
                addInterval(4);
                addInterval(8);
                break;
            case ChordQuality::NoChord:
                break;
        }

        // If an explicit slash bass is set, place the inversion bass note cleanly below the voicing
        if (bassPitchClass >= 0 && (bassPitchClass % 12) != (rootPitchClass % 12))
        {
            int bassNote = rootOctave * 12 + (bassPitchClass % 12);
            while (bassNote >= base)
                bassNote -= 12;
            while (bassNote < 24)
                bassNote += 12;
            notes.insert(notes.begin(), bassNote);
        }

        return notes;
    }
};

struct BassNote
{
    double startTime = 0.0;
    double endTime = 0.0;
    int midiPitch = 36;
    float velocity = 0.8f;
    // (time offset from startTime in seconds, pitch bend in semitones relative to midiPitch)
    std::vector<std::pair<double, float>> pitchBends;
    bool hasSlide = false;
};

struct NoteEvent
{
    double startTime = 0.0;
    double endTime = 0.0;
    int startFrame = 0;
    int endFrame = 0;
    int midiPitch = 60;
    float amplitude = 0.8f;
    std::vector<int> bends; // 1/3 semitone per Basic Pitch frame
};

struct KeyEstimate
{
    int rootPitchClass = 0;
    bool isMinor = false;
    float correlation = 0.0f;

    std::string getLabel() const
    {
        return std::string(pitchClassName(rootPitchClass)) + (isMinor ? " minor" : " major");
    }
};

struct TempoEstimate
{
    double bpm = 120.0;
    float confidence = 0.0f;
    std::vector<double> beatTimes;
    double firstDownbeatTime = 0.0;
};

struct AnalysisSettings
{
    float noteSensitivity = 0.55f;     // 0.05..0.95
    float splitSensitivity = 0.50f;    // 0.05..0.95
    float minNoteLengthMs = 80.0f;     // 20..500 ms
    QuantizeDivision quantize = QuantizeDivision::Off;
    bool keyLock = false;
    int keyLockRoot = 0;
    ScaleType keyLockScale = ScaleType::Minor;
    bool manualBpmEnabled = false;
    double manualBpm = 120.0;
};

struct AnalysisResult
{
    bool valid = false;
    bool isSilent = false;
    std::string errorMessage;
    std::string sourceName;
    double durationSeconds = 0.0;
    double sourceSampleRate = 0.0;

    TempoEstimate tempo;
    KeyEstimate key;

    std::vector<ChordEvent> rawChords;
    std::vector<ChordEvent> editedChords; // User-editable copy of chords
    std::vector<BassNote> rawBassNotes;
    std::vector<NoteEvent> rawNotes;

    // Post-processed (key-locked + quantized) outputs used for display, audition, and MIDI export
    std::vector<ChordEvent> displayChords;
    std::vector<BassNote> displayBassNotes;
    std::vector<NoteEvent> displayNotes;
};

using ProgressCallback = std::function<void(float progress, const std::string& stage)>;

} // namespace chordlens
