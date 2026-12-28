add_library(zenith_test_support INTERFACE)
target_include_directories(zenith_test_support INTERFACE support)

function(zenith_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE zenith_test_support ${ARGN})
    zenith_warnings(${name})
    # Each test gets its own scratch directory below the build tree, wiped per run.
    add_test(NAME ${name}
        COMMAND ${name} "${CMAKE_CURRENT_BINARY_DIR}/work/$<CONFIG>/${name}")
endfunction()

zenith_test(ControlStreamTests zenith_summit)
zenith_test(SessionTests zenith_summit)
zenith_test(PatchFileTests zenith_patch)
zenith_test(ModulationTests zenith_modulation)
zenith_test(PreviewIntegrationTests zenith_app)
zenith_test(SessionStressTests zenith_summit)
zenith_test(SessionScriptTests zenith_app)
zenith_test(HostParamTests zenith_app)
zenith_test(HostBridgeTests zenith_app)

# The only target that links a physical backend. It never opens a port.
zenith_test(WinmmBoundaryTests zenith_summit TaureonMidiEngine::WinmmTransport)

# Optional check of the owner's verified backups, read in place and never modified.
# Runs only when ZENITH_SUMMIT_BACKUP_DIR names the "Presets" folder; otherwise it is
# reported as skipped. The files themselves are private and never enter this tree.
zenith_test(LocalBackupTests zenith_patch)
set_tests_properties(LocalBackupTests PROPERTIES SKIP_RETURN_CODE 77)
