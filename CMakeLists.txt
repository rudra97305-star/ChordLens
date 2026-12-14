# Copyright (C) 2026 Rudra Balpande
# SPDX-License-Identifier: AGPL-3.0-only

cmake_minimum_required(VERSION 3.21)
project(ChordLens VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if (MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif ()

add_subdirectory(ThirdParty/JUCE)
add_subdirectory(ThirdParty/RTNeural)

file(GLOB MODEL_ASSETS
    "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Models/*.json"
    "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Models/*.ort"
)

juce_add_binary_data(ChordLensModelData SOURCES ${MODEL_ASSETS})

add_library(onnxruntime STATIC IMPORTED)
if (WIN32)
    set_property(TARGET onnxruntime APPEND PROPERTY IMPORTED_CONFIGURATIONS RELEASE)
    set_target_properties(onnxruntime PROPERTIES
        IMPORTED_LINK_INTERFACE_LANGUAGES_RELEASE "CXX"
        IMPORTED_LOCATION_RELEASE "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/onnxruntime/lib/onnxruntime.lib"
        MAP_IMPORTED_CONFIG_DEBUG Release
        MAP_IMPORTED_CONFIG_MINSIZEREL Release
        MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release
    )
elseif (APPLE)
    set_target_properties(onnxruntime PROPERTIES
        IMPORTED_LOCATION "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/onnxruntime/lib/libonnxruntime.a"
    )
else ()
    set_target_properties(onnxruntime PROPERTIES
        IMPORTED_LOCATION "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/onnxruntime/lib/libonnxruntime.a"
    )
endif ()

add_library(ChordLensDSP STATIC
    Source/DSP/AudioDecoder.cpp
    Source/DSP/AudioDecoder.h
    Source/DSP/BasicPitchEngine.cpp
    Source/DSP/BasicPitchEngine.h
    Source/DSP/BassTracker.cpp
    Source/DSP/BassTracker.h
    Source/DSP/ChordAnalyzer.cpp
    Source/DSP/ChordAnalyzer.h
    Source/DSP/CqtChroma.cpp
    Source/DSP/CqtChroma.h
    Source/DSP/MidiExporter.cpp
    Source/DSP/MidiExporter.h
    Source/DSP/PostProcessor.cpp
    Source/DSP/PostProcessor.h
    Source/DSP/TempoKeyAnalyzer.cpp
    Source/DSP/TempoKeyAnalyzer.h
    Source/DSP/Types.h
)

target_include_directories(ChordLensDSP PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/Source"
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/onnxruntime/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/RTNeural"
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/minimp3"
)

target_link_libraries(ChordLensDSP PUBLIC
    juce::juce_audio_utils
    juce::juce_dsp
    RTNeural
    onnxruntime
    ChordLensModelData
)

target_compile_definitions(ChordLensDSP PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_ASIO=0
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

# Generate JuceHeader.h via plugin target, and expose it to ChordLensDSP
juce_add_plugin(ChordLens
    COMPANY_NAME "ChordLens"
    BUNDLE_ID "com.chordlens.plugin"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT TRUE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    PLUGIN_MANUFACTURER_CODE ChLn
    PLUGIN_CODE CLns
    FORMATS VST3 Standalone
    PRODUCT_NAME "ChordLens"
)

juce_generate_juce_header(ChordLens)

target_sources(ChordLens PRIVATE
    Source/Audio/AuditionEngine.cpp
    Source/Audio/AuditionEngine.h
    Source/Plugin/PluginEditor.cpp
    Source/Plugin/PluginEditor.h
    Source/Plugin/PluginProcessor.cpp
    Source/Plugin/PluginProcessor.h
    Source/UI/ChordEditorPopup.h
    Source/UI/MidiDragChip.h
    Source/UI/PianoKeyboardComponent.cpp
    Source/UI/PianoKeyboardComponent.h
    Source/UI/PianoRollComponent.cpp
    Source/UI/PianoRollComponent.h
    Source/UI/Theme.h
    Source/UI/WaveformTimelineComponent.cpp
    Source/UI/WaveformTimelineComponent.h
)

# Share generated JuceHeader.h only with plugin target; DSP & Tests include JUCE module headers directly
target_link_libraries(ChordLens PRIVATE
    ChordLensDSP
    juce::juce_recommended_config_flags
)

if (MSVC)
    target_compile_options(ChordLensDSP PRIVATE /W3 /utf-8)
    target_compile_options(ChordLens PRIVATE /W3 /utf-8)
endif ()

enable_testing()
add_executable(ChordLensTests Tests/ChordLensTests.cpp)
target_include_directories(ChordLensTests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/ChordLens_artefacts/JuceLibraryCode")
target_link_libraries(ChordLensTests PRIVATE ChordLens ChordLensDSP)
if (MSVC)
    target_compile_options(ChordLensTests PRIVATE /W3 /utf-8)
endif ()
add_test(NAME ChordLensDSPTests COMMAND ChordLensTests)
