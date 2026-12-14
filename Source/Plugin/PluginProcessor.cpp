// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#include "PluginProcessor.h"
#include "PluginEditor.h"

#include "../DSP/AudioDecoder.h"
#include "../DSP/ChordAnalyzer.h"
#include "../DSP/CqtChroma.h"
#include "../DSP/MidiExporter.h"
#include "../DSP/PostProcessor.h"
#include "../DSP/TempoKeyAnalyzer.h"

#include <algorithm>
#include <cmath>

namespace chordlens
{

class ChordLensAudioProcessor::WorkerThread : public juce::Thread
{
public:
    WorkerThread(ChordLensAudioProcessor& owner, juce::File file, bool playbackOnly)
        : juce::Thread("ChordLensAnalysisWorker")
        , mOwner(owner)
        , mFile(std::move(file))
        , mPlaybackOnly(playbackOnly)
    {
    }

    void run() override
    {
        mOwner.runAnalysisOnWorker(mFile, mPlaybackOnly);
    }

private:
    ChordLensAudioProcessor& mOwner;
    juce::File mFile;
    bool mPlaybackOnly = false;
};

juce::AudioProcessorValueTreeState::ParameterLayout ChordLensAudioProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID {ParamIds::noteSensitivity, 1},
        "Note Sensitivity",
        juce::NormalisableRange<float>(0.05f, 0.95f, 0.01f),
        0.55f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID {ParamIds::splitSensitivity, 1},
        "Split Sensitivity",
        juce::NormalisableRange<float>(0.05f, 0.95f, 0.01f),
        0.50f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID {ParamIds::minNoteLengthMs, 1},
        "Min Note Length",
        juce::NormalisableRange<float>(20.0f, 400.0f, 1.0f),
        100.0f));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID {ParamIds::quantize, 1},
        "Quantize",
        juce::StringArray {"Off", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"},
        0));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID {ParamIds::keyLock, 1}, "Key Lock", false));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID {ParamIds::keyLockRoot, 1},
        "Key Root",
        juce::StringArray {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"},
        0));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID {ParamIds::keyLockScale, 1},
        "Key Scale",
        juce::StringArray {"Major", "Minor"},
        1));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID {ParamIds::manualBpmEnabled, 1}, "Manual BPM", false));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID {ParamIds::manualBpm, 1},
        "BPM",
        juce::NormalisableRange<float>(30.0f, 260.0f, 0.1f),
        120.0f));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID {ParamIds::viewMode, 1},
        "View Mode",
        juce::StringArray {"Chords + Bass", "All Notes", "Chords Only"},
        0));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID {ParamIds::monitorMode, 1},
        "Monitor Mode",
        juce::StringArray {"MIDI", "Audio", "Mix"},
        0));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID {ParamIds::loopEnabled, 1}, "Loop", true));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID {ParamIds::volume, 1},
        "Volume",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f),
        0.85f));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID {ParamIds::drumFilter, 1}, "Drum Filter", true));

    return {params.begin(), params.end()};
}

ChordLensAudioProcessor::ChordLensAudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true))
    , mAPVTS(*this, nullptr, "ChordLensParams", createParameterLayout())
{
    for (const auto& pid : {ParamIds::noteSensitivity,
                            ParamIds::splitSensitivity,
                            ParamIds::minNoteLengthMs,
                            ParamIds::quantize,
                            ParamIds::keyLock,
                            ParamIds::keyLockRoot,
                            ParamIds::keyLockScale,
                            ParamIds::manualBpmEnabled,
                            ParamIds::manualBpm,
                            ParamIds::viewMode,
                            ParamIds::drumFilter})
    {
        mAPVTS.addParameterListener(pid, this);
    }
}

ChordLensAudioProcessor::~ChordLensAudioProcessor()
{
    cancelAnalysis();
}

void ChordLensAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    mHostSampleRate.store(sampleRate > 1000.0 ? sampleRate : 44100.0, std::memory_order_relaxed);
    mAuditionEngine.prepareToPlay(sampleRate, samplesPerBlock);

    juce::AudioBuffer<float> nativeCopy;
    double nativeSr = 0.0;
    {
        std::lock_guard<std::mutex> lock(mDataMutex);
        if (mSourceAudioNative.getNumSamples() > 0)
        {
            nativeCopy.makeCopyOf(mSourceAudioNative);
            nativeSr = mSourceAudioNativeSr;
        }
    }

    if (nativeCopy.getNumSamples() > 0 && nativeSr > 0.0)
    {
        juce::AudioBuffer<float> resampled;
        if (AudioDecoder::resampleBuffer(nativeCopy, resampled, nativeSr, sampleRate))
            mAuditionEngine.setSourceAudio(&resampled);
    }
}

void ChordLensAudioProcessor::releaseResources()
{
}

bool ChordLensAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::mono()
        && layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;
    return true;
}

void ChordLensAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    midiMessages.clear();

    const int monitorIdx = static_cast<int>(mAPVTS.getRawParameterValue(ParamIds::monitorMode)->load());
    const float vol = mAPVTS.getRawParameterValue(ParamIds::volume)->load();
    const bool loop = mAPVTS.getRawParameterValue(ParamIds::loopEnabled)->load() > 0.5f;

    // Pass-through silence on input when acting as offline audio-to-MIDI workstation
    buffer.clear();

    const MonitorMode mm = (monitorIdx == 1) ? MonitorMode::AudioOnly
                                             : (monitorIdx == 2 ? MonitorMode::Mix : MonitorMode::MidiOnly);
    mAuditionEngine.processBlock(buffer, midiMessages, mm, vol, loop);
}

juce::AudioProcessorEditor* ChordLensAudioProcessor::createEditor()
{
    return new ChordLensEditor(*this);
}

void ChordLensAudioProcessor::parameterChanged(const juce::String& parameterID, float /*newValue*/)
{
    if (parameterID == ParamIds::noteSensitivity
        || parameterID == ParamIds::splitSensitivity
        || parameterID == ParamIds::drumFilter)
        mNeedsBasicPitchUpdate.store(true, std::memory_order_release);
    else
        mNeedsPostProcessUpdate.store(true, std::memory_order_release);

    triggerAsyncUpdate();
}

void ChordLensAudioProcessor::handleAsyncUpdate()
{
    const bool bp = mNeedsBasicPitchUpdate.exchange(false, std::memory_order_acq_rel);
    const bool pp = mNeedsPostProcessUpdate.exchange(false, std::memory_order_acq_rel);
    if (bp || pp)
        recomputePostProcessing(bp);
}

void ChordLensAudioProcessor::recomputePostProcessing(bool rerunBasicPitchNotes)
{
    AnalysisSettings settings = getCurrentSettings();
    const bool suppressPerc = mAPVTS.getRawParameterValue(ParamIds::drumFilter)->load() > 0.5f;
    AuditionViewMode viewMode = static_cast<AuditionViewMode>(
        static_cast<int>(mAPVTS.getRawParameterValue(ParamIds::viewMode)->load()));

    AnalysisResult updatedCopy;
    {
        std::lock_guard<std::mutex> lock(mDataMutex);
        if (!mResult.valid)
            return;

        if (rerunBasicPitchNotes && mBasicPitch.hasPosteriorgrams())
        {
            mBasicPitch.updateNoteEvents(
                settings.noteSensitivity, settings.splitSensitivity, settings.minNoteLengthMs, true, suppressPerc);
            mResult.rawNotes = mBasicPitch.getNoteEvents();
        }

        PostProcessor::apply(mResult, settings, mResult);
        updatedCopy = mResult;
    }

    mAuditionEngine.updateMidiEventsOnly(updatedCopy, viewMode);
    uiRevision.fetch_add(1, std::memory_order_release);
}

void ChordLensAudioProcessor::cancelAnalysis()
{
    mCancelFlag.store(true, std::memory_order_relaxed);
    if (mWorker != nullptr)
    {
        mWorker->signalThreadShouldExit();
        mWorker->waitForThreadToExit(8000);
        mWorker.reset();
    }
}

void ChordLensAudioProcessor::clearAll()
{
    cancelAnalysis();
    mAuditionEngine.reset();

    {
        std::lock_guard<std::mutex> lock(mDataMutex);
        mBasicPitch.reset();
        mResult = AnalysisResult {};
        mLoadedFile = juce::File {};
        mSourceAudioNative.setSize(0, 0);
        mWaveformPeaks.clear();
        mErrorText.clear();
        mStatusText = "Drop a WAV or MP3 file to analyze";
    }

    mJobState.store(JobState::Idle, std::memory_order_release);
    mProgress.store(0.0f, std::memory_order_relaxed);
    uiRevision.fetch_add(1, std::memory_order_release);
}

void ChordLensAudioProcessor::loadAudioFileAsync(const juce::File& file)
{
    cancelAnalysis();
    mAuditionEngine.setPlaying(false);
    mCancelFlag.store(false, std::memory_order_relaxed);

    {
        std::lock_guard<std::mutex> lock(mDataMutex);
        mLoadedFile = file;
        mErrorText.clear();
        mStatusText = "Starting analysis...";
    }

    mProgress.store(0.01f, std::memory_order_relaxed);
    mJobState.store(JobState::Analyzing, std::memory_order_release);
    uiRevision.fetch_add(1, std::memory_order_release);

    mWorker = std::make_unique<WorkerThread>(*this, file, false);
    mWorker->startThread();
}

void ChordLensAudioProcessor::buildWaveformPeaks(const std::vector<float>& mono22050)
{
    constexpr int kNumBuckets = 800;
    mWaveformPeaks.clear();
    if (mono22050.empty())
        return;

    mWaveformPeaks.reserve(kNumBuckets);
    const size_t n = mono22050.size();
    for (int b = 0; b < kNumBuckets; ++b)
    {
        const size_t start = (static_cast<size_t>(b) * n) / kNumBuckets;
        const size_t end = std::max(start + 1, (static_cast<size_t>(b + 1) * n) / kNumBuckets);
        float lo = 0.0f, hi = 0.0f;
        for (size_t i = start; i < end && i < n; ++i)
        {
            lo = std::min(lo, mono22050[i]);
            hi = std::max(hi, mono22050[i]);
        }
        mWaveformPeaks.emplace_back(lo, hi);
    }
}

void ChordLensAudioProcessor::runAnalysisOnWorker(const juce::File& file, bool reloadPlaybackOnly)
{
    auto updateProgress = [&](float p, const std::string& msg) {
        mProgress.store(p, std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(mDataMutex);
        mStatusText = juce::String(msg);
    };

    if (reloadPlaybackOnly)
    {
        juce::AudioBuffer<float> rawBuf;
        double rawSr = 0.0;
        std::string err;
        if (AudioDecoder::decodeFileRaw(file, rawBuf, rawSr, err))
        {
            const double hostSr = mHostSampleRate.load(std::memory_order_relaxed);
            juce::AudioBuffer<float> hostBuf;
            if (AudioDecoder::resampleBuffer(rawBuf, hostBuf, rawSr, hostSr, &mCancelFlag))
            {
                std::vector<float> mono = AudioDecoder::downmixAndResampleToMono(rawBuf, rawSr, kAnalysisSampleRate, &mCancelFlag);
                {
                    std::lock_guard<std::mutex> lock(mDataMutex);
                    mSourceAudioNative = std::move(rawBuf);
                    mSourceAudioNativeSr = rawSr;
                    buildWaveformPeaks(mono);
                }
                mAuditionEngine.setSourceAudio(&hostBuf);
                uiRevision.fetch_add(1, std::memory_order_release);
            }
        }
        return;
    }

    DecodedAudio decoded = AudioDecoder::loadAndPrepare(file, mCancelFlag, updateProgress);
    if (decoded.cancelled || mCancelFlag.load(std::memory_order_relaxed))
    {
        std::lock_guard<std::mutex> lock(mDataMutex);
        mStatusText = "Analysis cancelled.";
        mJobState.store(mResult.valid ? JobState::Ready : JobState::Idle, std::memory_order_release);
        uiRevision.fetch_add(1, std::memory_order_release);
        return;
    }

    if (!decoded.success)
    {
        std::lock_guard<std::mutex> lock(mDataMutex);
        mErrorText = juce::String(decoded.errorMessage);
        mStatusText = mErrorText;
        mJobState.store(JobState::Error, std::memory_order_release);
        uiRevision.fetch_add(1, std::memory_order_release);
        return;
    }

    updateProgress(0.14f, "Preparing audition audio & waveform...");
    const double hostSr = mHostSampleRate.load(std::memory_order_relaxed);
    juce::AudioBuffer<float> hostAudio;
    AudioDecoder::resampleBuffer(decoded.sourceBuffer, hostAudio, decoded.sourceSampleRate, hostSr, &mCancelFlag);
    if (mCancelFlag.load(std::memory_order_relaxed))
    {
        mJobState.store(mResult.valid ? JobState::Ready : JobState::Idle, std::memory_order_release);
        uiRevision.fetch_add(1, std::memory_order_release);
        return;
    }

    updateProgress(0.20f, "Computing Constant-Q chromagram...");
    CqtChromaResult cqt = CqtChroma::compute(
        decoded.monoAnalysis.data(), decoded.monoAnalysis.size(), kAnalysisSampleRate, &mCancelFlag);
    if (mCancelFlag.load(std::memory_order_relaxed))
    {
        mJobState.store(mResult.valid ? JobState::Ready : JobState::Idle, std::memory_order_release);
        uiRevision.fetch_add(1, std::memory_order_release);
        return;
    }

    updateProgress(0.32f, "Detecting BPM & key...");
    TempoEstimate tempo = TempoKeyAnalyzer::detectTempo(
        decoded.monoAnalysis.data(), decoded.monoAnalysis.size(), kAnalysisSampleRate, &mCancelFlag);
    KeyEstimate key = TempoKeyAnalyzer::detectKey(cqt);
    if (mCancelFlag.load(std::memory_order_relaxed))
    {
        mJobState.store(mResult.valid ? JobState::Ready : JobState::Idle, std::memory_order_release);
        uiRevision.fetch_add(1, std::memory_order_release);
        return;
    }

    const AnalysisSettings settings = getCurrentSettings();

    updateProgress(0.40f, "Tracking bass & 808 slides (pYIN)...");
    BassAnalysisResult bass = BassTracker::track(
        decoded.monoAnalysis.data(), decoded.monoAnalysis.size(), kAnalysisSampleRate, settings.minNoteLengthMs, &mCancelFlag);
    if (mCancelFlag.load(std::memory_order_relaxed))
    {
        mJobState.store(mResult.valid ? JobState::Ready : JobState::Idle, std::memory_order_release);
        uiRevision.fetch_add(1, std::memory_order_release);
        return;
    }

    const bool useDrumFilter = mAPVTS.getRawParameterValue(ParamIds::drumFilter)->load() > 0.5f;

    if (!mBasicPitch.transcribe(decoded.monoAnalysis.data(),
                                decoded.monoAnalysis.size(),
                                settings.noteSensitivity,
                                settings.splitSensitivity,
                                settings.minNoteLengthMs,
                                mCancelFlag,
                                updateProgress,
                                true,
                                useDrumFilter,
                                cqt.estimatedTuningCents))
    {
        if (mCancelFlag.load(std::memory_order_relaxed))
        {
            mJobState.store(mResult.valid ? JobState::Ready : JobState::Idle, std::memory_order_release);
            uiRevision.fetch_add(1, std::memory_order_release);
            return;
        }
    }

    updateProgress(0.88f, "Inferring chords (Viterbi + bass inversions)...");
    std::vector<ChordEvent> chords = ChordAnalyzer::analyze(cqt, bass, tempo, key, &mCancelFlag);
    if (mCancelFlag.load(std::memory_order_relaxed))
    {
        mJobState.store(mResult.valid ? JobState::Ready : JobState::Idle, std::memory_order_release);
        uiRevision.fetch_add(1, std::memory_order_release);
        return;
    }

    AnalysisResult res;
    res.valid = true;
    res.sourceName = decoded.fileName;
    res.durationSeconds = decoded.durationSeconds;
    res.sourceSampleRate = decoded.sourceSampleRate;
    res.tempo = std::move(tempo);
    res.key = key;
    res.rawChords = std::move(chords);
    res.editedChords = res.rawChords;
    res.rawBassNotes = std::move(bass.notes);
    res.rawNotes = mBasicPitch.getNoteEvents();

    // Update detected Key/BPM parameter defaults if not manually overridden
    AnalysisSettings activeSettings = settings;
    if (!activeSettings.keyLock)
    {
        activeSettings.keyLockRoot = res.key.rootPitchClass;
        activeSettings.keyLockScale = res.key.isMinor ? ScaleType::Minor : ScaleType::Major;
    }
    PostProcessor::apply(res, activeSettings, res);

    // Sync detected Key & BPM into APVTS parameters cleanly on message thread
    const int detRoot = res.key.rootPitchClass;
    const int detScale = res.key.isMinor ? 1 : 0;
    const float detBpm = static_cast<float>(res.tempo.bpm);
    const bool wasKeyLocked = settings.keyLock;
    const bool wasManualBpm = settings.manualBpmEnabled;

    juce::MessageManager::callAsync([this, detRoot, detScale, detBpm, wasKeyLocked, wasManualBpm]() {
        if (!wasKeyLocked)
        {
            if (auto* p = mAPVTS.getParameter(ParamIds::keyLockRoot))
                p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(detRoot)));
            if (auto* p = mAPVTS.getParameter(ParamIds::keyLockScale))
                p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(detScale)));
        }
        if (!wasManualBpm)
        {
            if (auto* p = mAPVTS.getParameter(ParamIds::manualBpm))
                p->setValueNotifyingHost(p->convertTo0to1(std::clamp(detBpm, 30.0f, 260.0f)));
        }
    });

    const AuditionViewMode viewMode = static_cast<AuditionViewMode>(
        static_cast<int>(mAPVTS.getRawParameterValue(ParamIds::viewMode)->load()));

    {
        std::lock_guard<std::mutex> lock(mDataMutex);
        mSourceAudioNative = std::move(decoded.sourceBuffer);
        mSourceAudioNativeSr = decoded.sourceSampleRate;
        buildWaveformPeaks(decoded.monoAnalysis);
        mResult = res;
        mStatusText = "Analysis complete";
        mErrorText.clear();
    }

    mAuditionEngine.setPlaybackData(res, viewMode, &hostAudio);
    mProgress.store(1.0f, std::memory_order_release);
    mJobState.store(JobState::Ready, std::memory_order_release);
    uiRevision.fetch_add(1, std::memory_order_release);
}

juce::String ChordLensAudioProcessor::getStatusText() const
{
    std::lock_guard<std::mutex> lock(mDataMutex);
    return mStatusText;
}

juce::String ChordLensAudioProcessor::getErrorText() const
{
    std::lock_guard<std::mutex> lock(mDataMutex);
    return mErrorText;
}

AnalysisResult ChordLensAudioProcessor::getAnalysisSnapshot() const
{
    std::lock_guard<std::mutex> lock(mDataMutex);
    return mResult;
}

std::vector<std::pair<float, float>> ChordLensAudioProcessor::getWaveformPeaksCopy() const
{
    std::lock_guard<std::mutex> lock(mDataMutex);
    return mWaveformPeaks;
}

AnalysisSettings ChordLensAudioProcessor::getCurrentSettings() const
{
    AnalysisSettings s;
    s.noteSensitivity = mAPVTS.getRawParameterValue(ParamIds::noteSensitivity)->load();
    s.splitSensitivity = mAPVTS.getRawParameterValue(ParamIds::splitSensitivity)->load();
    s.minNoteLengthMs = mAPVTS.getRawParameterValue(ParamIds::minNoteLengthMs)->load();
    s.quantize = static_cast<QuantizeDivision>(static_cast<int>(mAPVTS.getRawParameterValue(ParamIds::quantize)->load()));
    s.keyLock = mAPVTS.getRawParameterValue(ParamIds::keyLock)->load() > 0.5f;
    s.keyLockRoot = static_cast<int>(mAPVTS.getRawParameterValue(ParamIds::keyLockRoot)->load());
    s.keyLockScale = static_cast<ScaleType>(static_cast<int>(mAPVTS.getRawParameterValue(ParamIds::keyLockScale)->load()));
    s.manualBpmEnabled = mAPVTS.getRawParameterValue(ParamIds::manualBpmEnabled)->load() > 0.5f;
    s.manualBpm = static_cast<double>(mAPVTS.getRawParameterValue(ParamIds::manualBpm)->load());
    return s;
}

double ChordLensAudioProcessor::getActiveBpm() const
{
    const auto s = getCurrentSettings();
    if (s.manualBpmEnabled)
        return std::clamp(s.manualBpm, 30.0, 260.0);

    std::lock_guard<std::mutex> lock(mDataMutex);
    return mResult.valid ? mResult.tempo.bpm : 120.0;
}

void ChordLensAudioProcessor::updateChord(size_t index, int newRoot, ChordQuality newQuality, int newBassPc)
{
    {
        std::lock_guard<std::mutex> lock(mDataMutex);
        if (!mResult.valid || index >= mResult.editedChords.size())
            return;
        auto& ch = mResult.editedChords[index];
        ch.rootPitchClass = newRoot;
        ch.quality = newQuality;
        ch.bassPitchClass = (newBassPc == newRoot) ? -1 : newBassPc;
    }
    recomputePostProcessing(false);
}

void ChordLensAudioProcessor::deleteChord(size_t index)
{
    {
        std::lock_guard<std::mutex> lock(mDataMutex);
        if (!mResult.valid || index >= mResult.editedChords.size())
            return;
        mResult.editedChords.erase(mResult.editedChords.begin() + static_cast<ptrdiff_t>(index));
    }
    recomputePostProcessing(false);
}

void ChordLensAudioProcessor::splitChordAt(size_t index, double splitTimeSec)
{
    {
        std::lock_guard<std::mutex> lock(mDataMutex);
        if (!mResult.valid || index >= mResult.editedChords.size())
            return;
        auto orig = mResult.editedChords[index];
        if (splitTimeSec <= orig.startTime + 0.08 || splitTimeSec >= orig.endTime - 0.08)
            return;
        ChordEvent right = orig;
        mResult.editedChords[index].endTime = splitTimeSec;
        right.startTime = splitTimeSec;
        mResult.editedChords.insert(mResult.editedChords.begin() + static_cast<ptrdiff_t>(index + 1), right);
    }
    recomputePostProcessing(false);
}

bool ChordLensAudioProcessor::writeClipToFile(MidiClipTrack track, const juce::File& file) const
{
    const AnalysisResult snap = getAnalysisSnapshot();
    if (!snap.valid)
        return false;
    return MidiExporter::writeMidiFile(snap, track, getActiveBpm(), file);
}

void ChordLensAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    juce::ValueTree root("ChordLensState");
    root.appendChild(mAPVTS.copyState(), nullptr);

    std::lock_guard<std::mutex> lock(mDataMutex);
    root.setProperty("sourceFile", mLoadedFile.getFullPathName(), nullptr);

    if (mResult.valid)
    {
        juce::ValueTree analysis("Analysis");
        analysis.setProperty("sourceName", juce::String(mResult.sourceName), nullptr);
        analysis.setProperty("duration", mResult.durationSeconds, nullptr);
        analysis.setProperty("sourceSr", mResult.sourceSampleRate, nullptr);
        analysis.setProperty("bpm", mResult.tempo.bpm, nullptr);
        analysis.setProperty("keyRoot", mResult.key.rootPitchClass, nullptr);
        analysis.setProperty("keyMinor", mResult.key.isMinor, nullptr);

        juce::ValueTree chordsTree("Chords");
        for (const auto& ch : mResult.editedChords)
        {
            juce::ValueTree c("C");
            c.setProperty("s", ch.startTime, nullptr);
            c.setProperty("e", ch.endTime, nullptr);
            c.setProperty("r", ch.rootPitchClass, nullptr);
            c.setProperty("q", static_cast<int>(ch.quality), nullptr);
            c.setProperty("b", ch.bassPitchClass, nullptr);
            c.setProperty("conf", ch.confidence, nullptr);
            chordsTree.appendChild(c, nullptr);
        }
        analysis.appendChild(chordsTree, nullptr);

        juce::ValueTree bassTree("Bass");
        for (const auto& bn : mResult.rawBassNotes)
        {
            juce::ValueTree b("B");
            b.setProperty("s", bn.startTime, nullptr);
            b.setProperty("e", bn.endTime, nullptr);
            b.setProperty("p", bn.midiPitch, nullptr);
            b.setProperty("v", bn.velocity, nullptr);
            b.setProperty("slide", bn.hasSlide, nullptr);
            if (!bn.pitchBends.empty())
            {
                juce::String bendsStr;
                for (const auto& pb : bn.pitchBends)
                    bendsStr << juce::String(pb.first, 4) << ":" << juce::String(pb.second, 3) << ";";
                b.setProperty("bends", bendsStr, nullptr);
            }
            bassTree.appendChild(b, nullptr);
        }
        analysis.appendChild(bassTree, nullptr);

        juce::ValueTree notesTree("Notes");
        for (const auto& ne : mResult.rawNotes)
        {
            juce::ValueTree n("N");
            n.setProperty("s", ne.startTime, nullptr);
            n.setProperty("e", ne.endTime, nullptr);
            n.setProperty("p", ne.midiPitch, nullptr);
            n.setProperty("a", ne.amplitude, nullptr);
            notesTree.appendChild(n, nullptr);
        }
        analysis.appendChild(notesTree, nullptr);

        root.appendChild(analysis, nullptr);
    }

    if (auto xml = root.createXml())
        copyXmlToBinary(*xml, destData);
}

void ChordLensAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data, sizeInBytes));
    if (!xml)
        return;

    juce::ValueTree root = juce::ValueTree::fromXml(*xml);
    if (!root.isValid() || !root.hasType("ChordLensState"))
        return;

    if (auto paramsTree = root.getChildWithName("ChordLensParams"); paramsTree.isValid())
        mAPVTS.replaceState(paramsTree);

    const juce::String pathStr = root.getProperty("sourceFile", "").toString();
    juce::File restoredFile(pathStr);

    if (auto analysis = root.getChildWithName("Analysis"); analysis.isValid())
    {
        AnalysisResult res;
        res.valid = true;
        res.sourceName = analysis.getProperty("sourceName", "").toString().toStdString();
        res.durationSeconds = static_cast<double>(analysis.getProperty("duration", 0.0));
        res.sourceSampleRate = static_cast<double>(analysis.getProperty("sourceSr", 44100.0));
        res.tempo.bpm = static_cast<double>(analysis.getProperty("bpm", 120.0));
        res.key.rootPitchClass = static_cast<int>(analysis.getProperty("keyRoot", 0));
        res.key.isMinor = static_cast<bool>(analysis.getProperty("keyMinor", false));

        if (auto chordsTree = analysis.getChildWithName("Chords"); chordsTree.isValid())
        {
            for (const auto& c : chordsTree)
            {
                ChordEvent ev;
                ev.startTime = static_cast<double>(c.getProperty("s", 0.0));
                ev.endTime = static_cast<double>(c.getProperty("e", 0.0));
                ev.rootPitchClass = static_cast<int>(c.getProperty("r", -1));
                ev.quality = static_cast<ChordQuality>(static_cast<int>(c.getProperty("q", 9)));
                ev.bassPitchClass = static_cast<int>(c.getProperty("b", -1));
                ev.confidence = static_cast<float>(c.getProperty("conf", 0.8f));
                res.rawChords.push_back(ev);
            }
            res.editedChords = res.rawChords;
        }

        if (auto bassTree = analysis.getChildWithName("Bass"); bassTree.isValid())
        {
            for (const auto& b : bassTree)
            {
                BassNote bn;
                bn.startTime = static_cast<double>(b.getProperty("s", 0.0));
                bn.endTime = static_cast<double>(b.getProperty("e", 0.0));
                bn.midiPitch = static_cast<int>(b.getProperty("p", 36));
                bn.velocity = static_cast<float>(b.getProperty("v", 0.8f));
                bn.hasSlide = static_cast<bool>(b.getProperty("slide", false));
                const juce::String bendsStr = b.getProperty("bends", "").toString();
                if (bendsStr.isNotEmpty())
                {
                    juce::StringArray tokens;
                    tokens.addTokens(bendsStr, ";", "");
                    for (const auto& tok : tokens)
                    {
                        const int colon = tok.indexOfChar(':');
                        if (colon > 0)
                        {
                            bn.pitchBends.emplace_back(tok.substring(0, colon).getDoubleValue(),
                                                       tok.substring(colon + 1).getFloatValue());
                        }
                    }
                }
                res.rawBassNotes.push_back(std::move(bn));
            }
        }

        if (auto notesTree = analysis.getChildWithName("Notes"); notesTree.isValid())
        {
            for (const auto& n : notesTree)
            {
                NoteEvent ne;
                ne.startTime = static_cast<double>(n.getProperty("s", 0.0));
                ne.endTime = static_cast<double>(n.getProperty("e", 0.0));
                ne.midiPitch = static_cast<int>(n.getProperty("p", 60));
                ne.amplitude = static_cast<float>(n.getProperty("a", 0.8f));
                res.rawNotes.push_back(std::move(ne));
            }
        }

        PostProcessor::apply(res, getCurrentSettings(), res);
        const auto viewMode = static_cast<AuditionViewMode>(
            static_cast<int>(mAPVTS.getRawParameterValue(ParamIds::viewMode)->load()));

        {
            std::lock_guard<std::mutex> lock(mDataMutex);
            mLoadedFile = restoredFile;
            mResult = res;
            mStatusText = "Restored from project";
            mErrorText.clear();
        }

        mAuditionEngine.setPlaybackData(res, viewMode, nullptr);
        mJobState.store(JobState::Ready, std::memory_order_release);
        uiRevision.fetch_add(1, std::memory_order_release);

        if (restoredFile.existsAsFile())
        {
            cancelAnalysis();
            mCancelFlag.store(false, std::memory_order_relaxed);
            mWorker = std::make_unique<WorkerThread>(*this, restoredFile, true);
            mWorker->startThread();
        }
    }
}

} // namespace chordlens

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new chordlens::ChordLensAudioProcessor();
}
