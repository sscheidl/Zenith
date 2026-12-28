#pragma once

#include <zenith/summit/SummitSession.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace zenith::app {

// One parameter as a plug-in host sees it. A host addresses a parameter by number, so
// every Summit parameter appears once per slot: Single, Part A and Part B (owner
// decision 2026-12-28). Automation and remote control then always name one part and do
// not depend on a part selector.
struct HostParam {
    summit::Slot slot{};
    summit::ParamId param{};
    std::string id;         // "<stable id>/<single|a|b>"; never changes once published
    std::string name;       // shown by the host
    std::uint32_t vst3_id{}; // the VST3 ParamID that JUCE derives from `id`
};

// All host parameters in a fixed order: Single, then Part A, then Part B.
[[nodiscard]] std::vector<HostParam> host_params();

// The VST3 ParamID JUCE 9 gives a parameter with this string id: its 32-bit string hash
// (h = 31 * h + character) with the top bit cleared, as JUCE does for hosts that reject
// negative ids. Kept here without JUCE so the list can be tested and shipped; that the
// built plug-in reports the same numbers is checked against the plug-in itself.
[[nodiscard]] std::uint32_t vst3_param_id(std::string_view id) noexcept;

} // namespace zenith::app
