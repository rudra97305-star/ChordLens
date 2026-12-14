// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <JuceHeader.h>
#include "../DSP/MidiExporter.h"
#include "../Plugin/PluginProcessor.h"
#include "Theme.h"

namespace chordlens
{

class MidiDragChip : public juce::Component
{
public:
    MidiDragChip(ChordLensAudioProcessor& processor,
                 MidiClipTrack track,
                 juce::String label,
                 juce::Colour accent)
        : mProcessor(processor)
        , mTrack(track)
        , mLabel(std::move(label))
        , mAccent(accent)
    {
        mTempDir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ChordLensMidiDrag");
    }

    ~MidiDragChip() override = default;

    void setHasData(bool hasData)
    {
        if (mHasData != hasData)
        {
            mHasData = hasData;
            setMouseCursor(hasData ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
            repaint();
        }
    }

    void paint(juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced(0.5f);
        g.setColour(mHasData ? mAccent.withAlpha(0.18f) : ui::kBgCard);
        g.fillRoundedRectangle(r, 12.0f);
        g.setColour(mHasData ? mAccent.withAlpha(0.75f) : ui::kBorder);
        g.drawRoundedRectangle(r, 12.0f, 1.0f);

        // Drag handle dot + text
        const float dotR = 3.5f;
        const float cy = r.getCentreY();
        g.setColour(mHasData ? mAccent : ui::kTextMuted);
        g.fillEllipse(r.getX() + 9.0f, cy - dotR, dotR * 2.0f, dotR * 2.0f);

        g.setColour(mHasData ? ui::kTextPrimary : ui::kTextMuted);
        g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
        g.drawText(mLabel, getLocalBounds().withTrimmedLeft(18), juce::Justification::centredLeft, true);
    }

    void mouseDown(const juce::MouseEvent&) override
    {
        if (!mHasData)
            return;

        if (!mTempDir.isDirectory())
            mTempDir.createDirectory();

        const auto snap = mProcessor.getAnalysisSnapshot();
        juce::String base = juce::String(snap.sourceName).trim();
        if (base.isEmpty())
            base = "ChordLens";

        juce::String suffix = "_Notes.mid";
        if (mTrack == MidiClipTrack::Chords) suffix = "_Chords.mid";
        else if (mTrack == MidiClipTrack::Bass) suffix = "_Bass.mid";

        const juce::File outFile = mTempDir.getChildFile(base + suffix);
        if (mProcessor.writeClipToFile(mTrack, outFile))
        {
            juce::DragAndDropContainer::performExternalDragDropOfFiles({outFile.getFullPathName()}, false, this);
        }
    }

private:
    ChordLensAudioProcessor& mProcessor;
    MidiClipTrack mTrack;
    juce::String mLabel;
    juce::Colour mAccent;
    juce::File mTempDir;
    bool mHasData = false;
};

} // namespace chordlens
