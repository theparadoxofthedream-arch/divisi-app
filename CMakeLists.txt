cmake_minimum_required(VERSION 3.22)

project(Divisi VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.4
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

# The interface is the exact page served by the Cloudflare worker. CI decodes it into assets/.
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/divisi_ui.html")
    message(FATAL_ERROR "assets/divisi_ui.html missing: run scripts/fetch-ui.ps1 first.")
endif()

juce_add_binary_data(DivisiAssets SOURCES
    assets/divisi_ui.html
    assets/bridge.js)

juce_add_gui_app(Divisi
    PRODUCT_NAME "Divisi"
    COMPANY_NAME "Studio Meridien"
    BUNDLE_ID "be.meridien.divisi"
    VERSION ${PROJECT_VERSION}
    NEEDS_CURL FALSE
    NEEDS_WEBVIEW2 TRUE)

target_sources(Divisi PRIVATE
    Source/Main.cpp
    Source/Engine/Engine.cpp
    Source/UI/Bridge.cpp
    Source/Midi/MidiFile.cpp)

target_compile_definitions(Divisi PRIVATE
    JUCE_WEB_BROWSER=1
    JUCE_USE_WIN_WEBVIEW2=1
    JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
    JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_VST=0
    JUCE_PLUGINHOST_AU=0
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(Divisi PRIVATE
    juce::juce_audio_utils
    juce::juce_audio_devices
    juce::juce_audio_processors
    juce::juce_audio_formats
    juce::juce_gui_extra
    juce::juce_gui_basics
    juce::juce_dsp
    DivisiAssets
    juce::juce_recommended_config_flags)
