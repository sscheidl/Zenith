#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <vector>

// Recognition-shaped test data, not device-valid presets: only the header bytes and
// frame sizes follow what was measured. The payload is a marker plus filler. These
// files are disposable build artifacts and must never be sent to hardware.
namespace zenith::test {

using Bytes = std::vector<std::uint8_t>;

inline constexpr std::array<std::uint8_t, 8> summit_prefix{0xf0, 0x00, 0x20, 0x29,
                                                           0x01, 0x11, 0x01, 0x33};
// The product prefix observed in the Peak reference bank.
inline constexpr std::array<std::uint8_t, 8> peak_prefix{0xf0, 0x00, 0x20, 0x29,
                                                         0x01, 0x10, 0x00, 0x7e};

inline Bytes synthetic_frame(const std::array<std::uint8_t, 8>& prefix, const std::size_t length,
                             const std::uint8_t kind, const std::uint8_t index,
                             const std::uint8_t salt = 0) {
    constexpr std::string_view marker = "ZENITH SYNTHETIC TEST DATA - DO NOT SEND";
    Bytes frame(prefix.begin(), prefix.end());
    // Bytes 8-15 as observed: kind, 0, 0, 0, 1, running index, 0, 0.
    for (const std::uint8_t byte : {kind, std::uint8_t{0}, std::uint8_t{0}, std::uint8_t{0},
                                    std::uint8_t{1}, index, std::uint8_t{0}, std::uint8_t{0}}) {
        frame.push_back(byte);
    }
    frame.insert(frame.end(), marker.begin(), marker.end());
    while (frame.size() < length - 1) {
        frame.push_back(static_cast<std::uint8_t>((frame.size() * 37 + index * 11 + salt) % 127));
    }
    frame.push_back(0xf7);
    return frame;
}

inline Bytes synthetic_bank(const std::array<std::uint8_t, 8>& prefix, const std::size_t frames,
                            const std::size_t length, const std::uint8_t kind,
                            const std::uint8_t salt = 0) {
    Bytes bank;
    for (std::size_t index = 0; index < frames; ++index) {
        const auto frame =
            synthetic_frame(prefix, length, kind, static_cast<std::uint8_t>(index & 0x7f), salt);
        bank.insert(bank.end(), frame.begin(), frame.end());
    }
    return bank;
}

inline void write_file(const std::filesystem::path& path, const Bytes& bytes) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
}

inline Bytes read_file(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return Bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
}

} // namespace zenith::test
