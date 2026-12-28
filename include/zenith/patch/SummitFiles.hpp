#pragma once

#include <taureon/core/midi/Result.hpp>
#include <taureon/core/sysex/SyxFile.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>

// Offline classification and byte-preserving import/export of Summit .syx files.
// Framing and file I/O are the engine's; this layer adds only what was measured on
// 2026-12-28 in the owner's local reference files (zenith-transfer-evidence.md in the
// L2A case). Nothing here decodes patch contents or talks to a device.
namespace zenith::patch {

// The recognition prefix of the engine's Summit profile, fingerprint
// "summit-single-patch-header". Single and Multi frames both start with it.
inline constexpr std::array<std::uint8_t, 8> summit_header{0xf0, 0x00, 0x20, 0x29,
                                                           0x01, 0x11, 0x01, 0x33};

enum class DeviceFamily : std::uint8_t { summit, other };

// What the eight header bytes can establish: the device family, and nothing else.
// There is deliberately no patch type and no destination in this answer.
[[nodiscard]] DeviceFamily classify_header(std::span<const std::uint8_t> frame) noexcept;

// Measured frame lengths, F0 and F7 included.
inline constexpr std::size_t single_frame_length = 527;
inline constexpr std::size_t multi_frame_length = 1039;
inline constexpr std::size_t bank_frame_count = 128;

// Byte 8 as observed in the reference files: 0x00 in the Single patch file, 0x01 in
// every Single bank frame, 0x03 in every Multi bank frame. Its meaning is not
// documented by Novation; Zenith only requires it to agree with a measured shape.
inline constexpr std::size_t observed_kind_offset = 8;
// Byte 13 counts 0..127 through each measured bank. Recorded, never interpreted.
inline constexpr std::size_t observed_index_offset = 13;

enum class FileShape : std::uint8_t {
    summit_single_patch, // 1 frame of 527 bytes, byte 8 = 0x00
    summit_single_bank,  // 128 frames of 527 bytes, byte 8 = 0x01
    summit_multi_bank,   // 128 frames of 1,039 bytes, byte 8 = 0x03
    summit_unverified,   // Summit header, but not one of the measured shapes
    not_summit,          // well-framed, no frame carries the Summit header
    mixed_devices,       // some frames carry the Summit header and some do not
    damaged,             // incomplete or malformed frames, or bytes outside frames
    empty,
};

// Where an import would land in the synth. Novation states that a bank dump is loaded
// back into its original memory location; which bytes carry that location is not
// established, so there is exactly one value.
enum class Destination : std::uint8_t { not_established };

struct FileClassification {
    FileShape shape{FileShape::empty};
    std::size_t frame_count{};
    std::size_t summit_frame_count{};
    std::optional<std::size_t> frame_length;      // set when all frames share one length
    std::optional<std::uint8_t> observed_kind;    // set when all frames share byte 8
    bool observed_index_sequential{};             // byte 13 equals the frame position
    Destination destination{Destination::not_established};
    std::string reason;                           // why the shape is unverified or damaged
};

[[nodiscard]] bool frames_cover_all_bytes(const taureon::sysex::SyxDocument& document) noexcept;
[[nodiscard]] FileClassification classify(const taureon::sysex::SyxDocument& document);

struct ImportedFile {
    taureon::sysex::SyxDocument document;
    FileClassification classification;
};

// Reads a file through the engine and classifies it. A damaged or foreign file still
// imports, with its classification saying so; only I/O errors fail.
[[nodiscard]] taureon::midi::Result<ImportedFile> import_file(const std::filesystem::path& path);

// Writes an unedited import back. Refuses damaged files. Never overwrites: the
// destination must not exist. Two routes that must agree byte for byte:
// the original raw bytes, or the parsed frames in their original order.
[[nodiscard]] taureon::midi::Result<void> export_unedited(const std::filesystem::path& path,
                                                          const ImportedFile& file);
[[nodiscard]] taureon::midi::Result<void> export_frames(const std::filesystem::path& path,
                                                        const ImportedFile& file);

[[nodiscard]] const char* to_string(FileShape shape) noexcept;

} // namespace zenith::patch
