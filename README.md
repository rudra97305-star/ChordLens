# ChordLens

**ChordLens** is a JUCE 8 audio plugin (VST3 and Standalone) for audio-to-MIDI chord, bassline, and polyphonic note transcription.

## Features
- **Audio Decoding:** Loads WAV, MP3 (via `minimp3`), FLAC, Ogg/Vorbis, and AIFF files.
- **Polyphonic Note Transcription:** Basic Pitch CNN + feature extraction powered by ONNX Runtime and RTNeural, with drum filtering and sensitivity/split/min-length controls.
- **Chord & Key Analysis:** CQT chroma extraction with HMM/Viterbi chord recognition, key estimation, key-lock quantization, and inline chord editing (update, split, delete).
- **Bass & Tempo Tracking:** pYIN bass tracking with 808 pitch-bend slide detection, plus spectral-flux beat/tempo estimation with manual `/2` and `x2` BPM overrides.
- **Audition & MIDI Export:** Built-in waveform timeline, piano roll, keyboard visualizer, playback auditioning, and separate draggable MIDI clips for **Chords**, **Bass**, and **All Notes**.

## Building from Source

### Prerequisites
- `git`
- `cmake` (>= 3.21)
- C++17 toolchain (Visual Studio 2022 / MSVC on Windows, Xcode on macOS, or GCC/Clang on Linux)

### 1. Clone with Submodules
```bash
git clone --recurse-submodules https://github.com/rudra97305-star/ChordLens.git
cd ChordLens
```

If you already cloned without submodules:
```bash
git submodule update --init --recursive
```

### 2. Fetch ONNX Runtime Static Library
`ThirdParty/onnxruntime` is excluded from Git due to the size of the static library (`onnxruntime.lib`). Download it before running CMake:

**Windows (PowerShell):**
```powershell
.\scripts\setup_onnxruntime.ps1
```

**macOS / Linux:**
```bash
./scripts/setup_onnxruntime.sh
```

### 3. Configure, Build, and Test
**Windows (Developer PowerShell / VS 2022 x64 environment):**
```powershell
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
.\build\ChordLensTests.exe
```

## License
Copyright (C) 2026 Rudra Balpande

This project is licensed under the **GNU Affero General Public License v3.0 (AGPL-3.0)** — see [LICENSE](LICENSE) for the full text.

For third-party library licenses and attributions (JUCE 8, Steinberg VST3 SDK, Spotify Basic Pitch, NeuralNote v1.1.0, ONNX Runtime, RTNeural, and minimp3), see [LICENSES.md](LICENSES.md) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
