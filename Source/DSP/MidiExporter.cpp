// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#include "MidiExporter.h"

#include <algorithm>
#include <cmath>

namespace chordlens
{

namespace
{

double secondsToTicks(double sec, double bpm)
{
    return std::max(0.0, sec) * (bpm / 60.0) * static_cast<double>(MidiExporter::kTicksPerQuarterNote);
}

void addMetaHeader(juce::MidiMessageSequence& seq, double bpm)
{
    const double safeBpm = std::clamp(bpm, 20.0, 320.0);
    const int mpqn = static_cast<int>(std::round(60.0e6 / safeBpm));
    auto tempoMsg = juce::MidiMessage::tempoMetaEvent(mpqn);
    tempoMsg.setTimeStamp(0.0);
    seq.addEvent(tempoMsg);

    auto tsMsg = juce::MidiMessage::timeSignatureMetaEvent(4, 4);
    tsMsg.setTimeStamp(0.0);
    seq.addEvent(tsMsg);
}

} // namespace

juce::MidiMessageSequence MidiExporter::buildSequence(const AnalysisResult& result,
                                                      MidiClipTrack track,
                                                      double exportBpm)
{
    juce::MidiMessageSequence seq;
    const double bpm = std::clamp(exportBpm, 20.0, 320.0);
    addMetaHeader(seq, bpm);

    if (track == MidiClipTrack::Chords)
    {
        for (const auto& ch : result.displayChords)
        {
            if (ch.isNoChord() || ch.endTime <= ch.startTime + 0.01)
                continue;

            const double tOn = secondsToTicks(ch.startTime, bpm);
            const double tOff = std::max(tOn + 10.0, secondsToTicks(ch.endTime, bpm));
            const float vel = std::clamp(0.65f + 0.25f * ch.confidence, 0.4f, 0.95f);

            for (int midi : ch.getMidiVoicing(3))
            {
                auto onMsg = juce::MidiMessage::noteOn(1, midi, vel);
                onMsg.setTimeStamp(tOn);
                auto offMsg = juce::MidiMessage::noteOff(1, midi);
                offMsg.setTimeStamp(tOff);
                seq.addEvent(onMsg);
                seq.addEvent(offMsg);
            }
        }
    }
    else if (track == MidiClipTrack::Bass)
    {
        // Emit RPN 0,0 for ±12 semitone pitch bend range so DAWs/synths render 808 slides accurately
        auto rpnMsb = juce::MidiMessage::controllerEvent(1, 101, 0);
        auto rpnLsb = juce::MidiMessage::controllerEvent(1, 100, 0);
        auto dataMsb = juce::MidiMessage::controllerEvent(1, 6, 12);
        auto dataLsb = juce::MidiMessage::controllerEvent(1, 38, 0);
        rpnMsb.setTimeStamp(0.0);
        rpnLsb.setTimeStamp(0.0);
        dataMsb.setTimeStamp(0.0);
        dataLsb.setTimeStamp(0.0);
        seq.addEvent(rpnMsb);
        seq.addEvent(rpnLsb);
        seq.addEvent(dataMsb);
        seq.addEvent(dataLsb);

        for (const auto& bn : result.displayBassNotes)
        {
            if (bn.endTime <= bn.startTime + 0.01)
                continue;

            const double tOn = secondsToTicks(bn.startTime, bpm);
            const double tOff = std::max(tOn + 10.0, secondsToTicks(bn.endTime, bpm));

            // Always reset pitch wheel at note onset
            auto resetPw = juce::MidiMessage::pitchWheel(1, 8192);
            resetPw.setTimeStamp(tOn);
            seq.addEvent(resetPw);

            auto onMsg = juce::MidiMessage::noteOn(1, std::clamp(bn.midiPitch, 0, 127), std::clamp(bn.velocity, 0.1f, 1.0f));
            onMsg.setTimeStamp(tOn);
            seq.addEvent(onMsg);

            if (bn.hasSlide && !bn.pitchBends.empty())
            {
                for (const auto& pb : bn.pitchBends)
                {
                    const double absSec = bn.startTime + pb.first;
                    if (absSec >= bn.endTime)
                        break;
                    const float clampedSemi = std::clamp(pb.second, -kBassPitchBendRangeSemitones, kBassPitchBendRangeSemitones);
                    const int wheelPos = juce::MidiMessage::pitchbendToPitchwheelPos(clampedSemi, kBassPitchBendRangeSemitones);
                    auto pw = juce::MidiMessage::pitchWheel(1, wheelPos);
                    pw.setTimeStamp(secondsToTicks(absSec, bpm));
                    seq.addEvent(pw);
                }
            }

            auto offMsg = juce::MidiMessage::noteOff(1, std::clamp(bn.midiPitch, 0, 127));
            offMsg.setTimeStamp(tOff);
            seq.addEvent(offMsg);

            if (bn.hasSlide)
            {
                auto endReset = juce::MidiMessage::pitchWheel(1, 8192);
                endReset.setTimeStamp(tOff);
                seq.addEvent(endReset);
            }
        }
    }
    else // MidiClipTrack::Notes
    {
        for (const auto& ne : result.displayNotes)
        {
            if (ne.endTime <= ne.startTime + 0.01)
                continue;

            const double tOn = secondsToTicks(ne.startTime, bpm);
            const double tOff = std::max(tOn + 10.0, secondsToTicks(ne.endTime, bpm));

            auto onMsg = juce::MidiMessage::noteOn(1, std::clamp(ne.midiPitch, 0, 127), std::clamp(ne.amplitude, 0.15f, 1.0f));
            onMsg.setTimeStamp(tOn);
            auto offMsg = juce::MidiMessage::noteOff(1, std::clamp(ne.midiPitch, 0, 127));
            offMsg.setTimeStamp(tOff);
            seq.addEvent(onMsg);
            seq.addEvent(offMsg);
        }
    }

    seq.sort();
    seq.updateMatchedPairs();
    return seq;
}

bool MidiExporter::writeMidiFile(const AnalysisResult& result,
                                 MidiClipTrack track,
                                 double exportBpm,
                                 const juce::File& outFile)
{
    auto seq = buildSequence(result, track, exportBpm);
    juce::MidiFile midi;
    midi.setTicksPerQuarterNote(kTicksPerQuarterNote);
    midi.addTrack(seq);

    if (outFile.existsAsFile())
        outFile.deleteFile();

    juce::FileOutputStream stream(outFile);
    if (!stream.openedOk())
        return false;

    return midi.writeTo(stream);
}

} // namespace chordlens
