#include "Check.hpp"
#include "SyntheticSummit.hpp"

#include <zenith/patch/SummitFiles.hpp>

#include <filesystem>

using namespace zenith::patch;
using namespace zenith::test;

namespace {

std::filesystem::path scratch;

ImportedFile import_bytes(const char* name, const Bytes& bytes) {
    const auto path = scratch / name;
    write_file(path, bytes);
    auto imported = import_file(path);
    CHECK(imported);
    return imported ? std::move(imported.value()) : ImportedFile{};
}

// A no-edit import/export must give back every byte and every frame in order, through
// both export routes.
void check_round_trip(const char* name, const Bytes& original, const FileShape expected) {
    const auto imported = import_bytes(name, original);
    CHECK(imported.classification.shape == expected);
    CHECK(imported.document.raw_bytes == original);
    CHECK(frames_cover_all_bytes(imported.document));

    const auto raw_path = scratch / (std::string(name) + ".raw.out");
    const auto frames_path = scratch / (std::string(name) + ".frames.out");
    CHECK(export_unedited(raw_path, imported));
    CHECK(export_frames(frames_path, imported));
    CHECK(read_file(raw_path) == original);
    CHECK(read_file(frames_path) == original);

    auto again = import_file(raw_path);
    CHECK(again);
    if (!again) return;
    CHECK(again.value().document.frames.size() == imported.document.frames.size());
    for (std::size_t index = 0; index < imported.document.frames.size() &&
                                index < again.value().document.frames.size();
         ++index) {
        CHECK(again.value().document.frames[index].bytes == imported.document.frames[index].bytes);
    }
    CHECK(again.value().classification.shape == expected);

    // Exports never overwrite.
    CHECK(!export_unedited(raw_path, imported));
    CHECK(!export_frames(frames_path, imported));
    CHECK(read_file(raw_path) == original);
}

void test_measured_shapes_round_trip() {
    const auto single = synthetic_frame(summit_prefix, single_frame_length, 0x00, 0);
    CHECK(single.size() == 527);
    check_round_trip("single-patch.syx", single, FileShape::summit_single_patch);

    const auto single_bank = synthetic_bank(summit_prefix, 128, single_frame_length, 0x01);
    CHECK(single_bank.size() == 67'456);
    check_round_trip("single-bank.syx", single_bank, FileShape::summit_single_bank);

    const auto multi_bank = synthetic_bank(summit_prefix, 128, multi_frame_length, 0x03);
    CHECK(multi_bank.size() == 132'992);
    check_round_trip("multi-bank.syx", multi_bank, FileShape::summit_multi_bank);

    const auto imported = import_bytes("multi-bank-again.syx", multi_bank);
    CHECK(imported.classification.frame_count == 128);
    CHECK(imported.classification.summit_frame_count == 128);
    CHECK(imported.classification.frame_length == 1039); // not truncated at 527
    CHECK(imported.classification.observed_kind == 0x03);
    CHECK(imported.classification.observed_index_sequential);
    CHECK(imported.document.frames.back().bytes.size() == 1039);
}

void test_header_alone_establishes_neither_type_nor_destination() {
    const auto single = synthetic_frame(summit_prefix, single_frame_length, 0x00, 0);
    const auto bank_frame = synthetic_frame(summit_prefix, single_frame_length, 0x01, 5);
    const auto multi_frame = synthetic_frame(summit_prefix, multi_frame_length, 0x03, 5);
    // The same eight bytes open all three, and the header answer is the same.
    CHECK(std::equal(summit_header.begin(), summit_header.end(), single.begin()));
    CHECK(std::equal(summit_header.begin(), summit_header.end(), bank_frame.begin()));
    CHECK(std::equal(summit_header.begin(), summit_header.end(), multi_frame.begin()));
    CHECK(classify_header(single) == DeviceFamily::summit);
    CHECK(classify_header(bank_frame) == DeviceFamily::summit);
    CHECK(classify_header(multi_frame) == DeviceFamily::summit);
    // Even the bare header is "Summit", with no way to tell what follows.
    CHECK(classify_header(summit_header) == DeviceFamily::summit);
    CHECK(classify_header(std::span(summit_header).first(7)) == DeviceFamily::other);

    // A Summit header on an unmeasured shape is not promoted to a patch type.
    const auto lone_multi = import_bytes("lone-multi.syx", multi_frame);
    CHECK(lone_multi.classification.shape == FileShape::summit_unverified);
    CHECK(!lone_multi.classification.reason.empty());

    // No classification ever names a destination.
    for (const auto* name : {"single-patch.syx", "single-bank.syx", "multi-bank.syx"}) {
        const auto imported = import_file(scratch / name);
        CHECK(imported);
        if (imported) {
            CHECK(imported.value().classification.destination == Destination::not_established);
        }
    }
}

void test_peak_bank_is_rejected() {
    // Same total size, frame count and frame length as a Summit Single bank.
    const auto peak = synthetic_bank(peak_prefix, 128, single_frame_length, 0x01);
    CHECK(peak.size() == 67'456);
    const auto imported = import_bytes("peak-bank.syx", peak);
    CHECK(imported.classification.shape == FileShape::not_summit);
    CHECK(imported.classification.frame_count == 128);
    CHECK(imported.classification.summit_frame_count == 0);
    CHECK(imported.classification.frame_length == 527);
    CHECK(classify_header(imported.document.frames.front().bytes) == DeviceFamily::other);
    // Still preserved byte for byte as a foreign file.
    CHECK(export_unedited(scratch / "peak-bank.out", imported));
    CHECK(read_file(scratch / "peak-bank.out") == peak);
}

void test_content_decides_not_the_file_name() {
    // Two different Single banks; one carries a misleading name.
    const auto first = synthetic_bank(summit_prefix, 128, single_frame_length, 0x01, 1);
    const auto second = synthetic_bank(summit_prefix, 128, single_frame_length, 0x01, 2);
    CHECK(first != second);
    const auto a = import_bytes("Multi Bank A.syx", first);
    const auto b = import_bytes("Peak factory.syx", second);
    CHECK(a.classification.shape == FileShape::summit_single_bank);
    CHECK(b.classification.shape == FileShape::summit_single_bank);
    CHECK(a.document.raw_bytes != b.document.raw_bytes);
}

void test_unsupported_variants_stay_explicit() {
    // Wrong frame count.
    auto shape = import_bytes("bank-127.syx",
                              synthetic_bank(summit_prefix, 127, single_frame_length, 0x01))
                     .classification.shape;
    CHECK(shape == FileShape::summit_unverified);
    // Measured length and count, but byte 8 disagrees with the measured combination.
    shape = import_bytes("bank-kind.syx",
                         synthetic_bank(summit_prefix, 128, single_frame_length, 0x03))
                .classification.shape;
    CHECK(shape == FileShape::summit_unverified);
    shape = import_bytes("single-kind.syx",
                         synthetic_frame(summit_prefix, single_frame_length, 0x01, 0))
                .classification.shape;
    CHECK(shape == FileShape::summit_unverified);
    // Unmeasured frame length.
    shape = import_bytes("odd-length.syx", synthetic_frame(summit_prefix, 600, 0x00, 0))
                .classification.shape;
    CHECK(shape == FileShape::summit_unverified);
    // Frames of both measured lengths in one file.
    auto mixed_lengths = synthetic_bank(summit_prefix, 64, single_frame_length, 0x01);
    const auto tail = synthetic_bank(summit_prefix, 64, multi_frame_length, 0x03);
    mixed_lengths.insert(mixed_lengths.end(), tail.begin(), tail.end());
    const auto lengths = import_bytes("mixed-lengths.syx", mixed_lengths);
    CHECK(lengths.classification.shape == FileShape::summit_unverified);
    CHECK(!lengths.classification.frame_length);

    // Summit and Peak frames together.
    auto mixed = synthetic_bank(summit_prefix, 64, single_frame_length, 0x01);
    const auto peak = synthetic_bank(peak_prefix, 64, single_frame_length, 0x01);
    mixed.insert(mixed.end(), peak.begin(), peak.end());
    const auto devices = import_bytes("mixed-devices.syx", mixed);
    CHECK(devices.classification.shape == FileShape::mixed_devices);
    CHECK(devices.classification.summit_frame_count == 64);
}

void test_damaged_files_are_refused_on_export() {
    auto truncated = synthetic_bank(summit_prefix, 128, single_frame_length, 0x01);
    truncated.resize(truncated.size() - 100);
    const auto cut = import_bytes("truncated.syx", truncated);
    CHECK(cut.classification.shape == FileShape::damaged);
    CHECK(cut.document.raw_bytes == truncated); // the import itself loses nothing
    CHECK(!export_unedited(scratch / "truncated.out", cut));
    CHECK(!export_frames(scratch / "truncated.out", cut));
    CHECK(!std::filesystem::exists(scratch / "truncated.out"));

    // Bytes between frames would vanish in a frame-based export.
    auto stray = synthetic_frame(summit_prefix, single_frame_length, 0x00, 0);
    stray.insert(stray.begin(), {0x01, 0x02});
    const auto with_stray = import_bytes("stray.syx", stray);
    CHECK(with_stray.classification.shape == FileShape::damaged);
    CHECK(!export_unedited(scratch / "stray.out", with_stray));

    const auto empty = import_bytes("empty.syx", {});
    CHECK(empty.classification.shape == FileShape::empty);
    CHECK(!export_unedited(scratch / "empty.out", empty));

    CHECK(!import_file(scratch / "does-not-exist.syx"));
}

} // namespace

int main(int argc, char** argv) {
    scratch = scratch_directory(argc, argv);
    test_measured_shapes_round_trip();
    test_header_alone_establishes_neither_type_nor_destination();
    test_peak_bank_is_rejected();
    test_content_decides_not_the_file_name();
    test_unsupported_variants_stay_explicit();
    test_damaged_files_are_refused_on_export();
    return zenith::test::finish("PatchFileTests");
}
