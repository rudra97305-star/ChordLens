// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <JuceHeader.h>
#include "../Plugin/PluginProcessor.h"
#include "../UI/MidiDragChip.h"
#include "../UI/PianoKeyboardComponent.h"
#include "../UI/PianoRollComponent.h"
#include "../UI/Theme.h"
#include "../UI/WaveformTimelineComponent.h"

namespace chordlens
{

class ChordLensEditor : public juce::AudioProcessorEditor,
                        public juce::FileDragAndDropTarget,
                        public juce::DragAndDropContainer,
                        private juce::Timer
{
public:
    explicit ChordLensEditor(ChordLensAudioProcessor& processor);
    ~ChordLensEditor() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray& files, int x, int y) override;
    void fileDragExit(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

private:
    void timerCallback() override;
    void refreshAnalysisData();
    void updateActiveNotePills(const ActivePlaybackNotes& active);
    void openFileChooser();

    ChordLensAudioProcessor& mProcessor;
    ui::DarkLookAndFeel mLnf;

    // Header
    juce::Label mTitleLabel;
    juce::Label mSubtitleLabel;
    juce::TextButton mLoadButton {"Load WAV / MP3"};
    juce::TextButton mClearButton {"Clear"};

    // Segmented view mode toggles (inspired by screenshot top-right pill)
    juce::TextButton mModeChordsBassBtn {"Chords + Bass"};
    juce::TextButton mModeAllNotesBtn {"All Notes"};
    juce::TextButton mModeChordsOnlyBtn {"Chords Only"};

    // 3 Separate Draggable MIDI Clip Chips for FL Studio
    MidiDragChip mDragChords;
    MidiDragChip mDragBass;
    MidiDragChip mDragNotes;

    // Visualizers
    WaveformTimelineComponent mWaveformTimeline;
    PianoRollComponent mPianoRoll;
    PianoKeyboardComponent mKeyboard;

    // Transport Row
    juce::TextButton mLoopBtn {"Loop"};
    juce::TextButton mPlayPauseBtn {"Play"};
    juce::Label mCurTimeLabel;
    juce::Label mTotalTimeLabel;
    juce::Slider mScrubSlider;
    juce::ComboBox mMonitorBox;
    juce::Slider mVolumeSlider;
    juce::Label mVolLabel;

    // DSP Controls Row
    juce::Label mSensLabel, mSplitLabel, mMinLenLabel, mQuantLabel, mKeyLabel, mBpmLabel;
    juce::Slider mSensitivitySlider, mSplitSlider, mMinLengthSlider;
    juce::ToggleButton mDrumFilterBtn {"Filter Drums"};
    juce::ComboBox mQuantizeBox, mKeyRootBox, mKeyScaleBox;
    juce::ToggleButton mKeyLockBtn {"Key Lock"};
    juce::ToggleButton mManualBpmBtn {"BPM"};
    juce::Slider mBpmSlider;
    juce::TextButton mHalfBpmBtn {"/2"}, mDoubleBpmBtn {"x2"};

    // Progress & Error Overlay
    juce::TextButton mCancelBtn {"Cancel"};
    juce::TextButton mDismissErrBtn {"Dismiss"};

    // APVTS Attachments
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> mSensAtt, mSplitAtt, mMinLenAtt, mVolAtt, mBpmAtt;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> mQuantAtt, mKeyRootAtt, mKeyScaleAtt, mMonitorAtt;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> mKeyLockAtt, mManualBpmAtt, mLoopAtt, mDrumFilterAtt;

    std::shared_ptr<juce::FileChooser> mFileChooser;
    uint64_t mLastRevision = 0;
    bool mIsFileDraggedOver = false;
    bool mIsScrubbing = false;
    bool mErrorDismissed = false;
    ActivePlaybackNotes mLastActiveNotes;
    std::vector<std::pair<juce::String, juce::Colour>> mActivePills;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChordLensEditor)
};

} // namespace chordlens
