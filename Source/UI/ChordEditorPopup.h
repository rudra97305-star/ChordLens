// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <JuceHeader.h>
#include "../DSP/Types.h"
#include "../Plugin/PluginProcessor.h"
#include "Theme.h"

namespace chordlens
{

class ChordEditorPopup : public juce::Component
{
public:
    ChordEditorPopup(ChordLensAudioProcessor& processor, size_t chordIndex, const ChordEvent& initial)
        : mProcessor(processor)
        , mChordIndex(chordIndex)
        , mInitial(initial)
    {
        setSize(280, 178);

        mTitle.setText("Edit Chord (" + juce::String(initial.getLabel()) + ")", juce::dontSendNotification);
        mTitle.setFont(juce::FontOptions(13.5f, juce::Font::bold));
        mTitle.setColour(juce::Label::textColourId, ui::kTextPrimary);
        addAndMakeVisible(mTitle);

        for (int i = 0; i < 12; ++i)
            mRootBox.addItem(pitchClassName(i), i + 1);
        mRootBox.setSelectedId(std::clamp(initial.rootPitchClass, 0, 11) + 1, juce::dontSendNotification);
        addAndMakeVisible(mRootBox);

        for (int q = 0; q < kNumChordQualities; ++q)
            mQualityBox.addItem(chordQualityDisplayName(static_cast<ChordQuality>(q)), q + 1);
        mQualityBox.setSelectedId(
            initial.isNoChord() ? 1 : static_cast<int>(initial.quality) + 1, juce::dontSendNotification);
        addAndMakeVisible(mQualityBox);

        mBassBox.addItem("Root (no slash)", 1);
        for (int i = 0; i < 12; ++i)
            mBassBox.addItem("/" + juce::String(pitchClassName(i)), i + 2);
        mBassBox.setSelectedId(initial.bassPitchClass >= 0 ? (initial.bassPitchClass + 2) : 1, juce::dontSendNotification);
        addAndMakeVisible(mBassBox);

        auto applyChange = [this]() {
            const int root = mRootBox.getSelectedId() - 1;
            const auto quality = static_cast<ChordQuality>(mQualityBox.getSelectedId() - 1);
            const int bassId = mBassBox.getSelectedId();
            const int bassPc = (bassId <= 1) ? -1 : (bassId - 2);
            mProcessor.updateChord(mChordIndex, root, quality, bassPc);
        };

        mRootBox.onChange = applyChange;
        mQualityBox.onChange = applyChange;
        mBassBox.onChange = applyChange;

        mSplitBtn.setButtonText("Split Half");
        mSplitBtn.onClick = [this]() {
            const double mid = 0.5 * (mInitial.startTime + mInitial.endTime);
            mProcessor.splitChordAt(mChordIndex, mid);
            if (auto* cb = findParentComponentOfClass<juce::CallOutBox>())
                cb->dismiss();
        };
        addAndMakeVisible(mSplitBtn);

        mDeleteBtn.setButtonText("Delete");
        mDeleteBtn.setColour(juce::TextButton::buttonColourId, ui::kDanger.withAlpha(0.35f));
        mDeleteBtn.onClick = [this]() {
            mProcessor.deleteChord(mChordIndex);
            if (auto* cb = findParentComponentOfClass<juce::CallOutBox>())
                cb->dismiss();
        };
        addAndMakeVisible(mDeleteBtn);

        auto setupLbl = [this](juce::Label& l, const char* txt) {
            l.setText(txt, juce::dontSendNotification);
            l.setFont(juce::FontOptions(11.5f));
            l.setColour(juce::Label::textColourId, ui::kTextSecondary);
            addAndMakeVisible(l);
        };
        setupLbl(mRootLbl, "Root");
        setupLbl(mQualLbl, "Quality");
        setupLbl(mBassLbl, "Bass / Inv");
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(ui::kBgCard);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced(10);
        mTitle.setBounds(r.removeFromTop(24));
        r.removeFromTop(6);

        auto row1 = r.removeFromTop(26);
        mRootLbl.setBounds(row1.removeFromLeft(78));
        mRootBox.setBounds(row1);
        r.removeFromTop(6);

        auto row2 = r.removeFromTop(26);
        mQualLbl.setBounds(row2.removeFromLeft(78));
        mQualityBox.setBounds(row2);
        r.removeFromTop(6);

        auto row3 = r.removeFromTop(26);
        mBassLbl.setBounds(row3.removeFromLeft(78));
        mBassBox.setBounds(row3);
        r.removeFromTop(10);

        auto btns = r.removeFromTop(28);
        mSplitBtn.setBounds(btns.removeFromLeft(120));
        btns.removeFromLeft(10);
        mDeleteBtn.setBounds(btns);
    }

private:
    ChordLensAudioProcessor& mProcessor;
    size_t mChordIndex;
    ChordEvent mInitial;

    juce::Label mTitle, mRootLbl, mQualLbl, mBassLbl;
    juce::ComboBox mRootBox, mQualityBox, mBassBox;
    juce::TextButton mSplitBtn, mDeleteBtn;
};

} // namespace chordlens
