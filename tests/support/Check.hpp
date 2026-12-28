#pragma once

#include <cstdio>
#include <filesystem>
#include <string>

// A deliberately small check helper: no test framework is pinned for milestone 1.
namespace zenith::test {

inline int& failures() {
    static int count = 0;
    return count;
}

inline void report(const bool ok, const char* expression, const char* file, const int line) {
    if (ok) return;
    ++failures();
    std::fprintf(stderr, "FAILED %s:%d: %s\n", file, line, expression);
}

inline int finish(const char* name) {
    if (failures() == 0) {
        std::printf("%s: all checks passed\n", name);
        return 0;
    }
    std::fprintf(stderr, "%s: %d check(s) failed\n", name, failures());
    return 1;
}

// A fresh, empty scratch directory named on the command line by CTest.
inline std::filesystem::path scratch_directory(const int argc, char** argv) {
    const std::filesystem::path path =
        argc > 1 ? std::filesystem::path(argv[1])
                 : std::filesystem::temp_directory_path() / "zenith-tests";
    std::error_code ignored;
    std::filesystem::remove_all(path, ignored);
    std::filesystem::create_directories(path);
    return path;
}

} // namespace zenith::test

#define CHECK(expression) \
    ::zenith::test::report(static_cast<bool>(expression), #expression, __FILE__, __LINE__)
