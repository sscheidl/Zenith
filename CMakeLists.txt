cmake_minimum_required(VERSION 3.25)
project(Zenith VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(cmake/ZenithEngine.cmake)

function(zenith_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX /permissive- /EHsc /utf-8)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
endfunction()

# Local modulation model and its rendering. No MIDI, no engine, no device access.
add_library(zenith_modulation STATIC
    src/modulation/LfoPreview.cpp
    src/modulation/PreviewRender.cpp)
target_include_directories(zenith_modulation PUBLIC include)
zenith_warnings(zenith_modulation)

# Summit meaning on top of the engine's transport interface and MIDI parser.
add_library(zenith_summit STATIC
    src/summit/ControlStream.cpp
    src/summit/Parameters.cpp
    src/summit/SummitSession.cpp)
target_include_directories(zenith_summit PUBLIC include)
target_link_libraries(zenith_summit PUBLIC TaureonMidiEngine::MidiEngine)
zenith_warnings(zenith_summit)

# Offline .syx classification on top of the engine's framing and file handling.
add_library(zenith_patch STATIC
    src/patch/SummitFiles.cpp)
target_include_directories(zenith_patch PUBLIC include)
target_link_libraries(zenith_patch PUBLIC TaureonMidiEngine::MidiEngine)
zenith_warnings(zenith_patch)

# Glue above the session: the one-way feed to the preview and the session script runner.
add_library(zenith_app STATIC
    src/app/HostBridge.cpp
    src/app/HostParams.cpp
    src/app/PreviewFeed.cpp
    src/app/SessionScript.cpp)
target_link_libraries(zenith_app PUBLIC zenith_summit zenith_modulation)
zenith_warnings(zenith_app)

add_executable(zenith_preview apps/zenith_preview.cpp)
target_link_libraries(zenith_preview PRIVATE zenith_modulation)
zenith_warnings(zenith_preview)

# Receive-only capture for hardware sessions. The one program that opens a physical
# port: an input only, with no transmit route and no call to send().
add_executable(zenith_listen apps/zenith_listen.cpp)
target_link_libraries(zenith_listen PRIVATE TaureonMidiEngine::WinmmTransport)
zenith_warnings(zenith_listen)

# Sends a fixed script of control changes and logs the replies. It refuses every other
# message type before a port is opened. Run it only with the owner's approval.
add_executable(zenith_probe apps/zenith_probe.cpp)
target_link_libraries(zenith_probe PRIVATE TaureonMidiEngine::WinmmTransport)
zenith_warnings(zenith_probe)

# Runs a SummitSession on a physical port. Everything it transmits goes through the
# session, so it can send the mapped parameters only; without a set step it opens the
# input alone. Run it only with the owner's approval.
add_executable(zenith_session apps/zenith_session.cpp)
target_link_libraries(zenith_session PRIVATE zenith_app TaureonMidiEngine::WinmmTransport)
zenith_warnings(zenith_session)

# The preview must not be able to write to a device. Keep that a build-time fact:
# neither the model nor the preview program may link anything that can send MIDI.
foreach(offline_target zenith_modulation zenith_preview)
    get_target_property(offline_links ${offline_target} LINK_LIBRARIES)
    foreach(offline_link IN LISTS offline_links)
        if(offline_link AND NOT offline_link STREQUAL "zenith_modulation")
            message(FATAL_ERROR
                "${offline_target} must stay free of MIDI code, but links ${offline_link}")
        endif()
    endforeach()
endforeach()

# No Zenith library may link a physical backend in this milestone; the transport stays
# injected. Checked on the direct link lists of the libraries.
foreach(library_target zenith_summit zenith_patch zenith_app)
    get_target_property(library_links ${library_target} LINK_LIBRARIES)
    foreach(library_link IN LISTS library_links)
        if(library_link MATCHES "Winmm|Wms")
            message(FATAL_ERROR "${library_target} must not link ${library_link}")
        endif()
    endforeach()
endforeach()

# The plug-in needs JUCE, which is large and under AGPLv3. It is off by default so the
# libraries, tools and tests build without it; the preset vs2022-x64-plugin turns it on.
option(ZENITH_BUILD_PLUGIN "Build the JUCE plug-in (fetches JUCE)" OFF)
if(ZENITH_BUILD_PLUGIN)
    add_subdirectory(plugin)
endif()

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
