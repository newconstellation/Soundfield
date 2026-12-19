include(FetchContent)

# Use a local JUCE checkout with -DSF2_JUCE_PATH=/path/to/JUCE, otherwise fetch the pinned release.
set(SF2_JUCE_PATH "" CACHE PATH "Path to a local JUCE checkout")
set(SF2_JUCE_TAG "9.0.5" CACHE STRING "JUCE release tag to fetch")

if(SF2_JUCE_PATH)
    add_subdirectory(${SF2_JUCE_PATH} ${CMAKE_BINARY_DIR}/JUCE)
else()
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        ${SF2_JUCE_TAG}
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

set(SF2_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND SF2_FORMATS AU)
endif()
# AAX is deferred until there is an Avid developer account (docs/DESIGN.md).

juce_add_plugin(SF2
    COMPANY_NAME "SF2"
    PRODUCT_NAME "SF2"
    BUNDLE_ID "com.sf2.ambisonic"
    # App icon: source art is Resources/icon/SF2-icon.svg (SF2.icns is the full macOS set).
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icon/SF2-icon-1024.png"
    ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icon/SF2-icon-64.png"
    PLUGIN_MANUFACTURER_CODE Sftw
    PLUGIN_CODE Sf2a
    FORMATS ${SF2_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    # macOS gives the standalone app silent input unless it declares why it needs the mic.
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "SF2 needs audio input to decode your ambisonic microphone's capsule signals."
    VST3_CATEGORIES Fx Spatial
    AU_MAIN_TYPE kAudioUnitType_Effect)

# The standalone app has its own window, menus and device strip (Source/standalone).
target_compile_definitions(SF2 PUBLIC JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1)

if(TARGET SF2_Standalone)
    target_sources(SF2_Standalone PRIVATE
        Source/standalone/StandaloneApp.cpp
        Source/standalone/ControlCommands.cpp
        Source/standalone/DeviceBar.cpp
        Source/standalone/Routing.cpp
        Source/standalone/RecorderPanel.cpp
        Source/standalone/PlayerPanel.cpp)
    if(APPLE)
        target_sources(SF2_Standalone PRIVATE Source/standalone/MicPermission_mac.mm Source/standalone/CombinedDevice_mac.mm)
        target_link_libraries(SF2_Standalone PRIVATE "-framework AVFoundation")
    else()
        target_sources(SF2_Standalone PRIVATE Source/standalone/MicPermission_other.cpp Source/standalone/CombinedDevice_other.cpp)
    endif()
    target_link_libraries(SF2_Standalone PRIVATE sf2dsp)
endif()

# JUCE builds its own AppIcon.icns from ICON_BIG/ICON_SMALL with only a few sizes.
# Swap in the full hand-rendered set (16 to 1024 px, @1x and @2x) on macOS, then sign the
# finished bundle ad hoc: macOS only remembers the microphone permission for a signed app.
if(APPLE AND TARGET SF2_Standalone)
    add_custom_command(TARGET SF2_Standalone POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy
            "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icon/SF2.icns"
            "$<TARGET_BUNDLE_CONTENT_DIR:SF2_Standalone>/Resources/AppIcon.icns"
        COMMAND codesign --force --sign - "$<TARGET_BUNDLE_DIR:SF2_Standalone>"
        VERBATIM)
endif()

target_sources(SF2 PRIVATE
    Source/Look.cpp
    Source/PluginEditor.cpp
    Source/MountingView.cpp
    Source/OrientationView.cpp
    Source/PluginProcessor.cpp
    Source/Recorder.cpp
    Source/Player.cpp
    Source/Exporter.cpp
    Source/Parameters.cpp
    Source/Presets.cpp
    Source/PresetBar.cpp)

target_compile_definitions(SF2 PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

if(TARGET sf2sofa)
    target_link_libraries(SF2 PRIVATE sf2sofa)
    target_compile_definitions(SF2 PRIVATE SF2_WITH_SOFA=1)
else()
    target_compile_definitions(SF2 PRIVATE SF2_WITH_SOFA=0)
endif()

target_link_libraries(SF2
    PRIVATE
        sf2dsp
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Developer tool: renders the window to a PNG (tools/Screenshot.cpp). Off by default.
option(SF2_BUILD_DEVTOOLS "Build developer tools" OFF)
if(SF2_BUILD_DEVTOOLS)
    juce_add_console_app(SF2Screenshot PRODUCT_NAME "SF2Screenshot")
    target_sources(SF2Screenshot PRIVATE ${CMAKE_SOURCE_DIR}/tools/Screenshot.cpp)
    target_compile_definitions(SF2Screenshot PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(SF2Screenshot PRIVATE SF2 sf2dsp juce::juce_audio_utils juce::juce_recommended_config_flags)
endif()

# Plug-in level tests (presets, A/B, click-free switching), run by ctest with the DSP tests.
if(SF2_BUILD_TESTS AND TARGET GTest::gtest)
    include(GoogleTest)
    juce_add_console_app(SF2PluginTests PRODUCT_NAME "SF2PluginTests")
    target_sources(SF2PluginTests PRIVATE ${CMAKE_SOURCE_DIR}/tests/PluginTests.cpp)
    target_compile_definitions(SF2PluginTests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(SF2PluginTests PRIVATE SF2 sf2dsp GTest::gtest_main juce::juce_audio_utils juce::juce_recommended_config_flags)
    gtest_discover_tests(SF2PluginTests DISCOVERY_TIMEOUT 60)
endif()
