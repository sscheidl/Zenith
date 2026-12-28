# The engine is consumed as an installed package, never as a source subdirectory.
# One package version can cover several source states, so the exact Git revision is
# pinned as well. tools/AcquireEngine.ps1 builds that revision and leaves the stamp
# checked here inside the installation prefix.
#
# The Zenith libraries link the Core component only, so none of them can open a
# physical MIDI port. WinMM is requested for two targets: the test WinmmBoundaryTests,
# which lists ports and never opens one, and the tool zenith_listen, which opens one
# input and never sends. WMS is not built.
find_package(TaureonMidiEngine 0.5.0 EXACT CONFIG REQUIRED COMPONENTS Core WinMM)

file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/engine-revision.txt" ZENITH_ENGINE_REVISION LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/engine-revision.txt")

set(engine_stamp "${TaureonMidiEngine_DIR}/ENGINE_REVISION")
if(NOT EXISTS "${engine_stamp}")
    message(FATAL_ERROR
        "The TAUREON MIDI Engine at ${TaureonMidiEngine_DIR} carries no revision stamp. "
        "Build it with tools/AcquireEngine.ps1.")
endif()
file(STRINGS "${engine_stamp}" installed_engine_revision LIMIT_COUNT 1)
if(NOT installed_engine_revision STREQUAL ZENITH_ENGINE_REVISION)
    message(FATAL_ERROR
        "TAUREON MIDI Engine revision mismatch: pinned ${ZENITH_ENGINE_REVISION}, "
        "installed ${installed_engine_revision}.")
endif()
message(STATUS "TAUREON MIDI Engine ${TaureonMidiEngine_VERSION} @ ${ZENITH_ENGINE_REVISION}")
