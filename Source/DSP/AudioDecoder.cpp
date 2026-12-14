// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#include "AudioDecoder.h"

#include <algorithm>
#include <cmath>

#define MINIMP3_FLOAT_OUTPUT
#define MINIMP3_IMPLEMENTATION
#include "minimp3.h"
#include "minimp3_ex.h"

namespace chordlens
{

namespace
{

bool decodeMp3FromMemory(const juce::File& file,
                         juce::AudioBuffer<float>& outBuffer,
                         double& outSampleRate,
                         std::string& outError)
{
    juce::MemoryBlock fileData;
    if (!file.loadFileAsData(fileData) || fileData.getSize() < 16)
    {
        outError = "Could not read MP3 file bytes (empty or inaccessible).";
        return false;
    }

    mp3dec_t dec;
    mp3dec_file_info_t info {};
    const int res = mp3dec_load_buf(&dec,
                                    static_cast<const uint8_t*>(fileData.getData()),
                                    fileData.getSize(),
                                    &info,
                                    nullptr,
                                    nullptr);

    if (res != 0 || info.buffer == nullptr || info.samples == 0 || info.channels <= 0 || info.hz <= 0)
    {
        if (info.buffer != nullptr)
            std::free(info.buffer);
        outError = "Corrupt or unsupported MP3 stream.";
        return false;
    }

    const size_t totalFrames = info.samples / static_cast<size_t>(info.channels);
    const double duration = static_cast<double>(totalFrames) / static_cast<double>(info.hz);
    if (totalFrames == 0 || duration > AudioDecoder::kMaxDurationSeconds)
    {
        std::free(info.buffer);
        outError = duration > AudioDecoder::kMaxDurationSeconds
                       ? "Audio file exceeds the 45-minute maximum length."
                       : "MP3 contains zero audio frames.";
        return false;
    }

    const int channels = std::min(info.channels, 8);
    const int numFrames = static_cast<int>(totalFrames);
    outBuffer.setSize(channels, numFrames, false, false, true);

    for (int f = 0; f < numFrames; ++f)
    {
        const size_t base = static_cast<size_t>(f) * static_cast<size_t>(info.channels);
        for (int ch = 0; ch < channels; ++ch)
        {
            float s = info.buffer[base + static_cast<size_t>(ch)];
            if (!std::isfinite(s))
                s = 0.0f;
            outBuffer.setSample(ch, f, s);
        }
    }

    outSampleRate = static_cast<double>(info.hz);
    std::free(info.buffer);
    return true;
}

std::unique_ptr<juce::AudioFormatManager> createFormatManager()
{
    auto mgr = std::make_unique<juce::AudioFormatManager>();
    mgr->registerFormat(new juce::WavAudioFormat(), true);
    mgr->registerFormat(new juce::AiffAudioFormat(), false);
    mgr->registerFormat(new juce::FlacAudioFormat(), false);
    mgr->registerFormat(new juce::OggVorbisAudioFormat(), false);
    return mgr;
}

void resampleMonoChunked(const float* inSamples,
                         int numInSamples,
                         double sourceSr,
                         double targetSr,
                         std::vector<float>& outSamples,
                         const std::atomic<bool>* cancelFlag)
{
    if (numInSamples <= 0 || sourceSr <= 0.0 || targetSr <= 0.0)
    {
        outSamples.clear();
        return;
    }

    if (std::abs(sourceSr - targetSr) < 1e-3)
    {
        outSamples.assign(inSamples, inSamples + numInSamples);
        return;
    }

    const double ratio = sourceSr / targetSr;
    const size_t expectedOut = static_cast<size_t>(std::ceil(static_cast<double>(numInSamples) / ratio)) + 16;
    outSamples.resize(expectedOut);

    // Anti-aliasing low-pass filter when downsampling
    std::vector<juce::dsp::IIR::Filter<float>> lpfStages;
    if (targetSr < sourceSr)
    {
        const float cutoff = static_cast<float>(0.45 * targetSr);
        auto coeffs = juce::dsp::FilterDesign<float>::designIIRLowpassHighOrderButterworthMethod(
            cutoff, sourceSr, 4);
        lpfStages.resize(coeffs.size());
        for (size_t i = 0; i < coeffs.size(); ++i)
            lpfStages[i].coefficients = coeffs[static_cast<int>(i)];
    }

    juce::LagrangeInterpolator interpolator;
    interpolator.reset();

    constexpr int kChunkSize = 32768;
    const int baseLatency = static_cast<int>(juce::LagrangeInterpolator::getBaseLatency());
    std::vector<float> workBuf(static_cast<size_t>(kChunkSize + baseLatency * 2 + 16), 0.0f);

    int carry = baseLatency;
    size_t writePos = 0;

    for (int offset = 0; offset < numInSamples; offset += kChunkSize)
    {
        if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_relaxed))
            return;

        const int count = std::min(kChunkSize, numInSamples - offset);
        for (int i = 0; i < count; ++i)
        {
            float s = inSamples[offset + i];
            if (!std::isfinite(s))
                s = 0.0f;
            for (auto& filt : lpfStages)
                s = filt.processSample(s);
            workBuf[static_cast<size_t>(carry + i)] = s;
        }

        const int available = carry + count;
        const int safeAvail = std::max(0, available - baseLatency);
        const int maxOut = static_cast<int>(std::floor(static_cast<double>(safeAvail) / ratio));
        if (maxOut > 0)
        {
            if (writePos + static_cast<size_t>(maxOut) > outSamples.size())
                outSamples.resize(writePos + static_cast<size_t>(maxOut) + 64);

            std::fill(workBuf.begin() + available, workBuf.end(), 0.0f);
            const int used = interpolator.process(ratio, workBuf.data(), outSamples.data() + writePos, maxOut);
            writePos += static_cast<size_t>(maxOut);
            carry = std::max(0, available - used);
            for (int i = 0; i < carry; ++i)
                workBuf[static_cast<size_t>(i)] = workBuf[static_cast<size_t>(used + i)];
        }
        else
        {
            carry = available;
        }
    }

    // Flush remaining tail samples
    if (carry > 0)
    {
        std::fill(workBuf.begin() + carry, workBuf.begin() + carry + baseLatency + 8, 0.0f);
        const int tailOut = static_cast<int>(std::ceil(static_cast<double>(carry) / ratio));
        if (tailOut > 0)
        {
            if (writePos + static_cast<size_t>(tailOut) > outSamples.size())
                outSamples.resize(writePos + static_cast<size_t>(tailOut) + 16);
            interpolator.process(ratio, workBuf.data(), outSamples.data() + writePos, tailOut);
            writePos += static_cast<size_t>(tailOut);
        }
    }

    outSamples.resize(writePos);
}

} // namespace

juce::StringArray AudioDecoder::getSupportedExtensions()
{
    return {".wav", ".mp3", ".aiff", ".aif", ".flac", ".ogg"};
}

bool AudioDecoder::decodeFileRaw(const juce::File& file,
                                 juce::AudioBuffer<float>& outBuffer,
                                 double& outSampleRate,
                                 std::string& outError)
{
    if (!file.existsAsFile())
    {
        outError = "Audio file does not exist.";
        return false;
    }

    if (file.getSize() <= 0)
    {
        outError = "Audio file is empty (0 bytes).";
        return false;
    }

    if (file.getFileExtension().equalsIgnoreCase(".mp3"))
        return decodeMp3FromMemory(file, outBuffer, outSampleRate, outError);

    auto mgr = createFormatManager();
    std::unique_ptr<juce::AudioFormatReader> reader(mgr->createReaderFor(file));
    if (!reader)
    {
        outError = "Unsupported or corrupt audio file (expected WAV, MP3, AIFF, FLAC, or OGG).";
        return false;
    }

    if (reader->sampleRate <= 0.0 || reader->sampleRate > 768000.0)
    {
        outError = "Invalid sample rate in audio file header.";
        return false;
    }

    if (reader->numChannels == 0 || reader->numChannels > 64)
    {
        outError = "Invalid channel count in audio file.";
        return false;
    }

    if (reader->lengthInSamples <= 0)
    {
        outError = "Audio file contains zero samples.";
        return false;
    }

    const double durationSec = static_cast<double>(reader->lengthInSamples) / reader->sampleRate;
    if (durationSec > kMaxDurationSeconds)
    {
        outError = "Audio file exceeds the 45-minute maximum length.";
        return false;
    }

    const int numSamples = static_cast<int>(reader->lengthInSamples);
    const int numChannels = static_cast<int>(reader->numChannels);
    outBuffer.setSize(numChannels, numSamples, false, false, true);

    if (!reader->read(&outBuffer, 0, numSamples, 0, true, true))
    {
        outError = "Failed while reading audio samples (file may be truncated or corrupt).";
        return false;
    }

    // Sanitize any NaN / Inf values from corrupt chunks
    for (int ch = 0; ch < numChannels; ++ch)
    {
        float* ptr = outBuffer.getWritePointer(ch);
        for (int i = 0; i < numSamples; ++i)
        {
            if (!std::isfinite(ptr[i]))
                ptr[i] = 0.0f;
        }
    }

    outSampleRate = reader->sampleRate;
    return true;
}

bool AudioDecoder::resampleBuffer(const juce::AudioBuffer<float>& input,
                                  juce::AudioBuffer<float>& output,
                                  double sourceSampleRate,
                                  double targetSampleRate,
                                  const std::atomic<bool>* cancelFlag)
{
    if (input.getNumSamples() == 0 || input.getNumChannels() == 0 || sourceSampleRate <= 0.0 || targetSampleRate <= 0.0)
    {
        output.setSize(0, 0);
        return false;
    }

    if (std::abs(sourceSampleRate - targetSampleRate) < 1e-3)
    {
        output.makeCopyOf(input);
        return true;
    }

    const int numChannels = input.getNumChannels();
    const int numSamples = input.getNumSamples();
    std::vector<float> tmp;
    int outLen = 0;

    for (int ch = 0; ch < numChannels; ++ch)
    {
        if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_relaxed))
            return false;

        resampleMonoChunked(input.getReadPointer(ch), numSamples, sourceSampleRate, targetSampleRate, tmp, cancelFlag);
        if (ch == 0)
        {
            outLen = static_cast<int>(tmp.size());
            output.setSize(numChannels, outLen, false, false, true);
        }
        const int copyLen = std::min(outLen, static_cast<int>(tmp.size()));
        if (copyLen > 0)
            std::copy_n(tmp.data(), copyLen, output.getWritePointer(ch));
    }

    return true;
}

std::vector<float> AudioDecoder::downmixAndResampleToMono(const juce::AudioBuffer<float>& input,
                                                          double sourceSampleRate,
                                                          double targetSampleRate,
                                                          const std::atomic<bool>* cancelFlag)
{
    const int numSamples = input.getNumSamples();
    const int numChannels = input.getNumChannels();
    if (numSamples <= 0 || numChannels <= 0)
        return {};

    std::vector<float> mono(static_cast<size_t>(numSamples), 0.0f);
    const float invCh = 1.0f / static_cast<float>(numChannels);
    for (int ch = 0; ch < numChannels; ++ch)
    {
        const float* src = input.getReadPointer(ch);
        for (int i = 0; i < numSamples; ++i)
            mono[static_cast<size_t>(i)] += src[i] * invCh;
    }

    std::vector<float> resampled;
    resampleMonoChunked(mono.data(), numSamples, sourceSampleRate, targetSampleRate, resampled, cancelFlag);
    return resampled;
}

bool AudioDecoder::isBufferSilent(const float* samples, size_t numSamples)
{
    if (samples == nullptr || numSamples == 0)
        return true;

    double sumSq = 0.0;
    float peak = 0.0f;
    for (size_t i = 0; i < numSamples; ++i)
    {
        const float s = samples[i];
        const float absS = std::abs(s);
        if (absS > peak)
            peak = absS;
        sumSq += static_cast<double>(s) * static_cast<double>(s);
    }

    const double rms = std::sqrt(sumSq / static_cast<double>(numSamples));
    return (rms < 1.0e-5) && (peak < 1.0e-4f);
}

DecodedAudio AudioDecoder::loadAndPrepare(const juce::File& file,
                                          const std::atomic<bool>& cancelFlag,
                                          const ProgressCallback& progress)
{
    DecodedAudio result;
    result.fileName = file.getFileNameWithoutExtension().toStdString();

    if (progress)
        progress(0.02f, "Decoding audio file...");

    if (cancelFlag.load(std::memory_order_relaxed))
    {
        result.cancelled = true;
        return result;
    }

    if (!decodeFileRaw(file, result.sourceBuffer, result.sourceSampleRate, result.errorMessage))
        return result;

    if (cancelFlag.load(std::memory_order_relaxed))
    {
        result.cancelled = true;
        return result;
    }

    if (progress)
        progress(0.08f, "Resampling to 22.05 kHz...");

    result.monoAnalysis =
        downmixAndResampleToMono(result.sourceBuffer, result.sourceSampleRate, kAnalysisSampleRate, &cancelFlag);

    if (cancelFlag.load(std::memory_order_relaxed))
    {
        result.cancelled = true;
        return result;
    }

    if (result.monoAnalysis.empty())
    {
        result.errorMessage = "Resampling produced zero samples.";
        return result;
    }

    result.durationSeconds = static_cast<double>(result.monoAnalysis.size()) / kAnalysisSampleRate;
    result.isSilent = isBufferSilent(result.monoAnalysis.data(), result.monoAnalysis.size());
    if (result.isSilent)
    {
        result.errorMessage = "Audio file is silent (no measurable signal).";
        return result;
    }

    result.success = true;
    return result;
}

} // namespace chordlens
