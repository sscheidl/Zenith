#include <zenith/summit/ControlStream.hpp>

namespace zenith::summit {
namespace {

const ParamSpec* find_single_cc(const std::uint8_t controller) noexcept {
    for (const auto& item : all_params()) {
        if (item.kind == AddressKind::cc && item.first == controller) return &item;
    }
    return nullptr;
}

const ParamSpec* find_pair(const std::uint8_t controller, bool& is_first) noexcept {
    for (const auto& item : all_params()) {
        if (item.kind != AddressKind::cc_pair) continue;
        if (item.first == controller) {
            is_first = true;
            return &item;
        }
        if (item.second == controller) {
            is_first = false;
            return &item;
        }
    }
    return nullptr;
}

const ParamSpec* find_nrpn(const std::uint8_t msb, const std::uint8_t lsb) noexcept {
    for (const auto& item : all_params()) {
        if (item.kind == AddressKind::nrpn && item.first == msb && item.second == lsb) {
            return &item;
        }
    }
    return nullptr;
}

} // namespace

ControlResult ControlStream::on_control_change(const std::uint8_t channel,
                                               const std::uint8_t controller,
                                               const std::uint8_t value) {
    ControlResult result;
    if (channel > 15 || controller > 127 || value > 127) return result;
    auto& state = channels_[channel];
    const auto note = [&](const StreamNoteKind kind) {
        result.notes.push_back({kind, channel, controller, value});
    };

    switch (controller) {
    case cc_nrpn_msb:
        state.nrpn_msb = value;
        // MIDI 1.0: 127/127 is the null function and deselects the parameter.
        if (state.nrpn_msb == 127 && state.nrpn_lsb == 127) state.nrpn_msb = state.nrpn_lsb = {};
        return result;
    case cc_nrpn_lsb:
        state.nrpn_lsb = value;
        if (state.nrpn_msb == 127 && state.nrpn_lsb == 127) state.nrpn_msb = state.nrpn_lsb = {};
        return result;
    case cc_rpn_msb:
    case cc_rpn_lsb:
        // Data entry now belongs to a registered parameter, none of which is mapped.
        state.nrpn_msb = state.nrpn_lsb = {};
        return result;
    case cc_data_entry_msb: {
        if (!state.nrpn_msb || !state.nrpn_lsb) {
            note(StreamNoteKind::nrpn_data_without_selection);
            return result;
        }
        const auto* item = find_nrpn(*state.nrpn_msb, *state.nrpn_lsb);
        if (item == nullptr) {
            note(StreamNoteKind::nrpn_unknown_address);
            return result;
        }
        result.value = ControlValue{channel, item->id, value};
        return result;
    }
    case cc_data_entry_lsb:
        note(StreamNoteKind::nrpn_data_lsb_ignored);
        return result;
    default:
        break;
    }

    if (const auto* item = find_single_cc(controller)) {
        result.value = ControlValue{channel, item->id, value};
        return result;
    }

    bool is_first = false;
    if (const auto* item = find_pair(controller, is_first)) {
        if (is_first) {
            if (state.pair_first) note(StreamNoteKind::pair_first_replaced);
            state.pair_first = value;
            return result;
        }
        if (!state.pair_first) {
            note(StreamNoteKind::pair_second_without_first);
            return result;
        }
        const auto joined = join_pair(*state.pair_first, value);
        state.pair_first.reset();
        if (!joined) {
            note(StreamNoteKind::pair_second_unexpected);
            return result;
        }
        result.value = ControlValue{channel, item->id, *joined};
        return result;
    }

    note(StreamNoteKind::unmapped_controller);
    return result;
}

std::vector<StreamNote> ControlStream::drop_pending() {
    std::vector<StreamNote> notes;
    for (std::uint8_t channel = 0; channel < channels_.size(); ++channel) {
        auto& state = channels_[channel];
        if (state.pair_first) {
            notes.push_back({StreamNoteKind::pending_dropped, channel,
                             spec(ParamId::filter_frequency).first, *state.pair_first});
        }
        if (state.nrpn_msb || state.nrpn_lsb) {
            notes.push_back({StreamNoteKind::pending_dropped, channel,
                             state.nrpn_msb ? cc_nrpn_msb : cc_nrpn_lsb,
                             state.nrpn_msb ? *state.nrpn_msb : *state.nrpn_lsb});
        }
        state = {};
    }
    return notes;
}

bool ControlStream::has_pending(const std::uint8_t channel) const noexcept {
    if (channel > 15) return false;
    const auto& state = channels_[channel];
    return state.pair_first || state.nrpn_msb || state.nrpn_lsb;
}

} // namespace zenith::summit
