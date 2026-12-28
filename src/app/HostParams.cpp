#include <zenith/app/HostParams.hpp>

namespace zenith::app {

std::uint32_t vst3_param_id(const std::string_view id) noexcept {
    std::uint32_t hash = 0;
    for (const auto character : id) {
        hash = 31u * hash + static_cast<std::uint32_t>(static_cast<unsigned char>(character));
    }
    return hash & 0x7fffffffu;
}

std::vector<HostParam> host_params() {
    struct SlotName {
        summit::Slot slot;
        const char* suffix;
        const char* prefix;
    };
    static constexpr SlotName slots[] = {{summit::Slot::single, "single", "Single"},
                                         {summit::Slot::part_a, "a", "A"},
                                         {summit::Slot::part_b, "b", "B"}};
    std::vector<HostParam> result;
    for (const auto& slot : slots) {
        for (const auto& item : summit::all_params()) {
            HostParam param;
            param.slot = slot.slot;
            param.param = item.id;
            param.id = std::string(item.stable_id) + "/" + slot.suffix;
            param.name = std::string(slot.prefix) + " " + std::string(item.name);
            param.vst3_id = vst3_param_id(param.id);
            result.push_back(std::move(param));
        }
    }
    return result;
}

} // namespace zenith::app
