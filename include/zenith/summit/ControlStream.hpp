#pragma once

#include <zenith/summit/Parameters.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace zenith::summit {

// Why a control change did not become a parameter value.
enum class StreamNoteKind : std::uint8_t {
    pair_first_replaced,      // a second first-controller arrived before its partner
    pair_second_without_first,
    pair_second_unexpected,   // second controller is neither 0 nor 64 (assumption A1)
    nrpn_data_without_selection,
    nrpn_unknown_address,
    nrpn_data_lsb_ignored,    // CC 38 is not used for these 7-bit values (assumption A2)
    unmapped_controller,
    pending_dropped,          // an unfinished sequence was discarded on request
};

struct StreamNote {
    StreamNoteKind kind{};
    std::uint8_t channel{};
    std::uint8_t controller{};
    std::uint8_t value{};

    bool operator==(const StreamNote&) const = default;
};

struct ControlValue {
    std::uint8_t channel{};
    ParamId param{};
    std::uint16_t value{}; // assembled, not yet checked against the parameter range

    bool operator==(const ControlValue&) const = default;
};

struct ControlResult {
    std::optional<ControlValue> value;
    std::vector<StreamNote> notes;
};

// Turns control changes into parameter values. State is kept per MIDI channel, so
// messages for Part A and Part B may interleave freely without disturbing each other's
// pair or NRPN sequence. An unfinished sequence never produces a value.
class ControlStream {
public:
    [[nodiscard]] ControlResult on_control_change(std::uint8_t channel, std::uint8_t controller,
                                                  std::uint8_t value);
    // Discards every unfinished pair and NRPN selection, e.g. after a part or mode
    // change, a disconnect or reported data loss. Returns one note per discarded item.
    std::vector<StreamNote> drop_pending();
    [[nodiscard]] bool has_pending(std::uint8_t channel) const noexcept;

private:
    struct ChannelState {
        std::optional<std::uint8_t> pair_first; // filter frequency, controller 29
        std::optional<std::uint8_t> nrpn_msb;
        std::optional<std::uint8_t> nrpn_lsb;
    };
    std::array<ChannelState, 16> channels_{};
};

} // namespace zenith::summit
