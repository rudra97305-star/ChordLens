// Copyright (C) 2026 Rudra Balpande
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <JuceHeader.h>
#include <functional>
#include "../Audio/AuditionEngine.h"

namespace chordlens
{

class PianoKeyboardComponent : public juce::Component
{
public:
    PianoKeyboardComponent();

    void setActiveNotes(const ActivePlaybackNotes& active);

    std::function<void(int midiPitch, bool noteOn)> onManualKey;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

private:
    static constexpr int kStartMidi = 24; // C1
    static constexpr int kEndMidi = 84;   // C6

    static bool isBlackKey(int midi);
    juce::Rectangle<float> getKeyRect(int midi) const;
    int hitTestKey(juce::Point<int> pos) const;

    ActivePlaybackNotes mActive;
    int mPressedKey = -1;
};

} // namespace chordlens
