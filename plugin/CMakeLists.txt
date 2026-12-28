# The Zenith plug-in, still under its spike name and without the real panel: nine host
# parameters, saved state, and a connection to the Summit that only the user switches on.
# It is the one Zenith target besides the tools that links the physical MIDI backend.
#
# JUCE 9.0.7 is dual-licensed; Zenith uses it under AGPLv3 (docs/framework-decision.md).
enable_language(C) # JUCE builds a few C sources
include(FetchContent)

set(ZENITH_JUCE_TAG "9.0.7")
set(ZENITH_JUCE_COMMIT "ae9ad0d7bc5f7a96d11c69b23c1560132aadb99a")
set(ZENITH_JUCE_DIR "" CACHE PATH "Local JUCE checkout at the pinned commit (default: fetch it)")

if(ZENITH_JUCE_DIR)
    set(zenith_juce_source "${ZENITH_JUCE_DIR}")
    add_subdirectory("${ZENITH_JUCE_DIR}" juce EXCLUDE_FROM_ALL)
else()
    FetchContent_Declare(juce
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG "${ZENITH_JUCE_TAG}"
        GIT_SHALLOW TRUE
        EXCLUDE_FROM_ALL)
    FetchContent_MakeAvailable(juce)
    set(zenith_juce_source "${juce_SOURCE_DIR}")
endif()

# A tag can be moved; the commit cannot. Refuse anything but the pinned commit.
find_package(Git REQUIRED)
execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${zenith_juce_source}" rev-parse HEAD
    OUTPUT_VARIABLE zenith_juce_head OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE zenith_juce_result)
if(NOT zenith_juce_result EQUAL 0 OR NOT zenith_juce_head STREQUAL ZENITH_JUCE_COMMIT)
    message(FATAL_ERROR
        "JUCE at ${zenith_juce_source} is ${zenith_juce_head}, expected ${ZENITH_JUCE_COMMIT}")
endif()

juce_add_plugin(ZenithSpike
    VERSION ${PROJECT_VERSION}
    COMPANY_NAME "tAUREON"
    PLUGIN_MANUFACTURER_CODE Taur
    PLUGIN_CODE Zsp1
    FORMATS VST3 Standalone
    PRODUCT_NAME "Zenith Spike"
    DESCRIPTION "Zenith host parameter spike"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Instrument)

target_sources(ZenithSpike PRIVATE ZenithPlugin.cpp)
target_compile_definitions(ZenithSpike PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    # Without this JUCE adds 2,048 "MIDI CC" parameters to pass host controllers in.
    # Zenith's MIDI goes through its own engine, and the host list must stay readable.
    JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS=0)
if(MSVC)
    target_compile_options(ZenithSpike PRIVATE /utf-8)
endif()
target_link_libraries(ZenithSpike
    PRIVATE zenith_app TaureonMidiEngine::WinmmTransport juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
