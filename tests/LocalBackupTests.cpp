// Optional regression against the owner's verified backups (zenith-transfer-evidence.md
// in the L2A case). The files are read where they are and never modified; exports go to
// the scratch directory below the build tree. Without ZENITH_SUMMIT_BACKUP_DIR the test
// exits with 77, which CTest reports as skipped.
#include "Check.hpp"
#include "Sha256.hpp"
#include "SyntheticSummit.hpp"

#include <zenith/patch/SummitFiles.hpp>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

using namespace zenith::patch;
using namespace zenith::test;

namespace {

struct Reference {
    const char* relative_path;
    FileShape shape;
    std::size_t bytes;
    const char* sha256; // empty where the evidence records no hash
};

// Sizes and hashes as recorded on 2026-12-28.
constexpr Reference references[] = {
    {"Single Presets/Crazy Sine.syx", FileShape::summit_single_patch, 527,
     "9faecb1b98bc1926369528263b7cf7e9c9bfc7291a822f5e3bc38280d5bb7409"},
    {"Factory Presets/Factory Bank A.syx", FileShape::summit_single_bank, 67'456,
     "ca885f4af8836fc6d5c1bb83211e09535a51354e2e9b71d8c0ca16f07d4af07d"},
    {"ZEN/ZEN BANK.syx", FileShape::summit_single_bank, 67'456,
     "3ea17140427f4e5754027571057a201e1ff669c2c31cb8de521ba34b7b35ae99"},
    {"Factory Presets/Multi Bank A.syx", FileShape::summit_multi_bank, 132'992,
     "9b3b9cf210b639bd39403e4877e95fb8da7311021abaf804c9160215430f5194"},
    {"Factory Presets/FirstWeekPeak.syx", FileShape::not_summit, 67'456, ""},
};

} // namespace

int main(int argc, char** argv) {
    // One read at start-up, before any thread exists; MSVC's deprecation of getenv
    // does not apply to that use.
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    const char* configured = std::getenv("ZENITH_SUMMIT_BACKUP_DIR");
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    if (configured == nullptr || *configured == '\0') {
        std::printf("LocalBackupTests: SKIPPED, ZENITH_SUMMIT_BACKUP_DIR is not set\n");
        return 77;
    }
    const std::filesystem::path root{configured};
    const auto scratch = scratch_directory(argc, argv);

    int index = 0;
    for (const auto& reference : references) {
        const auto source = root / reference.relative_path;
        const auto imported = import_file(source);
        CHECK(imported);
        if (!imported) {
            std::fprintf(stderr, "cannot read %s\n", reference.relative_path);
            continue;
        }
        const auto& file = imported.value();
        const auto& found = file.classification;
        std::printf("%s: %zu bytes, %zu frames, shape %s, byte 8 %s, byte 13 sequential %s\n",
                    reference.relative_path, file.document.raw_bytes.size(), found.frame_count,
                    to_string(found.shape),
                    found.observed_kind ? std::to_string(*found.observed_kind).c_str() : "mixed",
                    found.observed_index_sequential ? "yes" : "no");
        CHECK(found.shape == reference.shape);
        CHECK(file.document.raw_bytes.size() == reference.bytes);
        CHECK(frames_cover_all_bytes(file.document));
        CHECK(found.destination == Destination::not_established);
        if (*reference.sha256 != '\0') {
            CHECK(sha256_hex(file.document.raw_bytes) == reference.sha256);
        }

        const auto raw_out = scratch / (std::to_string(index) + ".raw.syx");
        const auto frames_out = scratch / (std::to_string(index) + ".frames.syx");
        CHECK(export_unedited(raw_out, file));
        CHECK(export_frames(frames_out, file));
        CHECK(read_file(raw_out) == file.document.raw_bytes);
        CHECK(read_file(frames_out) == file.document.raw_bytes);
        const auto again = import_file(raw_out);
        CHECK(again);
        if (again) {
            CHECK(again.value().document.frames == file.document.frames);
        }
        // The source is untouched.
        CHECK(read_file(source) == file.document.raw_bytes);
        ++index;
    }

    // Private preset data must not outlive the test, even in the build tree.
    std::error_code ignored;
    std::filesystem::remove_all(scratch, ignored);
    return zenith::test::finish("LocalBackupTests");
}
