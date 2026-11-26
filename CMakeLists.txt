cmake_minimum_required(VERSION 3.22)

# These must be set before project(): macOS 11 and newer, Apple Silicon + Intel in one binary.
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version" FORCE)
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Build architectures" FORCE)

project(Skop VERSION 0.1.0)

set(CMAKE_CXX_STANDARD 17)

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.4
    GIT_SHALLOW ON)
FetchContent_MakeAvailable(JUCE)

juce_add_binary_data(SkopAssets SOURCES
    Resources/logo.png
    Resources/Fonts/InstrumentSans-Regular.ttf
    Resources/Fonts/InstrumentSans-Bold.ttf)

set(SKOP_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

juce_add_plugin(Skop
    COMPANY_NAME "Loop Cult"
    PLUGIN_MANUFACTURER_CODE LpCt
    PLUGIN_CODE Skop
    FORMATS VST3 AU Standalone
    PRODUCT_NAME "Skop"
    BUNDLE_ID com.loopcult.skop
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(Skop PRIVATE ${SKOP_SOURCES})

target_compile_definitions(Skop PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(Skop PRIVATE
    SkopAssets
    juce::juce_audio_utils
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Offline test: cmake --build build --target SkopTest
juce_add_console_app(SkopTest PRODUCT_NAME "SkopTest")
set_target_properties(SkopTest PROPERTIES EXCLUDE_FROM_ALL TRUE)
target_sources(SkopTest PRIVATE Test/SkopTest.cpp ${SKOP_SOURCES})
target_compile_definitions(SkopTest PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(SkopTest PRIVATE
    SkopAssets
    juce::juce_audio_utils
    PUBLIC
    juce::juce_recommended_config_flags)
