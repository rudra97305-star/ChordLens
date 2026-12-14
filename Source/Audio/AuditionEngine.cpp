// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#include "AuditionEngine.h"

#include <algorithm>
#include <cmath>

namespace chordlens
{

namespace
{

double midiToHz(double midi)
{
    return 440.0 * std::pow(2.0, (midi - 69.0) / 12.0);
}

} // namespace

AuditionEngine::AuditionEngine()
{
    mActiveNotes.chordNotes.reserve(kMaxVoices);
    mActiveNotes.bassNotes.reserve(kMaxVoices);
    mActiveNotes.melodicNotes.reserve(kMaxVoices);
    reset();
}

void AuditionEngine::prepareToPlay(double sampleRate, int /*maxBlockSize*/)
{
    const juce::SpinLock::ScopedLockType sl(mLock);
    mSampleRate = (sampleRate > 1000.0) ? sampleRate : 44100.0;
}

void AuditionEngine::reset()
{
    const juce::SpinLock::ScopedLockType sl(mLock);
    mPlaying.store(false, std::memory_order_relaxed);
    mCurrentTimeSec.store(0.0, std::memory_order_relaxed);
    mTotalDurationSec.store(0.0, std::memory_order_relaxed);
    mSourceAudio.setSize(0, 0);
    mSchedule.clear();
    mScheduleCursor = 0;
    silenceAllVoicesLocked();
}

void AuditionEngine::silenceAllVoicesLocked(juce::MidiBuffer* outMidi, int sampleOffset)
{
    for (auto& v : mVoices)
    {
        if (v.active && outMidi != nullptr)
            outMidi->addEvent(juce::MidiMessage::noteOff(1, std::clamp(v.midiPitch, 0, 127)), sampleOffset);
        v.active = false;
        v.releasing = false;
        v.env = 0.0;
        v.bendsPtr = nullptr;
    }
    const juce::SpinLock::ScopedLockType al(mActiveLock);
    mActiveNotes.chordNotes.clear();
    mActiveNotes.bassNotes.clear();
    mActiveNotes.melodicNotes.clear();
}

void AuditionEngine::setSourceAudio(const juce::AudioBuffer<float>* hostAudio)
{
    const juce::SpinLock::ScopedLockType sl(mLock);
    if (hostAudio != nullptr && hostAudio->getNumSamples() > 0 && hostAudio->getNumChannels() > 0)
        mSourceAudio.makeCopyOf(*hostAudio);
    else
        mSourceAudio.setSize(0, 0);
}

void AuditionEngine::setPlaybackData(const AnalysisResult& result,
                                     AuditionViewMode viewMode,
                                     const juce::AudioBuffer<float>* hostAudio)
{
    const juce::SpinLock::ScopedLockType sl(mLock);
    if (hostAudio != nullptr && hostAudio->getNumSamples() > 0 && hostAudio->getNumChannels() > 0)
        mSourceAudio.makeCopyOf(*hostAudio);
    else
        mSourceAudio.setSize(0, 0);

    mTotalDurationSec.store(std::max(0.0, result.durationSeconds), std::memory_order_relaxed);
    mCurrentTimeSec.store(0.0, std::memory_order_relaxed);
    mPlaying.store(false, std::memory_order_relaxed);
    rebuildScheduleLocked(result, viewMode);
}

void AuditionEngine::updateMidiEventsOnly(const AnalysisResult& result, AuditionViewMode viewMode)
{
    const juce::SpinLock::ScopedLockType sl(mLock);
    mTotalDurationSec.store(std::max(0.0, result.durationSeconds), std::memory_order_relaxed);
    rebuildScheduleLocked(result, viewMode);
}

void AuditionEngine::rebuildScheduleLocked(const AnalysisResult& result, AuditionViewMode viewMode)
{
    mSchedule.clear();
    silenceAllVoicesLocked();

    if (viewMode == AuditionViewMode::AllNotes)
    {
        for (const auto& ne : result.displayNotes)
        {
            if (ne.endTime <= ne.startTime + 0.01)
                continue;
            ScheduledNote sn;
            sn.startTime = ne.startTime;
            sn.endTime = ne.endTime;
            sn.midiPitch = ne.midiPitch;
            sn.velocity = ne.amplitude;
            sn.layer = VoiceLayer::Melody;
            mSchedule.push_back(std::move(sn));
        }
    }
    else
    {
        for (const auto& ch : result.displayChords)
        {
            if (ch.isNoChord() || ch.endTime <= ch.startTime + 0.01)
                continue;
            for (int pitch : ch.getMidiVoicing(3))
            {
                ScheduledNote sn;
                sn.startTime = ch.startTime;
                sn.endTime = ch.endTime;
                sn.midiPitch = pitch;
                sn.velocity = std::clamp(0.55f + 0.25f * ch.confidence, 0.35f, 0.85f);
                sn.layer = VoiceLayer::Chord;
                mSchedule.push_back(std::move(sn));
            }
        }

        if (viewMode == AuditionViewMode::ChordsAndBass)
        {
            for (const auto& bn : result.displayBassNotes)
            {
                if (bn.endTime <= bn.startTime + 0.01)
                    continue;
                ScheduledNote sn;
                sn.startTime = bn.startTime;
                sn.endTime = bn.endTime;
                sn.midiPitch = bn.midiPitch;
                sn.velocity = bn.velocity;
                sn.layer = VoiceLayer::Bass;
                sn.bends = bn.pitchBends;
                mSchedule.push_back(std::move(sn));
            }
        }
    }

    std::sort(mSchedule.begin(), mSchedule.end(), [](const ScheduledNote& a, const ScheduledNote& b) {
        return a.startTime < b.startTime;
    });

    const double cur = mCurrentTimeSec.load(std::memory_order_relaxed);
    mScheduleCursor = static_cast<size_t>(
        std::lower_bound(mSchedule.begin(),
                         mSchedule.end(),
                         cur,
                         [](const ScheduledNote& n, double t) { return n.startTime < t; })
        - mSchedule.begin());
}

void AuditionEngine::setPlaying(bool shouldPlay)
{
    const juce::SpinLock::ScopedLockType sl(mLock);
    if (!shouldPlay)
        silenceAllVoicesLocked();
    mPlaying.store(shouldPlay, std::memory_order_relaxed);
}

void AuditionEngine::seekSeconds(double timeSec)
{
    const juce::SpinLock::ScopedLockType sl(mLock);
    const double dur = mTotalDurationSec.load(std::memory_order_relaxed);
    const double clamped = (dur > 0.0) ? std::clamp(timeSec, 0.0, dur) : 0.0;
    mCurrentTimeSec.store(clamped, std::memory_order_relaxed);
    silenceAllVoicesLocked();

    mScheduleCursor = static_cast<size_t>(
        std::lower_bound(mSchedule.begin(),
                         mSchedule.end(),
                         clamped,
                         [](const ScheduledNote& n, double t) { return n.startTime < t; })
        - mSchedule.begin());
}

void AuditionEngine::triggerManualNote(int midiPitch, bool noteOn, int layerIdx)
{
    const juce::SpinLock::ScopedLockType sl(mLock);
    const auto layer = static_cast<VoiceLayer>(std::clamp(layerIdx, 0, 2));

    if (!noteOn)
    {
        for (auto& v : mVoices)
        {
            if (v.active && v.midiPitch == midiPitch && v.noteEndSec > 1.0e8)
                v.releasing = true;
        }
        return;
    }

    SynthVoice* target = nullptr;
    for (auto& v : mVoices)
    {
        if (!v.active)
        {
            target = &v;
            break;
        }
    }
    if (target == nullptr)
        target = &mVoices[0];

    target->active = true;
    target->releasing = false;
    target->midiPitch = midiPitch;
    target->velocity = 0.8f;
    target->layer = layer;
    target->phase = 0.0;
    target->phase2 = 0.0;
    target->env = 0.01;
    target->noteStartSec = mCurrentTimeSec.load(std::memory_order_relaxed);
    target->noteEndSec = 1.0e9;
    target->bendsPtr = nullptr;
}

float AuditionEngine::interpolateBend(const SynthVoice& v, double relTimeSec) const
{
    if (v.bendsPtr == nullptr || v.bendsPtr->empty())
        return 0.0f;
    const auto& bends = *v.bendsPtr;
    if (relTimeSec <= bends.front().first)
        return bends.front().second;
    if (relTimeSec >= bends.back().first)
        return bends.back().second;

    auto it = std::lower_bound(bends.begin(),
                               bends.end(),
                               relTimeSec,
                               [](const std::pair<double, float>& p, double t) { return p.first < t; });
    if (it == bends.begin())
        return it->second;
    const auto prev = it - 1;
    const double dt = it->first - prev->first;
    if (dt <= 1.0e-7)
        return it->second;
    const double alpha = (relTimeSec - prev->first) / dt;
    return static_cast<float>(prev->second + alpha * (it->second - prev->second));
}

void AuditionEngine::processBlock(juce::AudioBuffer<float>& buffer,
                                  juce::MidiBuffer& midiMessages,
                                  MonitorMode monitorMode,
                                  float masterVolume,
                                  bool loopEnabled)
{
    const int numSamples = buffer.getNumSamples();
    const int numChannels = buffer.getNumChannels();
    if (numSamples <= 0 || numChannels <= 0)
        return;

    const juce::SpinLock::ScopedTryLockType tryLock(mLock);
    if (!tryLock.isLocked())
        return;

    const bool playing = mPlaying.load(std::memory_order_relaxed);
    const double totalDur = mTotalDurationSec.load(std::memory_order_relaxed);
    double curTime = mCurrentTimeSec.load(std::memory_order_relaxed);
    const double dt = 1.0 / mSampleRate;

    const bool playAudio = playing && (monitorMode == MonitorMode::AudioOnly || monitorMode == MonitorMode::Mix);
    const bool playMidi = !playing || (monitorMode == MonitorMode::MidiOnly || monitorMode == MonitorMode::Mix);

    const float audioGain = (monitorMode == MonitorMode::Mix) ? (0.6f * masterVolume) : masterVolume;
    const float midiGain = (monitorMode == MonitorMode::Mix) ? (0.75f * masterVolume) : masterVolume;

    for (int i = 0; i < numSamples; ++i)
    {
        if (playing && totalDur > 0.0)
        {
            while (mScheduleCursor < mSchedule.size() && mSchedule[mScheduleCursor].startTime <= curTime)
            {
                const auto& sn = mSchedule[mScheduleCursor];
                if (sn.endTime > curTime + 0.005)
                {
                    SynthVoice* slot = nullptr;
                    for (auto& v : mVoices)
                    {
                        if (!v.active)
                        {
                            slot = &v;
                            break;
                        }
                    }
                    if (slot == nullptr)
                    {
                        slot = &mVoices[0];
                        for (auto& v : mVoices)
                        {
                            if (v.releasing && !slot->releasing)
                                slot = &v;
                            else if (v.env < slot->env)
                                slot = &v;
                        }
                    }
                    slot->active = true;
                    slot->releasing = false;
                    slot->midiPitch = sn.midiPitch;
                    slot->velocity = sn.velocity;
                    slot->layer = sn.layer;
                    slot->phase = 0.0;
                    slot->phase2 = 0.0;
                    slot->env = 0.001;
                    slot->noteStartSec = sn.startTime;
                    slot->noteEndSec = sn.endTime;
                    slot->bendsPtr = sn.bends.empty() ? nullptr : &sn.bends;

                    midiMessages.addEvent(
                        juce::MidiMessage::noteOn(1, std::clamp(sn.midiPitch, 0, 127), std::clamp(sn.velocity, 0.1f, 1.0f)), i);
                }
                ++mScheduleCursor;
            }
        }

        float synthSample = 0.0f;
        if (playMidi)
        {
            for (auto& v : mVoices)
            {
                if (!v.active)
                    continue;

                if (playing && !v.releasing && curTime >= v.noteEndSec)
                {
                    v.releasing = true;
                    midiMessages.addEvent(juce::MidiMessage::noteOff(1, std::clamp(v.midiPitch, 0, 127)), i);
                }

                const double attackRate = (v.layer == VoiceLayer::Bass) ? 0.008 : 0.006;
                const double releaseRate = (v.layer == VoiceLayer::Chord) ? 0.00025 : 0.00045;
                if (!v.releasing)
                    v.env = std::min(1.0, v.env + attackRate);
                else
                    v.env = std::max(0.0, v.env - releaseRate);

                if (v.releasing && v.env <= 0.0002)
                {
                    v.active = false;
                    v.bendsPtr = nullptr;
                    continue;
                }

                const float bend = (v.bendsPtr != nullptr) ? interpolateBend(v, curTime - v.noteStartSec) : 0.0f;
                const double freq = midiToHz(static_cast<double>(v.midiPitch) + static_cast<double>(bend));
                const double phaseInc = freq * dt;
                v.phase += phaseInc;
                if (v.phase >= 1.0)
                    v.phase -= std::floor(v.phase);

                v.phase2 += phaseInc * 2.0;
                if (v.phase2 >= 1.0)
                    v.phase2 -= std::floor(v.phase2);

                const double twoPi = 2.0 * juce::MathConstants<double>::pi;
                double osc = 0.0;
                double voiceGain = 0.14;
                if (v.layer == VoiceLayer::Chord)
                {
                    osc = 0.72 * std::sin(twoPi * v.phase) + 0.22 * std::sin(twoPi * v.phase2)
                          + 0.06 * std::sin(twoPi * 3.0 * v.phase);
                    voiceGain = 0.13;
                }
                else if (v.layer == VoiceLayer::Bass)
                {
                    const double fundamental = std::sin(twoPi * v.phase);
                    const double tri = 2.0 * std::abs(2.0 * v.phase - 1.0) - 1.0;
                    osc = std::tanh(1.35 * (0.78 * fundamental + 0.22 * tri));
                    voiceGain = 0.24;
                }
                else
                {
                    osc = 0.65 * std::sin(twoPi * v.phase) + 0.35 * (2.0 * std::abs(2.0 * v.phase - 1.0) - 1.0);
                    voiceGain = 0.11;
                }

                synthSample += static_cast<float>(osc * v.env * v.velocity * voiceGain);
            }
            synthSample = std::tanh(synthSample * 1.1f) * midiGain;
        }

        float srcL = 0.0f, srcR = 0.0f;
        if (playAudio && mSourceAudio.getNumSamples() > 0)
        {
            const int srcIdx = static_cast<int>(std::floor(curTime * mSampleRate));
            if (srcIdx >= 0 && srcIdx < mSourceAudio.getNumSamples())
            {
                srcL = mSourceAudio.getSample(0, srcIdx) * audioGain;
                srcR = (mSourceAudio.getNumChannels() > 1 ? mSourceAudio.getSample(1, srcIdx) : mSourceAudio.getSample(0, srcIdx)) * audioGain;
            }
        }

        buffer.addSample(0, i, srcL + synthSample);
        if (numChannels > 1)
            buffer.addSample(1, i, srcR + synthSample);
        for (int ch = 2; ch < numChannels; ++ch)
            buffer.addSample(ch, i, synthSample);

        if (playing)
        {
            curTime += dt;
            if (totalDur > 0.0 && curTime >= totalDur)
            {
                if (loopEnabled)
                {
                    curTime = 0.0;
                    silenceAllVoicesLocked(&midiMessages, i);
                    mScheduleCursor = 0;
                }
                else
                {
                    curTime = 0.0;
                    mPlaying.store(false, std::memory_order_relaxed);
                    silenceAllVoicesLocked(&midiMessages, i);
                    mScheduleCursor = 0;
                    break;
                }
            }
        }
    }

    mCurrentTimeSec.store(curTime, std::memory_order_relaxed);

    if (mActiveLock.tryEnter())
    {
        mActiveNotes.chordNotes.clear();
        mActiveNotes.bassNotes.clear();
        mActiveNotes.melodicNotes.clear();
        for (const auto& v : mVoices)
        {
            if (!v.active || v.releasing)
                continue;
            if (v.layer == VoiceLayer::Chord)
                mActiveNotes.chordNotes.push_back(v.midiPitch);
            else if (v.layer == VoiceLayer::Bass)
                mActiveNotes.bassNotes.push_back(v.midiPitch);
            else
                mActiveNotes.melodicNotes.push_back(v.midiPitch);
        }
        mActiveLock.exit();
    }
}

ActivePlaybackNotes AuditionEngine::getActiveNotesSnapshot() const
{
    const juce::SpinLock::ScopedLockType al(mActiveLock);
    return mActiveNotes;
}

} // namespace chordlens
