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
// thread, including the host's audio thread. pump() does all the work, MIDI included,
// and belongs to one thread that is not the audio thread.
//
// Rules:
//   - Nothing is ever sent retroactively. A value the host held while the bridge was
//     disabled, a value loaded from saved state (adopt) and a value for a slot the
//     current mode does not address stay in the host and do not reach the Summit.
//   - Between two pumps only the latest value of a parameter is sent.
//   - A value that came from the Summit and is handed back by the host is not sent
//     again.
//   - After a pump the session decides: where the host and the session differ on a
//     parameter that was touched, the host is told the session's value.
class HostBridge {
public:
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
    void set_enabled(bool enabled) noexcept { enabled_.store(enabled); }
    [[nodiscard]] bool enabled() const noexcept { return enabled_.load(); }

    PumpResult pump();

private:
    static constexpr std::uint32_t none = 0xffffffffu;

    summit::SummitSession& session_;
    std::vector<HostParam> params_;
    std::vector<std::atomic<std::uint32_t>> changed_;
    std::vector<std::atomic<std::uint32_t>> adopted_;
    std::vector<std::optional<std::uint16_t>> host_; // what the host holds; pump thread only
    std::atomic<bool> enabled_{false};
};

} // namespace zenith::app
