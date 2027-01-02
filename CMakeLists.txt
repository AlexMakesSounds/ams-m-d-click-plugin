cmake_minimum_required(VERSION 3.22)
project(AMS_MDClick VERSION 0.2.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(APPLE)
    set(CMAKE_OSX_ARCHITECTURES "x86_64;arm64" CACHE STRING "" FORCE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "" FORCE)
endif()

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.18-security
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

set(MDC_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND MDC_FORMATS AU)
endif()

option(MDC_COPY_AFTER_BUILD "Copy the plugin into your system plugin folder after building" OFF)

juce_add_plugin(AMS_MDClick
    COMPANY_NAME "AMS"
    PLUGIN_MANUFACTURER_CODE Amsx
    PLUGIN_CODE Mdc1
    FORMATS ${MDC_FORMATS}
    PRODUCT_NAME "AMS M-D-Click"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    COPY_PLUGIN_AFTER_BUILD ${MDC_COPY_AFTER_BUILD}
    VST3_CATEGORIES Fx Restoration
    AU_MAIN_TYPE kAudioUnitType_Effect)

target_sources(AMS_MDClick PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginProcessor.h
    Source/PluginEditor.cpp
    Source/PluginEditor.h
    Source/UiComponents.h
    Source/UiSettings.h
    Source/Theme.h
    Source/Theme.cpp
    Source/Dsp.h)

# Same fonts as ShiftForge, built into the plugin (see Fonts/README.txt for their licences)
juce_add_binary_data(MDClickFonts SOURCES
    Fonts/Blanka-Regular.otf
    Fonts/SairaCondensed-Bold.ttf
    Fonts/IBMPlexSans-Regular.ttf
    Fonts/IBMPlexSans-Bold.ttf)
set_target_properties(MDClickFonts PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_compile_definitions(AMS_MDClick PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(AMS_MDClick
    PRIVATE
        MDClickFonts
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Offline DSP test (no JUCE needed):  cmake --build build --target mdc_dsp_test
add_executable(mdc_dsp_test Tests/dsp_test.cpp Source/Dsp.h)
set_target_properties(mdc_dsp_test PROPERTIES EXCLUDE_FROM_ALL TRUE)

# Renders the plugin window to a PNG (used for screenshots):  cmake --build build --target mdc_snapshot
add_executable(mdc_snapshot Tests/snapshot.cpp)
set_target_properties(mdc_snapshot PROPERTIES EXCLUDE_FROM_ALL TRUE)
target_link_libraries(mdc_snapshot PRIVATE AMS_MDClick MDClickFonts juce::juce_audio_utils juce::juce_dsp juce::juce_recommended_config_flags)
target_compile_definitions(mdc_snapshot PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=0)
