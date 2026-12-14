// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <JuceHeader.h>
#include <array>
#include <atomic>
#include <vector>
#include "../DSP/Types.h"

namespace chordlens
{

enum class AuditionViewMode
{
    ChordsAndBass = 0,
    AllNotes,
    ChordsOnly
};

enum class MonitorMode
{
    MidiOnly = 0,
    AudioOnly,
    Mix
};

struct ActivePlaybackNotes
{
    std::vector<int> chordNotes;
    std::vector<int> bassNotes;
    std::vector<int> melodicNotes;
};

class AuditionEngine
{
public:
    AuditionEngine();

    void prepareToPlay(double sampleRate, int maxBlockSize);
    void reset();

    void setPlaybackData(const AnalysisResult& result,
                         AuditionViewMode viewMode,
                         const juce::AudioBuffer<float>* hostAudio = nullptr);

    void updateMidiEventsOnly(const AnalysisResult& result, AuditionViewMode viewMode);
    void setSourceAudio(const juce::AudioBuffer<float>* hostAudio);

    void processBlock(juce::AudioBuffer<float>& buffer,
                      juce::MidiBuffer& midiMessages,
                      MonitorMode monitorMode,
                      float masterVolume,
                      bool loopEnabled);

    void setPlaying(bool shouldPlay);
    bool isPlaying() const { return mPlaying.load(std::memory_order_relaxed); }

    void seekSeconds(double timeSec);
    double getCurrentTimeSeconds() const { return mCurrentTimeSec.load(std::memory_order_relaxed); }
    double getTotalDurationSeconds() const { return mTotalDurationSec.load(std::memory_order_relaxed); }

    void triggerManualNote(int midiPitch, bool noteOn, int layer = 0);

    ActivePlaybackNotes getActiveNotesSnapshot() const;

private:
    enum class VoiceLayer
    {
        Chord = 0,
        Bass,
        Melody
    };

    struct ScheduledNote
    {
        double startTime = 0.0;
        double endTime = 0.0;
        int midiPitch = 60;
        float velocity = 0.8f;
        VoiceLayer layer = VoiceLayer::Chord;
        std::vector<std::pair<double, float>> bends;
    };

    struct SynthVoice
    {
        bool active = false;
        bool releasing = false;
        int midiPitch = 60;
        float velocity = 0.8f;
        VoiceLayer layer = VoiceLayer::Chord;
        double phase = 0.0;
        double phase2 = 0.0;
        double env = 0.0;
        double noteStartSec = 0.0;
        double noteEndSec = 0.0;
        const std::vector<std::pair<double, float>>* bendsPtr = nullptr;
    };

    void rebuildScheduleLocked(const AnalysisResult& result, AuditionViewMode viewMode);
    void silenceAllVoicesLocked(juce::MidiBuffer* outMidi = nullptr, int sampleOffset = 0);
    float interpolateBend(const SynthVoice& v, double relTimeSec) const;

    mutable juce::SpinLock mLock;

    double mSampleRate = 44100.0;
    std::atomic<bool> mPlaying {false};
    std::atomic<double> mCurrentTimeSec {0.0};
    std::atomic<double> mTotalDurationSec {0.0};

    juce::AudioBuffer<float> mSourceAudio;
    std::vector<ScheduledNote> mSchedule;
    size_t mScheduleCursor = 0;

    static constexpr int kMaxVoices = 24;
    std::array<SynthVoice, kMaxVoices> mVoices {};

    mutable juce::SpinLock mActiveLock;
    ActivePlaybackNotes mActiveNotes;
};

} // namespace chordlens
