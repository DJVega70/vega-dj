cmake_minimum_required(VERSION 3.22)
project(VegaDJ VERSION 0.1.0)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if (MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

include(FetchContent)

# JUCE 8 - pass -DJUCE_DIR=<your JUCE checkout> to use a local copy, otherwise it is downloaded.
if (DEFINED JUCE_DIR)
    add_subdirectory(${JUCE_DIR} juce_build)
else()
    FetchContent_Declare(juce GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(juce)
endif()

# Rubber Band (GPL) - key lock / key shift time-stretcher, built from its single-file source.
if (DEFINED RUBBERBAND_DIR)
    set(rubberband_SOURCE_DIR ${RUBBERBAND_DIR})
else()
    # (no CMakeLists.txt in the Rubber Band repo, so MakeAvailable only downloads it)
    FetchContent_Declare(rubberband GIT_REPOSITORY https://github.com/breakfastquay/rubberband.git
                         GIT_TAG e4296ac80b1170018a110bc326fd0d45a0eb27d6)
    FetchContent_MakeAvailable(rubberband)
endif()
add_library(rubberband_single STATIC ${rubberband_SOURCE_DIR}/single/RubberBandSingle.cpp)
target_include_directories(rubberband_single PUBLIC ${rubberband_SOURCE_DIR})
if (MSVC)
    target_compile_definitions(rubberband_single PRIVATE _USE_MATH_DEFINES NOMINMAX)
endif()

option(VEGA_ASIO "Build with ASIO support (needs ASIO_SDK_DIR)" OFF)

juce_add_gui_app(VegaDJ
    PRODUCT_NAME "Vega Productions DJ"
    COMPANY_NAME "Vega Productions"
    BUNDLE_ID com.vegaproductions.dj
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Resources/VegaDJ-icon.png"
    NEEDS_CURL FALSE
    NEEDS_WEB_BROWSER FALSE)

target_sources(VegaDJ PRIVATE
    Source/Main.cpp
    Source/Analysis.cpp
    Source/Deck.cpp
    Source/Effects.cpp
    Source/Engine.cpp
    Source/Library.cpp
    Source/Ddj1000.cpp
    Source/DeckView.cpp
    Source/MixerView.cpp
    Source/LibraryView.cpp
    Source/MainComponent.cpp)

target_compile_definitions(VegaDJ PRIVATE
    JUCE_USE_CURL=0
    JUCE_WEB_BROWSER=0
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_USE_FLAC=1
    JUCE_USE_OGGVORBIS=1
    JUCE_USE_WINDOWS_MEDIA_FORMAT=1
    JUCE_APPLICATION_NAME_STRING="Vega Productions DJ"
    JUCE_APPLICATION_VERSION_STRING="${PROJECT_VERSION}")

if (VEGA_ASIO AND WIN32)
    target_include_directories(VegaDJ PRIVATE ${ASIO_SDK_DIR}/common)
    target_compile_definitions(VegaDJ PRIVATE JUCE_ASIO=1)
endif()

target_link_libraries(VegaDJ PRIVATE
    rubberband_single
    juce::juce_audio_basics
    juce::juce_audio_devices
    juce::juce_audio_formats
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_gui_extra
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Headless engine self-test (Linux CI): -DVEGA_TESTS=ON
option(VEGA_TESTS "Build the engine self-test" OFF)
if (VEGA_TESTS)
    juce_add_console_app(VegaDJTest PRODUCT_NAME "VegaDJTest")
    target_sources(VegaDJTest PRIVATE tests/EngineTest.cpp Source/Analysis.cpp Source/Deck.cpp Source/Effects.cpp Source/Engine.cpp)
    target_compile_definitions(VegaDJTest PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 JUCE_USE_MP3AUDIOFORMAT=1)
    target_link_libraries(VegaDJTest PRIVATE rubberband_single juce::juce_audio_basics juce::juce_audio_devices juce::juce_audio_formats
                          juce::juce_dsp juce::juce_recommended_config_flags)
endif()
