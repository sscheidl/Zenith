#include <zenith/patch/SummitFiles.hpp>

#include <algorithm>

namespace zenith::patch {
namespace {

using taureon::midi::MidiError;
using taureon::midi::MidiErrorCode;
using taureon::midi::Result;
using taureon::sysex::SysExFrameStatus;

struct MeasuredShape {
    FileShape shape;
    std::size_t frames;
    std::size_t length;
    std::uint8_t kind;
};

constexpr std::array<MeasuredShape, 3> measured_shapes{{
    {FileShape::summit_single_patch, 1, single_frame_length, 0x00},
    {FileShape::summit_single_bank, bank_frame_count, single_frame_length, 0x01},
    {FileShape::summit_multi_bank, bank_frame_count, multi_frame_length, 0x03},
}};

} // namespace

DeviceFamily classify_header(const std::span<const std::uint8_t> frame) noexcept {
    return frame.size() >= summit_header.size() &&
                   std::equal(summit_header.begin(), summit_header.end(), frame.begin())
               ? DeviceFamily::summit
               : DeviceFamily::other;
}

bool frames_cover_all_bytes(const taureon::sysex::SyxDocument& document) noexcept {
    std::size_t offset = 0;
    for (const auto& frame : document.frames) {
        if (frame.bytes.size() > document.raw_bytes.size() - offset) return false;
        if (!std::equal(frame.bytes.begin(), frame.bytes.end(),
                        document.raw_bytes.begin() + static_cast<std::ptrdiff_t>(offset))) {
            return false;
        }
        offset += frame.bytes.size();
    }
    return offset == document.raw_bytes.size();
}

FileClassification classify(const taureon::sysex::SyxDocument& document) {
    FileClassification result;
    result.frame_count = document.frames.size();
    if (document.raw_bytes.empty() && document.frames.empty()) {
        result.shape = FileShape::empty;
        result.reason = "no bytes";
        return result;
    }
    if (!document.all_complete()) {
        result.shape = FileShape::damaged;
        result.reason = "incomplete or malformed SysEx frame";
        return result;
    }
    if (!frames_cover_all_bytes(document)) {
        result.shape = FileShape::damaged;
        result.reason = "bytes outside SysEx frames";
        return result;
    }

    const auto& frames = document.frames;
    result.summit_frame_count = static_cast<std::size_t>(
        std::count_if(frames.begin(), frames.end(), [](const auto& frame) {
            return classify_header(frame.bytes) == DeviceFamily::summit;
        }));
    const auto first_length = frames.front().bytes.size();
    if (std::all_of(frames.begin(), frames.end(),
                    [&](const auto& frame) { return frame.bytes.size() == first_length; })) {
        result.frame_length = first_length;
    }
    if (first_length > observed_index_offset && result.frame_length) {
        const auto kind = frames.front().bytes[observed_kind_offset];
        if (std::all_of(frames.begin(), frames.end(), [&](const auto& frame) {
                return frame.bytes[observed_kind_offset] == kind;
            })) {
            result.observed_kind = kind;
        }
        result.observed_index_sequential = true;
        for (std::size_t index = 0; index < frames.size(); ++index) {
            if (frames[index].bytes[observed_index_offset] != (index & 0x7f) || index > 0x7f) {
                result.observed_index_sequential = false;
                break;
            }
        }
    }

    if (result.summit_frame_count == 0) {
        result.shape = FileShape::not_summit;
        result.reason = "no frame carries the Summit header";
        return result;
    }
    if (result.summit_frame_count != frames.size()) {
        result.shape = FileShape::mixed_devices;
        result.reason = "only some frames carry the Summit header";
        return result;
    }
    for (const auto& measured : measured_shapes) {
        if (frames.size() == measured.frames && result.frame_length == measured.length &&
            result.observed_kind == measured.kind) {
            result.shape = measured.shape;
            return result;
        }
    }
    result.shape = FileShape::summit_unverified;
    result.reason = "Summit header, but frame count, frame length and byte 8 match no "
                    "measured file shape";
    return result;
}

taureon::midi::Result<ImportedFile> import_file(const std::filesystem::path& path) {
    auto loaded = taureon::sysex::load_syx_file(path);
    if (!loaded) return Result<ImportedFile>::failure(loaded.error());
    ImportedFile file;
    file.document = std::move(loaded.value());
    file.classification = classify(file.document);
    return Result<ImportedFile>::success(std::move(file));
}

namespace {

std::optional<MidiError> refuse_export(const ImportedFile& file) {
    if (file.classification.shape == FileShape::damaged ||
        file.classification.shape == FileShape::empty) {
        return MidiError{MidiErrorCode::incomplete_data,
                         "refusing to export a damaged or empty file: " +
                             file.classification.reason,
                         {}, std::nullopt};
    }
    return std::nullopt;
}

} // namespace

taureon::midi::Result<void> export_unedited(const std::filesystem::path& path,
                                            const ImportedFile& file) {
    if (auto error = refuse_export(file)) return Result<void>::failure(std::move(*error));
    return taureon::sysex::save_syx_raw(path, file.document, false, false);
}

taureon::midi::Result<void> export_frames(const std::filesystem::path& path,
                                          const ImportedFile& file) {
    if (auto error = refuse_export(file)) return Result<void>::failure(std::move(*error));
    return taureon::sysex::save_syx_frames(path, file.document.frames, false);
}

const char* to_string(const FileShape shape) noexcept {
    switch (shape) {
    case FileShape::summit_single_patch: return "summit-single-patch";
    case FileShape::summit_single_bank: return "summit-single-bank";
    case FileShape::summit_multi_bank: return "summit-multi-bank";
    case FileShape::summit_unverified: return "summit-unverified";
    case FileShape::not_summit: return "not-summit";
    case FileShape::mixed_devices: return "mixed-devices";
    case FileShape::damaged: return "damaged";
    case FileShape::empty: return "empty";
    }
    return "";
}

} // namespace zenith::patch
