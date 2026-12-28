#include <zenith/app/HostBridge.hpp>

#include <algorithm>

namespace zenith::app {

using summit::EventKind;
using summit::Mode;
using summit::Slot;

HostBridge::HostBridge(summit::SummitSession& session)
    : session_(session), params_(host_params()), changed_(params_.size()),
      adopted_(params_.size()), host_(params_.size()) {
    for (auto& entry : changed_) entry.store(none);
    for (auto& entry : adopted_) entry.store(none);
}

void HostBridge::host_changed(const std::size_t index, const std::uint16_t value) noexcept {
    if (index < changed_.size()) changed_[index].store(value);
}

void HostBridge::adopt(const std::size_t index, const std::uint16_t value) noexcept {
    if (index >= adopted_.size()) return;
    adopted_[index].store(value);
    // A change from before the adoption is superseded by it.
    changed_[index].store(none);
}

HostBridge::PumpResult HostBridge::pump() {
    PumpResult result;
    std::vector<std::size_t> touched;

    for (std::size_t index = 0; index < params_.size(); ++index) {
        if (const auto value = adopted_[index].exchange(none); value != none) {
            host_[index] = static_cast<std::uint16_t>(value);
        }
    }

    const bool enabled = enabled_.load();
    const auto mode = session_.mode();
    for (std::size_t index = 0; index < params_.size(); ++index) {
        const auto pending = changed_[index].exchange(none);
        if (pending == none) continue;
        const auto value = static_cast<std::uint16_t>(pending);
        if (host_[index] == value) continue; // nothing new, or the Summit's own value
        host_[index] = value;
        if (!enabled) continue;

        const auto& param = params_[index];
        const bool addressed = mode == Mode::single ? param.slot == Slot::single
                                                    : param.slot != Slot::single;
        if (!addressed) {
            ++result.not_addressed;
            continue;
        }
        std::optional<summit::Part> part;
        if (param.slot == Slot::part_a) part = summit::Part::a;
        if (param.slot == Slot::part_b) part = summit::Part::b;
        const auto sent =
            session_.set_parameter(param.param, value, summit::Origin::host, part);
        ++(sent ? result.sent : result.failed);
        touched.push_back(index);
    }

    const auto batch = session_.drain();
    for (const auto& event : batch.events) {
        switch (event.kind) {
        case EventKind::device_edit: {
            if (!event.slot || !event.param) break;
            const auto found =
                std::find_if(params_.begin(), params_.end(), [&](const HostParam& param) {
                    return param.slot == *event.slot && param.param == *event.param;
                });
            if (found != params_.end()) {
                touched.push_back(static_cast<std::size_t>(found - params_.begin()));
            }
            break;
        }
        case EventKind::echo:
        case EventKind::local_edit:
        case EventKind::send_failed: // counted where set_parameter returned
        case EventKind::echo_expired:
            break;
        default:
            ++result.problems;
        }
    }
    if (!enabled) return result;

    // The session is the arbiter between a host edit and a device edit that crossed.
    std::sort(touched.begin(), touched.end());
    touched.erase(std::unique(touched.begin(), touched.end()), touched.end());
    for (const auto index : touched) {
        const auto state = session_.parameter(params_[index].slot, params_[index].param);
        if (!state.value || host_[index] == state.value) continue;
        host_[index] = state.value;
        result.to_host.push_back({index, *state.value});
    }
    return result;
}

} // namespace zenith::app
