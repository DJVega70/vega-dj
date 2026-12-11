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
if (APPLE)
    target_link_libraries(rubberband_single PUBLIC "-framework Accelerate")
endif()
if (MSVC)
    target_compile_definitions(rubberband_single PRIVATE _USE_MATH_DEFINES NOMINMAX)
endif()

# Ableton Link (GPLv2+) - tempo / beat sync over the network. Built into its own library (no JUCE headers next to asio).
if (DEFINED LINK_DIR)
    set(link_SOURCE_DIR ${LINK_DIR})
else()
    FetchContent_Declare(link GIT_REPOSITORY https://github.com/Ableton/link.git GIT_TAG Link-4.1.1
                         GIT_SHALLOW TRUE GIT_SUBMODULES "modules/asio-standalone")
    FetchContent_Populate(link)
endif()
include(${link_SOURCE_DIR}/AbletonLinkConfig.cmake)
add_library(vega_link STATIC Source/LinkSync.cpp)
target_link_libraries(vega_link PUBLIC Ableton::Link)
if (WIN32)
    target_compile_definitions(vega_link PRIVATE _WIN32_WINNT=0x0601 NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(vega_link PUBLIC ws2_32 iphlpapi)
    if (MSVC)
        target_compile_options(vega_link PRIVATE /bigobj /EHsc)
    endif()
endif()

# USB export helper (Rust, uses rekordcrate - MPL-2.0) - writes the rekordbox device database for CDJs
option(VEGA_USB_HELPER "Build the USB export helper (needs Rust / cargo)" ON)
find_program(CARGO_EXE cargo)
set(VEGA_CARGO_TARGET "" CACHE STRING "Rust target triple for the USB helper (empty = host), e.g. aarch64-pc-windows-msvc")
if (VEGA_USB_HELPER AND CARGO_EXE)
    set(VEGA_USB_TARGET_DIR ${CMAKE_BINARY_DIR}/usb-export)
    if (VEGA_CARGO_TARGET)
        set(VEGA_USB_EXE ${VEGA_USB_TARGET_DIR}/${VEGA_CARGO_TARGET}/release/VegaUsbExport${CMAKE_EXECUTABLE_SUFFIX})
        set(VEGA_CARGO_TARGET_ARG --target ${VEGA_CARGO_TARGET})
    else()
        set(VEGA_USB_EXE ${VEGA_USB_TARGET_DIR}/release/VegaUsbExport${CMAKE_EXECUTABLE_SUFFIX})
        set(VEGA_CARGO_TARGET_ARG "")
    endif()
    add_custom_target(VegaUsbExport ALL
        COMMAND ${CMAKE_COMMAND} -E env CARGO_TARGET_DIR=${VEGA_USB_TARGET_DIR}
                ${CARGO_EXE} build --release ${VEGA_CARGO_TARGET_ARG} --manifest-path ${CMAKE_CURRENT_SOURCE_DIR}/tools/usb-export/Cargo.toml
        BYPRODUCTS ${VEGA_USB_EXE}
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools/usb-export
        USES_TERMINAL)
    set(VEGA_HAVE_USB_HELPER ON)
else()
    message(WARNING "cargo not found: the USB export helper won't be built (USB export needs VegaUsbExport next to the app)")
endif()

option(VEGA_TEST_PLUGIN "Build the tiny test VST3 (self-tests)" OFF)

option(VEGA_ASIO "Build with ASIO support (needs ASIO_SDK_DIR)" OFF)

juce_add_gui_app(VegaDJ
    PRODUCT_NAME "Vega Productions DJ"
    COMPANY_NAME "Vega Productions"
    BUNDLE_ID com.vegaproductions.dj
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Resources/VegaDJ-icon.png"
    NEEDS_CURL FALSE
    NEEDS_WEB_BROWSER FALSE
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Vega Productions DJ uses audio inputs for recording mixes and the DDJ-1000's inputs.")

target_sources(VegaDJ PRIVATE
    Source/Main.cpp
    Source/WinPerf.cpp
    Source/Analysis.cpp
    Source/Deck.cpp
    Source/Effects.cpp
    Source/Engine.cpp
    Source/CueOut.cpp
    Source/Library.cpp
    Source/Ddj1000.cpp
    Source/DeckView.cpp
    Source/MixerView.cpp
    Source/LibraryView.cpp
    Source/MainComponent.cpp
    Source/Stems.cpp
    Source/Automix.cpp Source/Looper.cpp Source/VstRack.cpp Source/UsbExport.cpp Source/Quality.cpp Source/LibraryTools.cpp Source/ToolsUI.cpp Source/ControllerSkin.cpp Source/MixMarkers.cpp Source/MetaLookup.cpp
    Source/MidiLearn.cpp)

target_compile_definitions(VegaDJ PRIVATE
    JUCE_USE_CURL=0
    JUCE_WEB_BROWSER=0
    JUCE_PLUGINHOST_VST3=1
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

# Inter (SIL Open Font License, see Resources/Fonts/LICENSE-Inter.txt) is embedded as the UI font
juce_add_binary_data(VegaFonts SOURCES Resources/Fonts/Inter-Regular.otf Resources/Fonts/Inter-SemiBold.otf Resources/Logo/vega_logo.svg)

target_link_libraries(VegaDJ PRIVATE
    VegaFonts
    rubberband_single
    vega_link
    juce::juce_audio_basics
    juce::juce_audio_devices
    juce::juce_audio_formats
    juce::juce_audio_utils
    juce::juce_audio_processors
    juce::juce_dsp
    juce::juce_cryptography
    juce::juce_gui_extra
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# ---- AI stems: demucs.cpp (MIT, Demucs v4 in C++) + Eigen (MPL-2.0). Same engine as VEGA FL49.
# The model weights are not bundled; the app downloads them once (shared with FL49).
if (DEFINED DEMUCS_DIR)
    set(demucs_SOURCE_DIR ${DEMUCS_DIR})
else()
    FetchContent_Declare(demucs GIT_REPOSITORY https://github.com/sevagh/demucs.cpp GIT_TAG 4edae497a114de1ccb17ac9b4a2b8fc0144714d7
                         GIT_SUBMODULES "" SOURCE_SUBDIR do-not-add)
    FetchContent_MakeAvailable(demucs)
endif()
if (DEFINED EIGEN_DIR)
    set(VEGA_EIGEN_INCLUDE ${EIGEN_DIR})
else()
    FetchContent_Declare(eigen URL https://gitlab.com/libeigen/eigen/-/archive/dd8c71e62852b2fe429edb6682ac91fd1c578a26/eigen-dd8c71e62852b2fe429edb6682ac91fd1c578a26.tar.gz SOURCE_SUBDIR do-not-add)
    FetchContent_MakeAvailable(eigen)
    set(VEGA_EIGEN_INCLUDE ${eigen_SOURCE_DIR})
endif()
file(GLOB DEMUCS_SOURCES ${demucs_SOURCE_DIR}/src/*.cpp)

# Separation runs in a helper program so a crash / out-of-memory can't stop the music.
# Windows: an AVX2 build (fast) and a generic one; every Eigen file in a helper shares the same flags.
function(vega_stem_variant suffix arch)
    set(lib vega_demucs${suffix})
    add_library(${lib} STATIC ${DEMUCS_SOURCES})
    target_include_directories(${lib} PUBLIC ${demucs_SOURCE_DIR}/src ${VEGA_EIGEN_INCLUDE})
    target_compile_features(${lib} PUBLIC cxx_std_17)
    target_compile_definitions(${lib} PUBLIC NDEBUG EIGEN_NO_DEBUG _USE_MATH_DEFINES)
    set_target_properties(${lib} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if (MSVC)
        target_compile_options(${lib} PUBLIC /O2 /bigobj /EHsc /W0 ${arch})
    else()
        target_compile_options(${lib} PUBLIC -O3 -w ${arch})
    endif()
endfunction()
# ARM64 Windows (Snapdragon): no AVX2 build - Eigen uses NEON there
if (MSVC AND NOT CMAKE_GENERATOR_PLATFORM MATCHES "ARM64" AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "ARM64")
    set(VEGA_X86_WINDOWS ON)
endif()
vega_stem_variant("" "")
if (VEGA_X86_WINDOWS)
    vega_stem_variant("_avx2" "/arch:AVX2")
endif()

function(vega_stem_helper target lib)
    juce_add_console_app(${target} PRODUCT_NAME "${target}")
    target_sources(${target} PRIVATE Source/StemHelper.cpp Source/StemSeparator.cpp Source/WinPerf.cpp)
    target_compile_definitions(${target} PRIVATE JUCE_USE_MP3AUDIOFORMAT=1 JUCE_USE_FLAC=1 JUCE_USE_OGGVORBIS=1 JUCE_USE_WINDOWS_MEDIA_FORMAT=1 JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
    target_link_libraries(${target} PRIVATE ${lib} juce::juce_audio_formats juce::juce_core)
    if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_libraries(${target} PRIVATE "-latomic")
    endif()
    add_dependencies(VegaDJ ${target})
    add_custom_command(TARGET ${target} POST_BUILD COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:VegaDJ>"
                       COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:${target}>" "$<TARGET_FILE_DIR:VegaDJ>")
endfunction()
vega_stem_helper(VegaStemHelper vega_demucs)
if (VEGA_X86_WINDOWS)
    vega_stem_helper(VegaStemHelperAVX2 vega_demucs_avx2)
endif()

# DDJ-1000 direct-USB probe (WinUSB, no Pioneer driver - for Windows on ARM)
if (WIN32)
    add_executable(VegaDdjUsbProbe tools/ddj-usb-probe/main.cpp)
    target_compile_definitions(VegaDdjUsbProbe PRIVATE WINVER=0x0A00 _WIN32_WINNT=0x0A00 UNICODE _UNICODE)
    target_link_libraries(VegaDdjUsbProbe PRIVATE setupapi winusb ole32)
    set_target_properties(VegaDdjUsbProbe PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/VegaDJ_artefacts)
endif()

# Headless engine self-test (Linux CI): -DVEGA_TESTS=ON
option(VEGA_TESTS "Build the engine self-test" OFF)
if (VEGA_TESTS)
    juce_add_console_app(VegaDJTest PRODUCT_NAME "VegaDJTest")
    target_sources(VegaDJTest PRIVATE tests/EngineTest.cpp Source/WinPerf.cpp Source/Analysis.cpp Source/Deck.cpp Source/Effects.cpp Source/Engine.cpp Source/Looper.cpp Source/VstRack.cpp Source/Library.cpp Source/UsbExport.cpp Source/Quality.cpp Source/LibraryTools.cpp Source/MixMarkers.cpp Source/MetaLookup.cpp Source/CueOut.cpp Source/Stems.cpp Source/StemSeparator.cpp)
    target_compile_definitions(VegaDJTest PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 JUCE_USE_MP3AUDIOFORMAT=1 JUCE_USE_OGGVORBIS=1 JUCE_USE_FLAC=1)
    target_link_libraries(VegaDJTest PRIVATE VegaFonts rubberband_single vega_link vega_demucs juce::juce_audio_basics juce::juce_audio_devices juce::juce_audio_formats
                          juce::juce_dsp juce::juce_audio_processors juce::juce_cryptography juce::juce_recommended_config_flags)
    add_dependencies(VegaDJTest VegaTestGain_VST3)
    target_compile_definitions(VegaDJTest PRIVATE VEGA_TEST_VST3="$<GENEX_EVAL:$<TARGET_PROPERTY:VegaTestGain_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>")
endif()

if (VEGA_HAVE_USB_HELPER)
    add_dependencies(VegaDJ VegaUsbExport)
    add_custom_command(TARGET VegaDJ POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy ${VEGA_USB_EXE} "$<TARGET_FILE_DIR:VegaDJ>/")
    if (TARGET VegaDJTest)
        add_dependencies(VegaDJTest VegaUsbExport)
        target_compile_definitions(VegaDJTest PRIVATE VEGA_USB_HELPER_EXE="${VEGA_USB_EXE}")
    endif()
endif()

if (VEGA_TESTS OR VEGA_TEST_PLUGIN)
# tiny VST3 the self-test hosts
juce_add_plugin(VegaTestGain
    PRODUCT_NAME "Vega Test Gain"
    COMPANY_NAME "Vega Productions"
    BUNDLE_ID com.vegaproductions.testgain
    PLUGIN_MANUFACTURER_CODE Vega
    PLUGIN_CODE VtGn
    FORMATS VST3
    IS_SYNTH FALSE NEEDS_MIDI_INPUT FALSE)
target_sources(VegaTestGain PRIVATE tests/TestGainPlugin.cpp)
target_compile_definitions(VegaTestGain PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(VegaTestGain PRIVATE juce::juce_audio_utils juce::juce_recommended_config_flags)
endif()
