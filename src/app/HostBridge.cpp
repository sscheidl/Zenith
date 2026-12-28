#include <zenith/app/HostBridge.hpp>

#include <algorithm>
#include <numeric>

namespace zenith::app {

using summit::EventKind;
using summit::Mode;
using summit::Slot;

HostBridge::HostBridge(summit::SummitSession& session)
    : session_(session), params_(host_params()), changed_(params_.size()),
      adopted_(params_.size()), host_(params_.size()), last_mode_(session.mode()) {
    for (auto& entry : changed_) entry.store(none);
    for (auto& entry : adopted_) entry.store(none);
}

void HostBridge::host_changed(const std::size_t index, const std::uint16_t value) noexcept {
    if (index >= changed_.size()) return;
    changed_[index].store((std::uint64_t{epoch_.load()} << 32) | value);
}

void HostBridge::adopt(const std::size_t index, const std::uint16_t value) noexcept {
    if (index >= adopted_.size()) return;
    adopted_[index].store(value);
    // A change from before the adoption is superseded by it.
    changed_[index].store(none);
}

void HostBridge::set_enabled(const bool enabled) noexcept {
    // Off first and on last, so no pump sees "enabled" together with the old epoch.
    if (!enabled) enabled_.store(false);
    epoch_.fetch_add(1);
    if (enabled) enabled_.store(true);
}

bool HostBridge::addressed(const std::size_t index, const Mode mode) const noexcept {
    return mode == Mode::single ? params_[index].slot == Slot::single
                                : params_[index].slot != Slot::single;
}

void HostBridge::tell(PumpResult& result, const std::size_t index, const std::uint16_t value) {
    host_[index] = value;
    result.to_host.push_back({index, value});
    told_.push_back({index, value, feedback_window});
}

HostBridge::PumpResult HostBridge::pump() {
    PumpResult result;
    std::vector<std::size_t> touched;

    std::erase_if(told_, [](Told& told) { return told.pumps_left-- == 0; });
    for (std::size_t index = 0; index < params_.size(); ++index) {
        if (const auto value = adopted_[index].exchange(none); value != none) {
            host_[index] = static_cast<std::uint16_t>(value);
            std::erase_if(told_, [&](const Told& told) { return told.index == index; });
        }
    }

    const auto epoch = epoch_.load();
    const bool enabled = enabled_.load();
    const auto mode = session_.mode();
    // A change that waited across a mode change was made for another patch.
    const bool same_mode = mode == last_mode_;
    last_mode_ = mode;

    for (std::size_t index = 0; index < params_.size(); ++index) {
        const auto pending = changed_[index].exchange(none);
        if (pending == none) continue;
        const auto value = static_cast<std::uint16_t>(pending & 0xffffu);
        const bool current_epoch = static_cast<std::uint32_t>(pending >> 32) == epoch;
        if (host_[index] == value) continue; // nothing new, or the Summit's own value
        const bool late_feedback =
            std::any_of(told_.begin(), told_.end(), [&](const Told& told) {
                return told.index == index && told.value == value;
            });
        host_[index] = value;
        if (!enabled || !current_epoch || !same_mode) continue;
        if (late_feedback) {
            touched.push_back(index); // the host is told the current value again
            continue;
        }
        if (!addressed(index, mode)) {
            ++result.not_addressed;
            continue;
        }
        // Disabled since this pump began, by a state load on another thread?
        if (!enabled_.load() || epoch_.load() != epoch) break;

        const auto& param = params_[index];
        std::optional<summit::Part> part;
        if (param.slot == Slot::part_a) part = summit::Part::a;
        if (param.slot == Slot::part_b) part = summit::Part::b;
        const auto sent =
            session_.set_parameter(param.param, value, summit::Origin::host, part);
        ++(sent ? result.sent : result.failed);
        touched.push_back(index);
        // A real edit: the host has moved on from what it was told before.
        std::erase_if(told_, [&](const Told& told) { return told.index == index; });
    }

    const auto batch = session_.drain();
    bool resynchronize = false;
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
        case EventKind::queue_overflow: // edits were lost: compare every parameter
            resynchronize = true;
            ++result.problems;
            break;
        default:
            ++result.problems;
        }
    }
    if (!enabled || !enabled_.load() || epoch_.load() != epoch) return result;

    if (resynchronize) {
        touched.resize(params_.size());
        std::iota(touched.begin(), touched.end(), std::size_t{});
    }
    // The session is the arbiter between a host edit and a device edit that crossed.
    std::sort(touched.begin(), touched.end());
    touched.erase(std::unique(touched.begin(), touched.end()), touched.end());
    for (const auto index : touched) {
        if (!addressed(index, mode)) continue;
        const auto state = session_.parameter(params_[index].slot, params_[index].param);
        if (!state.value || host_[index] == state.value) continue;
        tell(result, index, *state.value);
    }
    return result;
}

} // namespace zenith::app
