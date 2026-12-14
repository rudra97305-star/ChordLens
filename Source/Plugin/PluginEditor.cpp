// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#include "PluginEditor.h"
#include "../DSP/AudioDecoder.h"
#include "../UI/ChordEditorPopup.h"

#include <algorithm>
#include <cmath>

namespace chordlens
{

ChordLensEditor::ChordLensEditor(ChordLensAudioProcessor& processor)
    : AudioProcessorEditor(&processor)
    , mProcessor(processor)
    , mDragChords(processor, MidiClipTrack::Chords, "Chords.mid", ui::kChordGlow)
    , mDragBass(processor, MidiClipTrack::Bass, "Bass.mid", ui::kBassAccent)
    , mDragNotes(processor, MidiClipTrack::Notes, "Notes.mid", ui::kNoteAccent)
{
    setLookAndFeel(&mLnf);
    setSize(1020, 700);
    setResizeLimits(840, 580, 1800, 1200);
    setResizable(true, true);

    // Header Title & Subtitle
    mTitleLabel.setText("ChordLens", juce::dontSendNotification);
    mTitleLabel.setFont(juce::FontOptions(17.0f, juce::Font::bold));
    mTitleLabel.setColour(juce::Label::textColourId, ui::kTextPrimary);
    addAndMakeVisible(mTitleLabel);

    mSubtitleLabel.setText("Drop WAV or MP3 · Offline Basic Pitch + CQT Chords + pYIN Bass", juce::dontSendNotification);
    mSubtitleLabel.setFont(juce::FontOptions(12.0f));
    mSubtitleLabel.setColour(juce::Label::textColourId, ui::kTextSecondary);
    addAndMakeVisible(mSubtitleLabel);

    mLoadButton.onClick = [this]() { openFileChooser(); };
    addAndMakeVisible(mLoadButton);

    mClearButton.onClick = [this]() {
        mErrorDismissed = false;
        mProcessor.clearAll();
    };
    addAndMakeVisible(mClearButton);

    // Segmented view mode buttons
    auto setupModeBtn = [this](juce::TextButton& b, int modeIdx) {
        b.setClickingTogglesState(false);
        b.onClick = [this, modeIdx]() {
            if (auto* p = mProcessor.getAPVTS().getParameter(ParamIds::viewMode))
                p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(modeIdx)));
        };
        addAndMakeVisible(b);
    };
    setupModeBtn(mModeChordsBassBtn, 0);
    setupModeBtn(mModeAllNotesBtn, 1);
    setupModeBtn(mModeChordsOnlyBtn, 2);

    addAndMakeVisible(mDragChords);
    addAndMakeVisible(mDragBass);
    addAndMakeVisible(mDragNotes);

    // Waveform + Chord Timeline
    mWaveformTimeline.onSeek = [this](double t) { mProcessor.getAuditionEngine().seekSeconds(t); };
    mWaveformTimeline.onChordClicked = [this](size_t chordIdx, juce::Rectangle<int> localRect) {
        const auto snap = mProcessor.getAnalysisSnapshot();
        if (chordIdx < snap.editedChords.size())
        {
            auto popup = std::make_unique<ChordEditorPopup>(mProcessor, chordIdx, snap.editedChords[chordIdx]);
            const auto screenRect = mWaveformTimeline.localAreaToGlobal(localRect);
            juce::CallOutBox::launchAsynchronously(std::move(popup), screenRect, nullptr);
        }
    };
    addAndMakeVisible(mWaveformTimeline);

    // Piano Roll
    mPianoRoll.onSeek = [this](double t) { mProcessor.getAuditionEngine().seekSeconds(t); };
    addAndMakeVisible(mPianoRoll);

    // Keyboard
    mKeyboard.onManualKey = [this](int midi, bool on) {
        mProcessor.getAuditionEngine().triggerManualNote(midi, on, midi < 48 ? 1 : 0);
    };
    addAndMakeVisible(mKeyboard);

    // Transport Row
    mLoopBtn.setClickingTogglesState(true);
    addAndMakeVisible(mLoopBtn);
    mLoopAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        mProcessor.getAPVTS(), ParamIds::loopEnabled, mLoopBtn);

    mPlayPauseBtn.setColour(juce::TextButton::buttonColourId, ui::kChordGlow);
    mPlayPauseBtn.setColour(juce::TextButton::textColourOffId, ui::kOnAccentText);
    mPlayPauseBtn.onClick = [this]() {
        auto& eng = mProcessor.getAuditionEngine();
        eng.setPlaying(!eng.isPlaying());
    };
    addAndMakeVisible(mPlayPauseBtn);

    mCurTimeLabel.setText("0:00", juce::dontSendNotification);
    mCurTimeLabel.setColour(juce::Label::textColourId, ui::kTextSecondary);
    mCurTimeLabel.setFont(juce::FontOptions(11.5f));
    mCurTimeLabel.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(mCurTimeLabel);

    mTotalTimeLabel.setText("0:00", juce::dontSendNotification);
    mTotalTimeLabel.setColour(juce::Label::textColourId, ui::kTextSecondary);
    mTotalTimeLabel.setFont(juce::FontOptions(11.5f));
    addAndMakeVisible(mTotalTimeLabel);

    mScrubSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    mScrubSlider.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    mScrubSlider.setRange(0.0, 1.0, 0.0001);
    mScrubSlider.onDragStart = [this]() { mIsScrubbing = true; };
    mScrubSlider.onDragEnd = [this]() { mIsScrubbing = false; };
    mScrubSlider.onValueChange = [this]() {
        if (mIsScrubbing)
        {
            const double dur = mProcessor.getAuditionEngine().getTotalDurationSeconds();
            mProcessor.getAuditionEngine().seekSeconds(mScrubSlider.getValue() * dur);
        }
    };
    addAndMakeVisible(mScrubSlider);

    mMonitorBox.addItemList({"MIDI", "Audio", "Mix"}, 1);
    addAndMakeVisible(mMonitorBox);
    mMonitorAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        mProcessor.getAPVTS(), ParamIds::monitorMode, mMonitorBox);

    mVolLabel.setText("Vol", juce::dontSendNotification);
    mVolLabel.setColour(juce::Label::textColourId, ui::kTextSecondary);
    mVolLabel.setFont(juce::FontOptions(11.5f));
    addAndMakeVisible(mVolLabel);

    mVolumeSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    mVolumeSlider.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    addAndMakeVisible(mVolumeSlider);
    mVolAtt = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        mProcessor.getAPVTS(), ParamIds::volume, mVolumeSlider);

    // DSP Controls Row
    auto initLbl = [this](juce::Label& l, const char* txt) {
        l.setText(txt, juce::dontSendNotification);
        l.setColour(juce::Label::textColourId, ui::kTextSecondary);
        l.setFont(juce::FontOptions(11.5f));
        addAndMakeVisible(l);
    };

    initLbl(mSensLabel, "Sens");
    mSensitivitySlider.setSliderStyle(juce::Slider::LinearHorizontal);
    mSensitivitySlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 40, 20);
    addAndMakeVisible(mSensitivitySlider);
    mSensAtt = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        mProcessor.getAPVTS(), ParamIds::noteSensitivity, mSensitivitySlider);

    initLbl(mSplitLabel, "Split");
    mSplitSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    mSplitSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 40, 20);
    addAndMakeVisible(mSplitSlider);
    mSplitAtt = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        mProcessor.getAPVTS(), ParamIds::splitSensitivity, mSplitSlider);

    initLbl(mMinLenLabel, "Min ms");
    mMinLengthSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    mMinLengthSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 40, 20);
    addAndMakeVisible(mMinLengthSlider);
    mMinLenAtt = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        mProcessor.getAPVTS(), ParamIds::minNoteLengthMs, mMinLengthSlider);

    addAndMakeVisible(mDrumFilterBtn);
    mDrumFilterAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        mProcessor.getAPVTS(), ParamIds::drumFilter, mDrumFilterBtn);

    initLbl(mQuantLabel, "Quant");
    mQuantizeBox.addItemList({"Off", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"}, 1);
    addAndMakeVisible(mQuantizeBox);
    mQuantAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        mProcessor.getAPVTS(), ParamIds::quantize, mQuantizeBox);

    addAndMakeVisible(mKeyLockBtn);
    mKeyLockAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        mProcessor.getAPVTS(), ParamIds::keyLock, mKeyLockBtn);

    mKeyRootBox.addItemList({"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"}, 1);
    addAndMakeVisible(mKeyRootBox);
    mKeyRootAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        mProcessor.getAPVTS(), ParamIds::keyLockRoot, mKeyRootBox);

    mKeyScaleBox.addItemList({"Major", "Minor"}, 1);
    addAndMakeVisible(mKeyScaleBox);
    mKeyScaleAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        mProcessor.getAPVTS(), ParamIds::keyLockScale, mKeyScaleBox);

    addAndMakeVisible(mManualBpmBtn);
    mManualBpmAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        mProcessor.getAPVTS(), ParamIds::manualBpmEnabled, mManualBpmBtn);

    mBpmSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    mBpmSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 46, 20);
    addAndMakeVisible(mBpmSlider);
    mBpmAtt = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        mProcessor.getAPVTS(), ParamIds::manualBpm, mBpmSlider);

    auto scaleBpm = [this](double factor) {
        if (auto* p = mProcessor.getAPVTS().getParameter(ParamIds::manualBpm))
        {
            const double cur = mProcessor.getActiveBpm();
            const float next = static_cast<float>(std::clamp(cur * factor, 30.0, 260.0));
            if (auto* en = mProcessor.getAPVTS().getParameter(ParamIds::manualBpmEnabled))
                en->setValueNotifyingHost(1.0f);
            p->setValueNotifyingHost(p->convertTo0to1(next));
        }
    };
    mHalfBpmBtn.onClick = [scaleBpm]() { scaleBpm(0.5); };
    mDoubleBpmBtn.onClick = [scaleBpm]() { scaleBpm(2.0); };
    addAndMakeVisible(mHalfBpmBtn);
    addAndMakeVisible(mDoubleBpmBtn);

    mCancelBtn.setColour(juce::TextButton::buttonColourId, ui::kDanger.withAlpha(0.4f));
    mCancelBtn.onClick = [this]() { mProcessor.cancelAnalysis(); };
    addChildComponent(mCancelBtn);

    mDismissErrBtn.onClick = [this]() {
        mErrorDismissed = true;
        repaint();
    };
    addChildComponent(mDismissErrBtn);

    refreshAnalysisData();
    startTimerHz(30);
}

ChordLensEditor::~ChordLensEditor()
{
    stopTimer();
    setLookAndFeel(nullptr);
}

void ChordLensEditor::openFileChooser()
{
    mFileChooser = std::make_shared<juce::FileChooser>(
        "Select WAV or MP3 Audio File", juce::File {}, "*.wav;*.mp3;*.aiff;*.aif;*.flac;*.ogg", true, false, this);

    mFileChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this](const juce::FileChooser& fc) {
                                  if (!fc.getResults().isEmpty())
                                  {
                                      mErrorDismissed = false;
                                      mProcessor.loadAudioFileAsync(fc.getResult());
                                  }
                              });
}

bool ChordLensEditor::isInterestedInFileDrag(const juce::StringArray& files)
{
    if (files.isEmpty())
        return false;
    const juce::File f(files[0]);
    for (const auto& ext : AudioDecoder::getSupportedExtensions())
    {
        if (f.getFileExtension().equalsIgnoreCase(ext))
            return true;
    }
    return false;
}

void ChordLensEditor::fileDragEnter(const juce::StringArray&, int, int)
{
    mIsFileDraggedOver = true;
    repaint();
}

void ChordLensEditor::fileDragExit(const juce::StringArray&)
{
    mIsFileDraggedOver = false;
    repaint();
}

void ChordLensEditor::filesDropped(const juce::StringArray& files, int, int)
{
    mIsFileDraggedOver = false;
    if (!files.isEmpty())
    {
        mErrorDismissed = false;
        mProcessor.loadAudioFileAsync(juce::File(files[0]));
    }
    repaint();
}

void ChordLensEditor::updateActiveNotePills(const ActivePlaybackNotes& active)
{
    mActivePills.clear();
    auto addList = [&](const std::vector<int>& notes, juce::Colour col) {
        std::vector<int> uniq = notes;
        std::sort(uniq.begin(), uniq.end());
        uniq.erase(std::unique(uniq.begin(), uniq.end()), uniq.end());
        for (int n : uniq)
        {
            if (mActivePills.size() < 10)
                mActivePills.emplace_back(midiNoteName(n), col);
        }
    };
    addList(active.chordNotes, ui::kChordGlow);
    addList(active.bassNotes, ui::kBassAccent);
    addList(active.melodicNotes, ui::kNoteAccent);
}

void ChordLensEditor::refreshAnalysisData()
{
    const auto snap = mProcessor.getAnalysisSnapshot();
    const auto peaks = mProcessor.getWaveformPeaksCopy();
    const double activeBpm = mProcessor.getActiveBpm();
    const int viewModeInt = static_cast<int>(mProcessor.getAPVTS().getRawParameterValue(ParamIds::viewMode)->load());
    const auto viewMode = static_cast<AuditionViewMode>(viewModeInt);

    auto highlightMode = [&](juce::TextButton& b, bool active) {
        b.setColour(juce::TextButton::buttonColourId, active ? ui::kChordFill : ui::kBgCard);
        b.setColour(juce::TextButton::textColourOffId, active ? ui::kChordGlow : ui::kTextSecondary);
    };
    highlightMode(mModeChordsBassBtn, viewModeInt == 0);
    highlightMode(mModeAllNotesBtn, viewModeInt == 1);
    highlightMode(mModeChordsOnlyBtn, viewModeInt == 2);

    if (snap.valid)
    {
        const size_t nChords = snap.displayChords.size();
        const size_t nBass = snap.displayBassNotes.size();
        const size_t nNotes = snap.displayNotes.size();

        mTitleLabel.setText(snap.sourceName.empty() ? "ChordLens" : juce::String(snap.sourceName), juce::dontSendNotification);
        mSubtitleLabel.setText(juce::String(snap.key.getLabel()) + " · " + juce::String(activeBpm, 1) + " BPM · "
                                   + juce::String(nChords) + " chords · " + juce::String(nBass) + " bass · "
                                   + juce::String(nNotes) + " notes",
                               juce::dontSendNotification);

        mModeChordsBassBtn.setButtonText("Chords + Bass (" + juce::String(nChords + nBass) + ")");
        mModeAllNotesBtn.setButtonText("All Notes (" + juce::String(nNotes) + ")");
        mModeChordsOnlyBtn.setButtonText("Chords (" + juce::String(nChords) + ")");

        mTotalTimeLabel.setText(ui::formatTimeMmSs(snap.durationSeconds), juce::dontSendNotification);
        mWaveformTimeline.setData(peaks, snap.displayChords, snap.tempo.beatTimes, snap.durationSeconds);
        mPianoRoll.setData(snap, viewMode, activeBpm);

        mDragChords.setHasData(nChords > 0);
        mDragBass.setHasData(nBass > 0);
        mDragNotes.setHasData(nNotes > 0);
    }
    else
    {
        mTitleLabel.setText("ChordLens", juce::dontSendNotification);
        mSubtitleLabel.setText("Drop WAV or MP3 · Offline Basic Pitch + CQT Chords + pYIN Bass", juce::dontSendNotification);
        mModeChordsBassBtn.setButtonText("Chords + Bass");
        mModeAllNotesBtn.setButtonText("All Notes");
        mModeChordsOnlyBtn.setButtonText("Chords");
        mTotalTimeLabel.setText("0:00", juce::dontSendNotification);
        mWaveformTimeline.setData({}, {}, {}, 0.0);
        mPianoRoll.setData({}, viewMode, 120.0);
        mDragChords.setHasData(false);
        mDragBass.setHasData(false);
        mDragNotes.setHasData(false);
    }
}

void ChordLensEditor::timerCallback()
{
    const uint64_t rev = mProcessor.uiRevision.load(std::memory_order_acquire);
    if (rev != mLastRevision)
    {
        mLastRevision = rev;
        refreshAnalysisData();
    }

    const auto jobState = mProcessor.getJobState();
    mCancelBtn.setVisible(jobState == ChordLensAudioProcessor::JobState::Analyzing);
    mDismissErrBtn.setVisible(jobState == ChordLensAudioProcessor::JobState::Error && !mErrorDismissed);

    auto& eng = mProcessor.getAuditionEngine();
    mPlayPauseBtn.setButtonText(eng.isPlaying() ? "Pause" : "Play");

    const double curTime = eng.getCurrentTimeSeconds();
    const double totalDur = eng.getTotalDurationSeconds();
    mCurTimeLabel.setText(ui::formatTimeMmSs(curTime), juce::dontSendNotification);
    if (!mIsScrubbing)
        mScrubSlider.setValue(totalDur > 0.0 ? std::clamp(curTime / totalDur, 0.0, 1.0) : 0.0, juce::dontSendNotification);

    mWaveformTimeline.setPlayheadTime(curTime);
    mPianoRoll.setPlayheadTime(curTime);

    const auto active = eng.getActiveNotesSnapshot();
    mKeyboard.setActiveNotes(active);
    updateActiveNotePills(active);
    repaint();
}

void ChordLensEditor::paint(juce::Graphics& g)
{
    g.fillAll(ui::kBgMain);

    // Top Header Icon Badge (Sonder-inspired sage-mint emblem)
    const juce::Rectangle<float> iconRect(16.0f, 14.0f, 36.0f, 36.0f);
    g.setColour(ui::kChordFill);
    g.fillRoundedRectangle(iconRect, 10.0f);
    g.setColour(ui::kChordAccent.withAlpha(0.75f));
    g.drawRoundedRectangle(iconRect, 10.0f, 1.2f);
    g.setColour(ui::kChordGlow);
    g.fillEllipse(iconRect.reduced(8.0f));
    g.setColour(ui::kOnAccentText);
    g.setFont(juce::FontOptions(13.0f, juce::Font::bold));
    g.drawText(juce::String::charToString(0x266B), iconRect, juce::Justification::centred);

    // Subtle divider lines matching reference layout
    g.setColour(ui::kBorder);
    g.drawHorizontalLine(60, 12.0f, static_cast<float>(getWidth() - 12));

    // Active Note Pills & Legend row (just above keyboard)
    const int pillRowY = mKeyboard.getY() - 32;
    int px = 16;
    for (const auto& pill : mActivePills)
    {
        const int pw = 36;
        juce::Rectangle<float> pr(static_cast<float>(px), static_cast<float>(pillRowY + 4), static_cast<float>(pw), 22.0f);
        g.setColour(pill.second.withAlpha(0.18f));
        g.fillRoundedRectangle(pr, 9.0f);
        g.setColour(pill.second.withAlpha(0.75f));
        g.drawRoundedRectangle(pr, 9.0f, 1.0f);
        g.setColour(ui::kTextPrimary);
        g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
        g.drawText(pill.first, pr, juce::Justification::centred);
        px += pw + 6;
    }

    // Legend on right side of pill row
    auto drawLegend = [&](int rx, const juce::String& label, juce::Colour col) {
        g.setColour(col);
        g.fillEllipse(static_cast<float>(rx), static_cast<float>(pillRowY + 12), 6.0f, 6.0f);
        g.setColour(ui::kTextSecondary);
        g.setFont(juce::FontOptions(11.5f));
        g.drawText(label, rx + 10, pillRowY + 4, 66, 22, juce::Justification::centredLeft);
    };
    const int rightX = getWidth() - 245;
    drawLegend(rightX, "Chords", ui::kChordGlow);
    drawLegend(rightX + 80, "Notes", ui::kNoteAccent);
    drawLegend(rightX + 158, "Bass", ui::kBassAccent);

    // Drag-and-drop highlight border
    if (mIsFileDraggedOver)
    {
        g.setColour(ui::kChordGlow.withAlpha(0.14f));
        g.fillAll();
        g.setColour(ui::kChordGlow);
        g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(4.0f), 10.0f, 2.5f);
    }

    // Background Analysis Progress Overlay
    const auto jobState = mProcessor.getJobState();
    if (jobState == ChordLensAudioProcessor::JobState::Analyzing)
    {
        g.setColour(ui::kBgMain.withAlpha(0.72f));
        g.fillRect(mWaveformTimeline.getBounds().getUnion(mPianoRoll.getBounds()));

        const juce::Rectangle<float> card(
            static_cast<float>(getWidth()) * 0.5f - 210.0f,
            static_cast<float>(getHeight()) * 0.42f - 48.0f,
            420.0f,
            96.0f);
        g.setColour(ui::kBgCard);
        g.fillRoundedRectangle(card, 10.0f);
        g.setColour(ui::kChordAccent);
        g.drawRoundedRectangle(card, 10.0f, 1.5f);

        g.setColour(ui::kTextPrimary);
        g.setFont(juce::FontOptions(13.0f, juce::Font::bold));
        g.drawText(mProcessor.getStatusText(), card.reduced(16.0f, 10.0f).removeFromTop(24.0f), juce::Justification::centredLeft);

        const float prog = std::clamp(mProcessor.getProgress(), 0.0f, 1.0f);
        juce::Rectangle<float> barBg(card.getX() + 16.0f, card.getY() + 44.0f, card.getWidth() - 120.0f, 8.0f);
        g.setColour(ui::kBgPill);
        g.fillRoundedRectangle(barBg, 4.0f);
        juce::ColourGradient pg(ui::kBassAccent, barBg.getX(), barBg.getY(), ui::kChordGlow, barBg.getRight(), barBg.getY(), false);
        g.setGradientFill(pg);
        g.fillRoundedRectangle(barBg.withWidth(barBg.getWidth() * prog), 4.0f);
    }
    else if (jobState == ChordLensAudioProcessor::JobState::Error && !mErrorDismissed)
    {
        const juce::Rectangle<float> errCard(16.0f, 66.0f, static_cast<float>(getWidth() - 32), 34.0f);
        g.setColour(ui::kDanger.withAlpha(0.22f));
        g.fillRoundedRectangle(errCard, 6.0f);
        g.setColour(ui::kDanger.withAlpha(0.8f));
        g.drawRoundedRectangle(errCard, 6.0f, 1.0f);
        g.setColour(ui::kTextPrimary);
        g.setFont(juce::FontOptions(12.5f));
        g.drawText(mProcessor.getErrorText(), errCard.reduced(12.0f, 0.0f).withTrimmedRight(90.0f), juce::Justification::centredLeft);
    }
}

void ChordLensEditor::resized()
{
    auto r = getLocalBounds();

    // Header (60 px)
    auto header = r.removeFromTop(60).reduced(14, 10);
    header.removeFromLeft(46); // Icon badge space

    // Right side of header: 3 MIDI drag chips + View mode pills
    auto rightHeader = header.removeFromRight(585);
    auto dragRow = rightHeader.removeFromRight(265);
    mDragChords.setBounds(dragRow.removeFromLeft(86).reduced(2, 6));
    mDragBass.setBounds(dragRow.removeFromLeft(82).reduced(2, 6));
    mDragNotes.setBounds(dragRow.removeFromLeft(86).reduced(2, 6));

    rightHeader.removeFromRight(8);
    auto modeArea = rightHeader.reduced(0, 5);
    const int mw = modeArea.getWidth() / 3;
    mModeChordsBassBtn.setBounds(modeArea.removeFromLeft(mw).reduced(2, 0));
    mModeAllNotesBtn.setBounds(modeArea.removeFromLeft(mw).reduced(2, 0));
    mModeChordsOnlyBtn.setBounds(modeArea.reduced(2, 0));

    // Left side of header: Title + Load/Clear + Subtitle
    auto loadBtns = header.removeFromRight(154);
    mLoadButton.setBounds(loadBtns.removeFromLeft(98).reduced(2, 6));
    mClearButton.setBounds(loadBtns.reduced(2, 6));

    mTitleLabel.setBounds(header.removeFromTop(21));
    mSubtitleLabel.setBounds(header);

    // Bottom Keyboard (112 px) + Active Note Pill strip (32 px)
    mKeyboard.setBounds(r.removeFromBottom(112).reduced(12, 6));
    r.removeFromBottom(32); // pill + legend space

    // DSP Controls Strip (2 compact 30 px rows)
    auto ctrlRow2 = r.removeFromBottom(30).reduced(14, 2);
    mQuantLabel.setBounds(ctrlRow2.removeFromLeft(42));
    mQuantizeBox.setBounds(ctrlRow2.removeFromLeft(84));
    ctrlRow2.removeFromLeft(14);
    mKeyLockBtn.setBounds(ctrlRow2.removeFromLeft(84));
    mKeyRootBox.setBounds(ctrlRow2.removeFromLeft(56));
    ctrlRow2.removeFromLeft(4);
    mKeyScaleBox.setBounds(ctrlRow2.removeFromLeft(76));
    ctrlRow2.removeFromLeft(16);
    mManualBpmBtn.setBounds(ctrlRow2.removeFromLeft(56));
    mBpmSlider.setBounds(ctrlRow2.removeFromLeft(155));
    ctrlRow2.removeFromLeft(6);
    mHalfBpmBtn.setBounds(ctrlRow2.removeFromLeft(34));
    ctrlRow2.removeFromLeft(4);
    mDoubleBpmBtn.setBounds(ctrlRow2.removeFromLeft(34));

    auto ctrlRow1 = r.removeFromBottom(30).reduced(14, 2);
    mSensLabel.setBounds(ctrlRow1.removeFromLeft(38));
    mSensitivitySlider.setBounds(ctrlRow1.removeFromLeft(160));
    ctrlRow1.removeFromLeft(12);
    mSplitLabel.setBounds(ctrlRow1.removeFromLeft(36));
    mSplitSlider.setBounds(ctrlRow1.removeFromLeft(160));
    ctrlRow1.removeFromLeft(12);
    mMinLenLabel.setBounds(ctrlRow1.removeFromLeft(46));
    mMinLengthSlider.setBounds(ctrlRow1.removeFromLeft(160));
    ctrlRow1.removeFromLeft(16);
    mDrumFilterBtn.setBounds(ctrlRow1.removeFromLeft(170));

    // Transport Row (44 px)
    auto transRow = r.removeFromBottom(44).reduced(14, 6);
    mLoopBtn.setBounds(transRow.removeFromLeft(48).reduced(2, 2));
    transRow.removeFromLeft(4);
    mPlayPauseBtn.setBounds(transRow.removeFromLeft(60).reduced(2, 1));
    transRow.removeFromLeft(8);
    mCurTimeLabel.setBounds(transRow.removeFromLeft(42));

    auto rightTrans = transRow.removeFromRight(220);
    mMonitorBox.setBounds(rightTrans.removeFromLeft(76).reduced(2, 2));
    rightTrans.removeFromLeft(8);
    mVolLabel.setBounds(rightTrans.removeFromLeft(26));
    mVolumeSlider.setBounds(rightTrans);

    mTotalTimeLabel.setBounds(transRow.removeFromRight(44));
    mScrubSlider.setBounds(transRow.reduced(6, 4));

    // Center Visualizers: Waveform + Chord Timeline (top 94 px), Piano Roll (remaining)
    auto center = r.reduced(12, 6);
    mWaveformTimeline.setBounds(center.removeFromTop(92));
    center.removeFromTop(6);
    mPianoRoll.setBounds(center);

    // Overlay buttons
    mCancelBtn.setBounds(getWidth() / 2 + 110, static_cast<int>(getHeight() * 0.42f) - 10, 84, 28);
    mDismissErrBtn.setBounds(getWidth() - 96, 69, 72, 28);
}

} // namespace chordlens
