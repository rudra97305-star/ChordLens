# ChordLens License & Third-Party Audit

**ChordLens** — Copyright (C) 2026 Rudra Balpande

This project is licensed under the **GNU Affero General Public License v3.0 (AGPL-3.0)**. See [LICENSE](LICENSE) for the full license text and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for required third-party attributions.

## Third-Party Libraries & License Matrix

This table documents every third-party library, SDK, and model asset used in **ChordLens** (compatible with open-source **AGPL-3.0** distribution, plus notes if you ever choose a separate commercial JUCE/VST3 license).

| Component | Version / Source | License | Commercial Use Status | Obligations / Action Required |
|---|---|---|---|---|
| **JUCE** | `8.0.9` (`juce-framework/JUCE`) | Dual: **AGPLv3** or **JUCE 8 Commercial** | **REQUIRES ACTION** | Free **JUCE Starter** tier allows closed-source commercial use up to **$20,000 USD/yr** revenue/funding. Above $20k/yr, purchase **Indie** or **Pro**; otherwise must open-source under AGPLv3. |
| **Steinberg VST3 SDK** (bundled in JUCE 8.0.9) | `VST3_SDK` (Steinberg) | Dual: **Proprietary Steinberg VST3 License** or **GPLv3** | **REQUIRES ACTION** | Closed-source commercial distribution requires signing Steinberg's free **VST3 License Agreement** (or pointing `VST3_SDK` to Steinberg's newer MIT-licensed VST3 SDK 3.8+ if preferred). |
| **Steinberg ASIO SDK** | Excluded (`JUCE_ASIO=0`) | Proprietary (Non-redistributable) | **FLAGGED & EXCLUDED** | Not bundled or enabled (`JUCE_ASIO=0`). Standalone app uses Windows **WASAPI**, avoiding Steinberg ASIO redistribution restrictions. |
| **Spotify Basic Pitch** (model weights & post-processing) | `spotify/basic-pitch` | **Apache-2.0** | **Permitted** | Retain copyright notice (`Copyright 2022 Spotify AB`), include Apache-2.0 license text, and note any file modifications. |
| **NeuralNote v1.1.0 reference** | `DamRsn/NeuralNote` (`v1.1.0`) | **Apache-2.0** | **Permitted** | Note: **NeuralNote v2.x** switched to MuScriptor (**CC BY-NC 4.0**, non-commercial). We strictly exclude v2/MuScriptor and use only v1's Apache-2.0 Basic Pitch architecture. |
| **ONNX Runtime** | `v1.14.1-neuralnote.1` (`libonnxruntime-neuralnote` / Microsoft ONNX Runtime) | **MIT** | **Permitted** | Include MIT copyright & permission notice. Static library linked (`onnxruntime.lib`) — no external DLL required in FL Studio's VST3 folder. |
| **RTNeural** | `2ca066e` (`jatinchowdhury18/RTNeural`) | **BSD-3-Clause** | **Permitted** | Include BSD-3-Clause copyright & disclaimer; do not use author names for endorsement. |
| **nlohmann/json** (bundled via RTNeural) | `nlohmann/json` | **MIT** | **Permitted** | Include MIT copyright & permission notice. |
| **minimp3** | `lieff/minimp3` | **CC0 1.0 Universal** (Public Domain) | **Permitted** | No attribution required (public domain). Used for MP3 decoding with Unicode-safe buffer loading. |
| **FLAC & Ogg/Vorbis** (via JUCE `juce_audio_formats`) | Bundled in JUCE | **BSD-3-Clause** | **Permitted** | Retain BSD-3-Clause notices (covered in `THIRD_PARTY_NOTICES.md`). |
| **Custom DSP & Plugin Code** (CQT, Chroma, HMM/Viterbi Chords, pYIN Bass + 808 slides, Krumhansl-Schmuckler Key, Spectral Flux + DP Beat Tracker, UI/Plugin) | Authored in `Source/` | **AGPL-3.0** (Copyright (C) 2026 Rudra Balpande) | **Open Source (AGPL-3.0)** | Original project code licensed under GNU AGPL-3.0 to align with JUCE 8 open-source licensing. |

## Flagged Items Before Commercial Release
1. **JUCE 8 Commercial License**: Verify your revenue tier (Starter < $20k/yr, Indie < $200k/yr, Pro unlimited) and register your JUCE license in the JUCE portal before distributing closed-source commercial builds.
2. **Steinberg VST3 License Agreement**: Submit Steinberg's signed VST3 SDK License Agreement (free from Steinberg Developer Portal) OR configure `JUCE_CUSTOM_VST3_SDK` with an MIT-licensed VST3 SDK release before shipping a proprietary `.vst3`.
3. **Apache-2.0 & BSD/MIT Notices**: Ship `LICENSES.md` and `THIRD_PARTY_NOTICES.md` alongside your Windows installer / binary distribution.
