// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <JuceHeader.h>
#include <atomic>
#include <memory>
#include <mutex>
#include "../Audio/AuditionEngine.h"
#include "../DSP/BasicPitchEngine.h"
#include "../DSP/BassTracker.h"
#include "../DSP/MidiExporter.h"
#include "../DSP/Types.h"

namespace chordlens
{

namespace ParamIds
{
inline const juce::String noteSensitivity {"noteSensitivity"};
inline const juce::String splitSensitivity {"splitSensitivity"};
inline const juce::String minNoteLengthMs {"minNoteLengthMs"};
inline const juce::String quantize {"quantize"};
inline const juce::String keyLock {"keyLock"};
inline const juce::String keyLockRoot {"keyLockRoot"};
inline const juce::String keyLockScale {"keyLockScale"};
inline const juce::String manualBpmEnabled {"manualBpmEnabled"};
inline const juce::String manualBpm {"manualBpm"};
inline const juce::String viewMode {"viewMode"};
inline const juce::String monitorMode {"monitorMode"};
inline const juce::String loopEnabled {"loopEnabled"};
inline const juce::String volume {"volume"};
inline const juce::String drumFilter {"drumFilter"};
} // namespace ParamIds

class ChordLensAudioProcessor : public juce::AudioProcessor,
                                public juce::AudioProcessorValueTreeState::Listener,
                                private juce::AsyncUpdater
{
public:
    enum class JobState
    {
        Idle = 0,
        Analyzing,
        Ready,
        Error
    };

    ChordLensAudioProcessor();
    ~ChordLensAudioProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    void parameterChanged(const juce::String& parameterID, float newValue) override;

    // Background job control
    void loadAudioFileAsync(const juce::File& file);
    void cancelAnalysis();
    void clearAll();

    JobState getJobState() const { return mJobState.load(std::memory_order_acquire); }
    float getProgress() const { return mProgress.load(std::memory_order_relaxed); }
    juce::String getStatusText() const;
    juce::String getErrorText() const;

    // Snapshot access for UI / MIDI export
    AnalysisResult getAnalysisSnapshot() const;
    AnalysisSettings getCurrentSettings() const;
    double getActiveBpm() const;

    // Waveform peaks for fast rendering (min/max pairs per bucket)
    std::vector<std::pair<float, float>> getWaveformPeaksCopy() const;

    // Chord editing
    void updateChord(size_t index, int newRoot, ChordQuality newQuality, int newBassPc);
    void deleteChord(size_t index);
    void splitChordAt(size_t index, double splitTimeSec);

    // Export MIDI clip to temp file
    bool writeClipToFile(MidiClipTrack track, const juce::File& file) const;

    juce::AudioProcessorValueTreeState& getAPVTS() { return mAPVTS; }
    AuditionEngine& getAuditionEngine() { return mAuditionEngine; }

    std::atomic<uint64_t> uiRevision {1};

private:
    class WorkerThread;
    void handleAsyncUpdate() override;
    void runAnalysisOnWorker(const juce::File& file, bool reloadPlaybackOnly);
    void recomputePostProcessing(bool rerunBasicPitchNotes);
    void buildWaveformPeaks(const std::vector<float>& mono22050);

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    juce::AudioProcessorValueTreeState mAPVTS;
    AuditionEngine mAuditionEngine;
    BasicPitchEngine mBasicPitch;

    std::unique_ptr<WorkerThread> mWorker;
    std::atomic<bool> mCancelFlag {false};
    std::atomic<JobState> mJobState {JobState::Idle};
    std::atomic<float> mProgress {0.0f};
    std::atomic<double> mHostSampleRate {44100.0};

    mutable std::mutex mDataMutex;
    juce::String mStatusText {"Drop a WAV or MP3 file to analyze"};
    juce::String mErrorText;
    juce::File mLoadedFile;
    juce::AudioBuffer<float> mSourceAudioNative;
    double mSourceAudioNativeSr = 44100.0;
    AnalysisResult mResult;
    std::vector<std::pair<float, float>> mWaveformPeaks;

    std::atomic<bool> mNeedsBasicPitchUpdate {false};
    std::atomic<bool> mNeedsPostProcessUpdate {false};
    std::atomic<bool> mNeedsPlaybackResample {false};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChordLensAudioProcessor)
};

} // namespace chordlens
