#pragma once

#include <zenith/app/HostParams.hpp>
#include <zenith/summit/SummitSession.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace zenith::app {

// Connects the host's parameters (zenith/app/HostParams.hpp) with a SummitSession, in
// both directions, without a feedback loop.
//
// Threads: host_changed() and adopt() only store a number and may be called from any
// thread, including the host's audio thread. set_enabled() may be called from any
// thread. pump() does all the work, MIDI included, and belongs to one thread that is
// not the audio thread.
//
// Rules:
//   - Nothing is ever sent retroactively. A change recorded while the bridge was
//     disabled is never sent, also when the bridge is enabled before the next pump. A
//     value loaded from saved state (adopt) is never sent. A change for a slot the mode
//     does not address is never sent, and neither is a change still waiting when the
//     mode turns out to have changed since the last pump.
//   - Disabling takes effect before the next message: a pump that is running sends
//     nothing further once set_enabled(false) has returned, apart from a message whose
//     send had already begun.
//   - Between two pumps only the latest value of a parameter is sent.
//   - A value that came from the Summit and is handed back by the host is not sent
//     again. That holds for the current value and for values the host was told during
//     the last `feedback_window` pumps, so feedback that arrives late and out of order
//     is not taken for an edit. The host is then told the current value again. The
//     window closes for a parameter as soon as the host sends a real edit of it.
//     Limit: a host edit to exactly such a recent value inside the window is undone.
//   - After a pump the session decides: where the host and the session differ on a
//     parameter that was touched, the host is told the session's value. After a queue
//     overflow in the session every addressed parameter counts as touched.
class HostBridge {
public:
    static constexpr unsigned feedback_window = 15; // pumps; half a second at 30 per second

    struct Update {
        std::size_t index{};
        std::uint16_t value{};
        bool operator==(const Update&) const = default;
    };
    struct PumpResult {
        std::vector<Update> to_host; // values the host should now show
        std::size_t sent{};          // edits the transport accepted
        std::size_t failed{};        // edits the session or the transport refused
        std::size_t not_addressed{}; // edits for a slot the current mode does not reach
        std::size_t problems{};      // session events that report trouble on the input
    };

    explicit HostBridge(summit::SummitSession& session);

    [[nodiscard]] const std::vector<HostParam>& params() const noexcept { return params_; }

    // The host changed parameter `index` to a Summit value.
    void host_changed(std::size_t index, std::uint16_t value) noexcept;
    // The host holds this value and it must not be sent: saved state, or the value at
    // the moment of connecting.
    void adopt(std::size_t index, std::uint16_t value) noexcept;
    // Disabled (the start state): host changes are recorded and never sent.
    void set_enabled(bool enabled) noexcept;
    [[nodiscard]] bool enabled() const noexcept { return enabled_.load(); }

    PumpResult pump();

private:
    static constexpr std::uint64_t none = ~std::uint64_t{};
    struct Told {
        std::size_t index{};
        std::uint16_t value{};
        unsigned pumps_left{};
    };

    [[nodiscard]] bool addressed(std::size_t index, summit::Mode mode) const noexcept;
    void tell(PumpResult& result, std::size_t index, std::uint16_t value);

    summit::SummitSession& session_;
    std::vector<HostParam> params_;
    // A change with the enable epoch it was recorded in: (epoch << 32) | value.
    std::vector<std::atomic<std::uint64_t>> changed_;
    std::vector<std::atomic<std::uint64_t>> adopted_;
    std::atomic<bool> enabled_{false};
    std::atomic<std::uint32_t> epoch_{0}; // counts set_enabled calls
    // Pump thread only:
    std::vector<std::optional<std::uint16_t>> host_; // what the host holds
    std::vector<Told> told_;                         // what the host was told lately
    summit::Mode last_mode_;
};

} // namespace zenith::app
