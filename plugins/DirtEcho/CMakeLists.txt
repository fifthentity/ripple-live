cmake_minimum_required(VERSION 3.22)

project(DirtEcho VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS version")

option(DIRTECHO_BUILD_TESTS "Build the standalone DSP tests" ON)

# JUCE: use a local checkout if given (-DJUCE_DIR=/path/to/JUCE), otherwise download it.
if(DEFINED JUCE_DIR)
    add_subdirectory(${JUCE_DIR} ${CMAKE_BINARY_DIR}/JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.9
        GIT_SHALLOW ON)
    FetchContent_MakeAvailable(JUCE)
endif()

set(DIRTECHO_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND DIRTECHO_FORMATS AU)
endif()

juce_add_plugin(DirtEcho
    COMPANY_NAME "Ripple"
    BUNDLE_ID "com.ripple.dirtecho"
    PLUGIN_MANUFACTURER_CODE Rppl
    PLUGIN_CODE Drte
    FORMATS ${DIRTECHO_FORMATS}
    PRODUCT_NAME "Dirt Echo"
    DESCRIPTION "Tape / BBD delay built to be driven hard"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Delay
    AU_MAIN_TYPE kAudioUnitType_Effect)

target_sources(DirtEcho PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

target_compile_definitions(DirtEcho PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(DirtEcho
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

if(DIRTECHO_BUILD_TESTS)
    add_executable(DirtEchoDspTest Tests/DspTest.cpp)
    enable_testing()
    add_test(NAME dsp COMMAND DirtEchoDspTest)
endif()
