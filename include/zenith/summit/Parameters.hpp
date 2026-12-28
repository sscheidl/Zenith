#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

// The first three Summit parameters of milestone 1. Addresses and ranges come from
// Novation's published MIDI parameter list; everything the list does not state is an
// open assumption with an identifier (A1, A2, ...) that docs/SOURCES.md explains.
namespace zenith::summit {

enum class ParamId : std::uint8_t {
    filter_resonance,
    filter_frequency,
    lfo1_phase,
};
inline constexpr std::size_t param_count = 3;

enum class AddressKind : std::uint8_t {
    cc,      // one controller, 7 bits
    cc_pair, // two controllers carrying one 8-bit value (split: assumption A1)
    nrpn,    // CC 99/98 selection followed by data entry CC 6 (assumption A2)
};

struct ParamSpec {
    ParamId id;
    std::string_view stable_id; // never changes once published; used for snapshots
    std::string_view name;
    AddressKind kind;
    std::uint8_t first;  // CC number, the pair's first controller, or the NRPN MSB
    std::uint8_t second; // unused for cc, the pair's second controller, or the NRPN LSB
    std::uint16_t min;
    std::uint16_t max;
    std::string_view source;
};

[[nodiscard]] const ParamSpec& spec(ParamId id) noexcept;
[[nodiscard]] std::span<const ParamSpec> all_params() noexcept;
[[nodiscard]] bool in_range(ParamId id, std::uint32_t value) noexcept;

// MIDI controller numbers with a fixed meaning in MIDI 1.0.
inline constexpr std::uint8_t cc_data_entry_msb = 6;
inline constexpr std::uint8_t cc_data_entry_lsb = 38;
inline constexpr std::uint8_t cc_nrpn_lsb = 98;
inline constexpr std::uint8_t cc_nrpn_msb = 99;
inline constexpr std::uint8_t cc_rpn_lsb = 100;
inline constexpr std::uint8_t cc_rpn_msb = 101;

// Assumption A1. The parameter list gives "CC pair 29, 61" with a range of 0-255 and
// does not say how the eight bits are divided. Zenith treats the pair as a MIDI 1.0
// 14-bit controller (61 = 29 + 32) holding a left-aligned 8-bit value: the first
// controller carries the upper seven bits and the second carries the lowest bit in its
// bit 6, so the second controller is 0 or 64. Any other second value is reported and
// not decoded. To be confirmed against a stock Summit in milestone 2.
struct PairBytes {
    std::uint8_t first;
    std::uint8_t second;
};
[[nodiscard]] constexpr PairBytes split_pair(const std::uint16_t value) noexcept {
    return {static_cast<std::uint8_t>((value >> 1) & 0x7f),
            static_cast<std::uint8_t>((value & 1) << 6)};
}
[[nodiscard]] constexpr std::optional<std::uint16_t> join_pair(const std::uint8_t first,
                                                               const std::uint8_t second) noexcept {
    if (first > 0x7f || (second != 0 && second != 64)) return std::nullopt;
    return static_cast<std::uint16_t>((first << 1) | (second >> 6));
}

// One 3-byte control change. A parameter edit is one message (cc), two (cc_pair, first
// controller then second) or three (nrpn: CC 99, CC 98, CC 6).
using ControlChangeBytes = std::array<std::uint8_t, 3>;
struct EncodedEdit {
    std::array<ControlChangeBytes, 3> messages{};
    std::size_t count{};
};
// channel is 0-15. The value must be in range; out-of-range values give count == 0.
[[nodiscard]] EncodedEdit encode_edit(std::uint8_t channel, ParamId id,
                                      std::uint16_t value) noexcept;

} // namespace zenith::summit
