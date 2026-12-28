#pragma once

#include <zenith/summit/ControlStream.hpp>
#include <zenith/summit/Parameters.hpp>

#include <taureon/core/midi/Result.hpp>
#include <taureon/transports/IMidiTransport.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace zenith::summit {

using Nanos = std::chrono::nanoseconds;

enum class Mode : std::uint8_t { single, multi };
enum class Part : std::uint8_t { a, b };
// Where a value lives. A Single patch has one parameter set; a Multi patch has two.
enum class Slot : std::uint8_t { single, part_a, part_b };
inline constexpr std::size_t slot_count = 3;

enum class Origin : std::uint8_t {
    none,   // never set or observed
    device, // arrived from the Summit (front panel or its own state)
    editor, // set in the Zenith user interface
    host,   // set by host automation
};

// MIDI channels, 0-15. Novation's "MIDI operation in single and multi patch modes"
// table: a Single patch uses the Global channel only; a Multi patch transmits each Part
// on its own channel and nothing on the Global channel.
struct ChannelConfig {
    std::uint8_t global{};
    std::uint8_t part_a{};
    std::uint8_t part_b{};

    bool operator==(const ChannelConfig&) const = default;
};

struct SessionConfig {
    Mode mode{Mode::single};
    Part selected_part{Part::a};
    ChannelConfig channels{};
    // How long an edit sent by Zenith may come back and still count as its echo.
    // Assumption A4: whether and how fast a stock Summit or its MIDI route returns
    // received control data is NOT MEASURED.
    Nanos echo_window{std::chrono::milliseconds(250)};
};

struct ParamState {
    std::optional<std::uint16_t> value;
    Origin origin{Origin::none};
    std::uint64_t sequence{}; // session event sequence of the last change
    Nanos time{};
    // True once an identical value came back after a send. The transport accepting a
    // send is not a device result; this flag is the only confirmation tracked here.
    bool echo_confirmed{};

    bool operator==(const ParamState&) const = default;
};

enum class EventKind : std::uint8_t {
    device_edit,        // a genuine incoming value, now the visible state
    echo,               // an incoming value that answers an edit Zenith sent
    local_edit,         // Zenith sent an edit and the transport accepted it
    send_failed,        // the transport refused part of an edit; detail has the count
    incomplete_sequence,// partial CC pair or NRPN sequence; no value was applied
    out_of_range,       // assembled value outside the documented range; not applied
    unassigned_channel, // control data on a channel no slot listens to in this mode
    ambiguous_channel,  // Multi mode with both Parts on one channel
    ignored_message,    // malformed, UMP or otherwise unusable input
    unmapped_controller,
    pending_dropped,    // unfinished sequences discarded by a mode, part or loss event
    echo_expired,       // an expected echo never arrived within the window
    data_loss,          // the transport reported lost input
    queue_overflow,     // nobody drained in time; the oldest queued entries were dropped
};

struct SessionEvent {
    EventKind kind{};
    std::uint64_t sequence{};
    Nanos time{};
    std::uint8_t channel{};
    std::optional<Slot> slot;
    std::optional<ParamId> param;
    std::optional<std::uint16_t> value;
    std::string detail;
    // True when `value` became the visible state. A local edit that a newer device edit
    // or a mode change overtook during the send is reported with false.
    bool applied{};
};

// Notes and clock are not parameters, but the modulation preview needs them with the
// same clock. They are queued separately so clock traffic cannot crowd out edits.
enum class PerformanceKind : std::uint8_t {
    note_on,
    note_off,
    timing_clock,
    transport_start,
    transport_continue,
    transport_stop,
};

struct PerformanceEvent {
    PerformanceKind kind{};
    Nanos time{};
    std::optional<Slot> slot; // unset for channel-less realtime messages
    std::uint8_t note{};
    std::uint8_t velocity{};
};

// Both queues and the visible state, taken at one instant. A consumer that relates
// notes to parameter changes needs them together: drained one after the other, a note
// could overtake the change that came before it.
struct SessionBatch {
    std::vector<SessionEvent> events;
    std::vector<PerformanceEvent> performance;
    // Resynchronizes a consumer after queue_overflow.
    std::array<std::array<ParamState, param_count>, slot_count> values{};

    [[nodiscard]] const ParamState& value(const Slot slot, const ParamId id) const {
        return values[static_cast<std::size_t>(slot)][static_cast<std::size_t>(id)];
    }
};

// Owns the Summit meaning of one MIDI connection: which channel is which part, how the
// three first parameters travel, and where each visible value came from. All MIDI goes
// through the injected transport; the session never enumerates, opens or closes it.
//
// Lifetime and threads: the transport must outlive the session, and the owner must
// make sure no transport handler is still running when the session is destroyed (close
// or destroy the transport first where it guarantees quiescence). Handlers may arrive
// on any thread. The owner serializes the control methods; reads are safe anywhere.
class SummitSession {
public:
    using Clock = std::function<Nanos()>;

    SummitSession(taureon::midi::IMidiTransport& transport, SessionConfig config, Clock clock);
    ~SummitSession();
    SummitSession(const SummitSession&) = delete;
    SummitSession& operator=(const SummitSession&) = delete;

    [[nodiscard]] Mode mode() const;
    [[nodiscard]] Part selected_part() const;
    [[nodiscard]] ChannelConfig channels() const;
    [[nodiscard]] Slot active_slot() const;

    void set_mode(Mode mode);
    // Forgets everything observed: values, unfinished sequences, expected echoes and
    // the queued events and notes.
    // For a new connection, where nothing seen on the old one describes the device.
    void reset();
    [[nodiscard]] taureon::midi::Result<void> select_part(Part part);
    [[nodiscard]] taureon::midi::Result<void> set_channels(ChannelConfig channels);

    // Sends one edit to the active slot, or to the named part of a Multi patch.
    // origin must be editor or host. Nothing is sent for an out-of-range value, an
    // ambiguous channel setup or a part named in Single mode.
    [[nodiscard]] taureon::midi::Result<void> set_parameter(
        ParamId id, std::uint16_t value, Origin origin = Origin::editor,
        std::optional<Part> part = std::nullopt);

    [[nodiscard]] ParamState parameter(Slot slot, ParamId id) const;
    [[nodiscard]] SessionBatch drain();
    // One queue only, for consumers that do not relate the two.
    [[nodiscard]] std::vector<SessionEvent> drain_events();
    [[nodiscard]] std::vector<PerformanceEvent> drain_performance();
    [[nodiscard]] std::size_t pending_echo_count() const;

private:
    struct ExpectedEcho {
        Slot slot;
        ParamId param;
        std::uint16_t value;
        Nanos deadline;
        std::uint64_t token;
    };

    void on_message(const taureon::midi::NativeMidiMessage& message);
    void on_stream_event(const taureon::midi::MidiStreamEvent& event);
    void apply_incoming(Nanos now, Slot slot, const ControlValue& value);
    void push_event(EventKind kind, Nanos now, std::uint8_t channel, std::optional<Slot> slot,
                    std::optional<ParamId> param, std::optional<std::uint16_t> value,
                    std::string detail = {}, bool applied = false);
    void note_events(Nanos now, const std::vector<StreamNote>& notes);
    void expire_echoes(Nanos now);
    void drop_volatile(Nanos now, const std::string& reason);
    // Slot for control data received on a channel; unset when no slot listens there.
    [[nodiscard]] std::optional<Slot> slot_for_channel(std::uint8_t channel,
                                                       bool& ambiguous) const;
    [[nodiscard]] ParamState& state(Slot slot, ParamId id);

    taureon::midi::IMidiTransport& transport_;
    Clock clock_;
    mutable std::mutex mutex_;
    std::mutex send_mutex_;
    SessionConfig config_;
    ControlStream stream_;
    std::array<std::array<ParamState, param_count>, slot_count> values_{};
    std::deque<ExpectedEcho> expected_;
    std::vector<SessionEvent> events_;
    std::vector<PerformanceEvent> performance_;
    std::uint64_t next_sequence_{1};
    std::uint64_t next_token_{1};
    // Counted up so that a send in progress notices a mode change made while it ran.
    std::uint64_t mode_changes_{};
    // The send in progress (send_mutex_ allows one) and whether its echo came back.
    std::uint64_t sending_token_{};
    bool sending_echoed_{};
};

[[nodiscard]] const char* to_string(Mode mode) noexcept;
[[nodiscard]] const char* to_string(Slot slot) noexcept;
[[nodiscard]] const char* to_string(Origin origin) noexcept;
[[nodiscard]] const char* to_string(EventKind kind) noexcept;

} // namespace zenith::summit
