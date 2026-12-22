cmake_minimum_required(VERSION 3.22)

project(AnythingToDrum VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS version")
if(APPLE)
    enable_language(OBJC OBJCXX)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal binary")
endif()

# The name everyone sees: DAW plugin lists, the window, the installers. Change it here.
# (Not the codes in juce_add_plugin below: DAWs know the plugin by those, so once people use it they
# have to stay the same, whatever it's called.)
set(ATD_PRODUCT_NAME "AnythingToDrum" CACHE STRING "Product name")

option(ATD_BUILD_TESTS "Build the tests and the command line tool" ON)
option(ATD_BUILD_SCREENSHOT "Build the UI test and screenshot tool" OFF)

# JUCE is downloaded automatically. Point ATD_JUCE_PATH at a local checkout to skip the download.
set(ATD_JUCE_PATH "" CACHE PATH "Optional local JUCE checkout")
if(ATD_JUCE_PATH)
    add_subdirectory(${ATD_JUCE_PATH} JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.4
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

set(ATD_DEFINITIONS
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_USE_WINDOWS_MEDIA_FORMAT=1
    JUCE_VST3_CAN_REPLACE_VST2=0
    ATD_VERSION="${PROJECT_VERSION}"
    ATD_PRODUCT_NAME="${ATD_PRODUCT_NAME}")

# The engine, without any UI: reading files, finding moments, making drums.
set(ATD_CORE
    Source/core/SoundAnalyzer.cpp
    Source/core/DrumMaker.cpp
    Source/media/MediaReader.cpp)
if(APPLE)
    list(APPEND ATD_CORE Source/media/MediaReaderMac.mm)
elseif(WIN32)
    list(APPEND ATD_CORE Source/media/MediaReaderWindows.cpp)
endif()

# What every target needs.
function(atd_setup target)
    target_include_directories(${target} PRIVATE Source)
    target_compile_definitions(${target} PUBLIC ${ATD_DEFINITIONS})
    target_link_libraries(${target} PRIVATE juce::juce_audio_formats juce::juce_dsp
                                    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
    if(APPLE)
        target_link_libraries(${target} PRIVATE "-framework AVFoundation" "-framework CoreMedia")
    elseif(WIN32)
        target_link_libraries(${target} PRIVATE mfplat mfreadwrite mfuuid propsys ole32)
    endif()
endfunction()

# Fonts and the FortyVolts logo, built into the plugin.
juce_add_binary_data(AtdAssets SOURCES
    Resources/fonts/Michroma-Regular.ttf
    Resources/fonts/Geist-Light.ttf
    Resources/fonts/Geist-Medium.ttf
    Resources/fonts/GeistMono-Regular.ttf
    Resources/logo/fortyvolts-lockup.svg)

set(ATD_PLUGIN
    ${ATD_CORE}
    Source/engine/PadSampler.cpp
    Source/ui/Look.cpp
    Source/ui/PadTile.cpp
    Source/ui/SoundView.cpp
    Source/ui/ToneView.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

set(ATD_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND ATD_FORMATS AU)
endif()

juce_add_plugin(AnythingToDrum
    COMPANY_NAME "FortyVolts"
    BUNDLE_ID "com.fortyvolts.anythingtodrum"
    PLUGIN_MANUFACTURER_CODE Frtv
    PLUGIN_CODE Atd1
    FORMATS ${ATD_FORMATS}
    PRODUCT_NAME "${ATD_PRODUCT_NAME}"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    MICROPHONE_PERMISSION_ENABLED FALSE
    VST3_CATEGORIES Instrument Drum Sampler
    AU_MAIN_TYPE kAudioUnitType_MusicDevice)
target_sources(AnythingToDrum PRIVATE ${ATD_PLUGIN})
atd_setup(AnythingToDrum)
target_link_libraries(AnythingToDrum
    PRIVATE AtdAssets juce::juce_audio_utils
    PUBLIC juce::juce_recommended_lto_flags)

if(ATD_BUILD_TESTS)
    juce_add_console_app(AtdTool PRODUCT_NAME "AtdTool")
    target_sources(AtdTool PRIVATE tools/AtdTool.cpp Source/engine/PadSampler.cpp ${ATD_CORE})
    atd_setup(AtdTool)

    juce_add_console_app(AtdEngineTest PRODUCT_NAME "AtdEngineTest")
    target_sources(AtdEngineTest PRIVATE tests/EngineTest.cpp Source/engine/PadSampler.cpp ${ATD_CORE})
    atd_setup(AtdEngineTest)
endif()

if(ATD_BUILD_SCREENSHOT)
    juce_add_console_app(AtdPluginTest PRODUCT_NAME "AtdPluginTest")
    target_sources(AtdPluginTest PRIVATE tests/PluginTest.cpp ${ATD_PLUGIN})
    atd_setup(AtdPluginTest)
    target_compile_definitions(AtdPluginTest PRIVATE JucePlugin_Name="${ATD_PRODUCT_NAME}" JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(AtdPluginTest PRIVATE AtdAssets juce::juce_audio_utils)
endif()
