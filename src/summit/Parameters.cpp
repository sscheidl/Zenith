#include <zenith/summit/Parameters.hpp>

namespace zenith::summit {
namespace {

constexpr std::string_view novation_list =
    "Novation Summit user guide, appendix, MIDI parameters list (read 2026-12-28)";

constexpr std::array<ParamSpec, param_count> specs{{
    {ParamId::filter_resonance, "summit.filter.resonance", "Filter Resonance",
     AddressKind::cc, 79, 0, 0, 127, novation_list},
    {ParamId::filter_frequency, "summit.filter.frequency", "Filter Frequency",
     AddressKind::cc_pair, 29, 61, 0, 255, novation_list},
    {ParamId::lfo1_phase, "summit.lfo1.phase", "LFO 1 Phase",
     AddressKind::nrpn, 0, 70, 0, 120, novation_list},
}};

} // namespace

const ParamSpec& spec(const ParamId id) noexcept {
    return specs[static_cast<std::size_t>(id)];
}

std::span<const ParamSpec> all_params() noexcept { return specs; }

bool in_range(const ParamId id, const std::uint32_t value) noexcept {
    const auto& item = spec(id);
    return value >= item.min && value <= item.max;
}

EncodedEdit encode_edit(const std::uint8_t channel, const ParamId id,
                        const std::uint16_t value) noexcept {
    EncodedEdit result;
    if (channel > 15 || !in_range(id, value)) return result;
    const auto status = static_cast<std::uint8_t>(0xb0 | channel);
    const auto& item = spec(id);
    switch (item.kind) {
    case AddressKind::cc:
        result.messages[0] = {status, item.first, static_cast<std::uint8_t>(value)};
        result.count = 1;
        break;
    case AddressKind::cc_pair: {
        const auto bytes = split_pair(value);
        result.messages[0] = {status, item.first, bytes.first};
        result.messages[1] = {status, item.second, bytes.second};
        result.count = 2;
        break;
    }
    case AddressKind::nrpn:
        result.messages[0] = {status, cc_nrpn_msb, item.first};
        result.messages[1] = {status, cc_nrpn_lsb, item.second};
        result.messages[2] = {status, cc_data_entry_msb, static_cast<std::uint8_t>(value)};
        result.count = 3;
        break;
    }
    return result;
}

} // namespace zenith::summit
