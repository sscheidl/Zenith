#include <zenith/summit/SummitSession.hpp>

#include <taureon/core/midi/MidiMessage.hpp>

#include <algorithm>
#include <utility>

namespace zenith::summit {
namespace {

using taureon::midi::MidiError;
using taureon::midi::MidiErrorCode;
using taureon::midi::Result;

// Bounds for the polled queues. A consumer that stops draining loses the oldest
// entries instead of growing the process.
constexpr std::size_t max_queued_events = 4096;
constexpr std::size_t max_queued_performance = 8192;

Result<void> failure(const MidiErrorCode code, std::string message) {
    return Result<void>::failure(MidiError{code, std::move(message), {}, std::nullopt});
}

// Makes room for one more entry. Returns how many of the oldest were dropped.
template <typename T>
std::size_t make_room(std::vector<T>& queue, const std::size_t limit) {
    if (queue.size() < limit) return 0;
    queue.erase(queue.begin(), queue.begin() + static_cast<std::ptrdiff_t>(limit / 2));
    return limit / 2;
}

const char* describe(const StreamNoteKind kind) noexcept {
    switch (kind) {
    case StreamNoteKind::pair_first_replaced:
        return "CC pair: first controller repeated before the second arrived";
    case StreamNoteKind::pair_second_without_first:
        return "CC pair: second controller without a first";
    case StreamNoteKind::pair_second_unexpected:
        return "CC pair: second controller is neither 0 nor 64 (assumption A1)";
    case StreamNoteKind::nrpn_data_without_selection:
        return "NRPN: data entry without a complete CC 99/98 selection";
    case StreamNoteKind::nrpn_unknown_address:
        return "NRPN: address not mapped in milestone 1";
    case StreamNoteKind::nrpn_data_lsb_ignored:
        return "NRPN: data entry LSB (CC 38) not used (assumption A2)";
    case StreamNoteKind::unmapped_controller:
        return "controller not mapped in milestone 1";
    case StreamNoteKind::pending_dropped:
        return "unfinished sequence discarded";
    }
    return "";
}

} // namespace

SummitSession::SummitSession(taureon::midi::IMidiTransport& transport, SessionConfig config,
                             Clock clock)
    : transport_(transport), clock_(std::move(clock)), config_(config) {
    transport_.set_message_handler(
        [this](const taureon::midi::NativeMidiMessage& message) { on_message(message); });
    transport_.set_stream_event_handler(
        [this](const taureon::midi::MidiStreamEvent& event) { on_stream_event(event); });
}

SummitSession::~SummitSession() {
    transport_.set_message_handler({});
    transport_.set_stream_event_handler({});
}

Mode SummitSession::mode() const {
    std::scoped_lock lock(mutex_);
    return config_.mode;
}

Part SummitSession::selected_part() const {
    std::scoped_lock lock(mutex_);
    return config_.selected_part;
}

ChannelConfig SummitSession::channels() const {
    std::scoped_lock lock(mutex_);
    return config_.channels;
}

Slot SummitSession::active_slot() const {
    std::scoped_lock lock(mutex_);
    if (config_.mode == Mode::single) return Slot::single;
    return config_.selected_part == Part::a ? Slot::part_a : Slot::part_b;
}

void SummitSession::set_mode(const Mode mode) {
    const auto now = clock_();
    std::scoped_lock lock(mutex_);
    if (config_.mode == mode) return;
    config_.mode = mode;
    // Another mode means another patch: nothing observed so far describes it.
    values_ = {};
    ++mode_changes_;
    drop_volatile(now, "mode change");
}

void SummitSession::reset() {
    const auto now = clock_();
    std::scoped_lock lock(mutex_);
    values_ = {};
    ++mode_changes_; // a send in progress went to the old connection
    drop_volatile(now, "reset");
    // Queued events and notes describe the old connection too.
    events_.clear();
    performance_.clear();
}

taureon::midi::Result<void> SummitSession::select_part(const Part part) {
    std::scoped_lock lock(mutex_);
    if (config_.mode != Mode::multi) {
        return failure(MidiErrorCode::invalid_state, "a Single patch has no Part A/B selection");
    }
    // Focus only. Both parts keep receiving on their own channels, so nothing pending
    // becomes invalid.
    config_.selected_part = part;
    return Result<void>::success();
}

taureon::midi::Result<void> SummitSession::set_channels(const ChannelConfig channels) {
    if (channels.global > 15 || channels.part_a > 15 || channels.part_b > 15) {
        return failure(MidiErrorCode::invalid_argument, "MIDI channels are 0-15");
    }
    const auto now = clock_();
    std::scoped_lock lock(mutex_);
    if (config_.channels == channels) return Result<void>::success();
    config_.channels = channels;
    drop_volatile(now, "channel change");
    return Result<void>::success();
}

taureon::midi::Result<void> SummitSession::set_parameter(const ParamId id,
                                                         const std::uint16_t value,
                                                         const Origin origin,
                                                         const std::optional<Part> part) {
    if (origin != Origin::editor && origin != Origin::host) {
        return failure(MidiErrorCode::invalid_argument, "an edit is sent by the editor or the host");
    }
    if (!in_range(id, value)) {
        return failure(MidiErrorCode::invalid_argument, "value outside the documented range");
    }

    std::scoped_lock send_lock(send_mutex_);
    const auto now = clock_();
    Slot slot{};
    std::uint8_t channel{};
    std::uint64_t token{};
    std::uint64_t first_sequence{};
    std::uint64_t mode_changes{};
    {
        std::scoped_lock lock(mutex_);
        expire_echoes(now);
        if (config_.mode == Mode::single) {
            if (part) {
                return failure(MidiErrorCode::invalid_argument,
                               "a Single patch has no Part A/B addressing");
            }
            slot = Slot::single;
            channel = config_.channels.global;
        } else {
            if (config_.channels.part_a == config_.channels.part_b) {
                return failure(MidiErrorCode::invalid_state,
                               "Part A and Part B share one MIDI channel; the target is ambiguous");
            }
            const auto target = part.value_or(config_.selected_part);
            slot = target == Part::a ? Slot::part_a : Slot::part_b;
            channel = target == Part::a ? config_.channels.part_a : config_.channels.part_b;
        }
        token = next_token_++;
        first_sequence = next_sequence_;
        mode_changes = mode_changes_;
        sending_token_ = token;
        sending_echoed_ = false;
        // Registered before the first byte leaves: a loopback transport delivers the
        // echo from inside send().
        expected_.push_back({slot, id, value, now + config_.echo_window, token});
    }

    const auto encoded = encode_edit(channel, id, value);
    for (std::size_t index = 0; index < encoded.count; ++index) {
        taureon::midi::NativeMidiMessage message;
        message.backend = transport_.backend();
        const auto& bytes = encoded.messages[index];
        message.data = taureon::midi::Midi1NativeMessage{{bytes.begin(), bytes.end()}};
        auto sent = transport_.send(message);
        if (!sent) {
            std::scoped_lock lock(mutex_);
            std::erase_if(expected_, [&](const ExpectedEcho& item) { return item.token == token; });
            push_event(EventKind::send_failed, now, channel, slot, id, value,
                       "transport accepted " + std::to_string(index) + " of " +
                           std::to_string(encoded.count) + " messages: " + sent.error().message);
            return sent;
        }
    }

    std::scoped_lock lock(mutex_);
    // The mode changed while send() was running: the value went to the previous patch
    // and does not describe the state that change cleared. The send is still reported.
    if (mode_changes_ != mode_changes) {
        push_event(EventKind::local_edit, now, channel, slot, id, value,
                   std::string(to_string(origin)) + "; the mode changed during the send");
        return Result<void>::success();
    }
    const auto sequence = next_sequence_;
    auto& current = state(slot, id);
    // A handler may deliver a genuine device edit while send() is running, from another
    // thread or from inside send(). That edit is newer than the value just sent and
    // stays visible; the send is still reported.
    if (current.origin == Origin::device && current.sequence >= first_sequence) {
        push_event(EventKind::local_edit, now, channel, slot, id, value,
                   std::string(to_string(origin)) + "; a device edit arrived during the send");
        return Result<void>::success();
    }
    push_event(EventKind::local_edit, now, channel, slot, id, value, to_string(origin), true);
    current = {value, origin, sequence, now, sending_echoed_};
    return Result<void>::success();
}

ParamState SummitSession::parameter(const Slot slot, const ParamId id) const {
    std::scoped_lock lock(mutex_);
    return values_[static_cast<std::size_t>(slot)][static_cast<std::size_t>(id)];
}

SessionBatch SummitSession::drain() {
    const auto now = clock_();
    std::scoped_lock lock(mutex_);
    expire_echoes(now);
    return {std::exchange(events_, {}), std::exchange(performance_, {}), values_};
}

std::vector<SessionEvent> SummitSession::drain_events() {
    const auto now = clock_();
    std::scoped_lock lock(mutex_);
    expire_echoes(now);
    return std::exchange(events_, {});
}

std::vector<PerformanceEvent> SummitSession::drain_performance() {
    std::scoped_lock lock(mutex_);
    return std::exchange(performance_, {});
}

std::size_t SummitSession::pending_echo_count() const {
    std::scoped_lock lock(mutex_);
    return expected_.size();
}

void SummitSession::on_message(const taureon::midi::NativeMidiMessage& message) {
    const auto now = clock_();
    std::scoped_lock lock(mutex_);
    expire_echoes(now);

    const auto* midi1 = std::get_if<taureon::midi::Midi1NativeMessage>(&message.data);
    if (midi1 == nullptr) {
        push_event(EventKind::ignored_message, now, 0, {}, {}, {}, "UMP input is not handled");
        return;
    }
    const auto parsed = taureon::midi::parse_midi1_message(midi1->bytes);
    if (!parsed) {
        push_event(EventKind::ignored_message, now, 0, {}, {}, {}, parsed.error().message);
        return;
    }
    const auto& midi = parsed.value();
    using Kind = taureon::midi::Midi1MessageKind;

    const auto performance = [&](const PerformanceKind kind, const bool with_channel) {
        PerformanceEvent event{kind, now, {}, midi.data1.value_or(0), midi.data2.value_or(0)};
        if (with_channel && midi.channel) {
            bool ambiguous = false;
            event.slot = slot_for_channel(*midi.channel, ambiguous);
            // Notes on a channel no slot listens to do not drive this session's preview.
            if (!event.slot) return;
        }
        if (const auto dropped = make_room(performance_, max_queued_performance)) {
            push_event(EventKind::queue_overflow, now, 0, {}, {}, {},
                       std::to_string(dropped) + " queued notes or clock events dropped");
        }
        performance_.push_back(event);
    };

    switch (midi.kind) {
    case Kind::control_change: {
        if (!midi.channel || !midi.data1 || !midi.data2) return;
        const auto channel = *midi.channel;
        bool ambiguous = false;
        const auto slot = slot_for_channel(channel, ambiguous);
        if (ambiguous) {
            push_event(EventKind::ambiguous_channel, now, channel, {}, {}, {},
                       "Part A and Part B share this channel");
            return;
        }
        if (!slot) {
            push_event(EventKind::unassigned_channel, now, channel, {}, {}, {},
                       config_.mode == Mode::single ? "not the Global channel"
                                                    : "not a Part channel");
            return;
        }
        const auto result = stream_.on_control_change(channel, *midi.data1, *midi.data2);
        note_events(now, result.notes);
        if (result.value) apply_incoming(now, *slot, *result.value);
        return;
    }
    case Kind::note_on:
        performance(midi.data2.value_or(0) == 0 ? PerformanceKind::note_off
                                                : PerformanceKind::note_on,
                    true);
        return;
    case Kind::note_off:
        performance(PerformanceKind::note_off, true);
        return;
    case Kind::timing_clock:
        performance(PerformanceKind::timing_clock, false);
        return;
    case Kind::transport_start:
        performance(PerformanceKind::transport_start, false);
        return;
    case Kind::transport_continue:
        performance(PerformanceKind::transport_continue, false);
        return;
    case Kind::transport_stop:
        performance(PerformanceKind::transport_stop, false);
        return;
    default:
        return;
    }
}

void SummitSession::on_stream_event(const taureon::midi::MidiStreamEvent& event) {
    const auto* loss = std::get_if<taureon::midi::MidiDataLossEvent>(&event.payload);
    if (loss == nullptr) return; // messages arrive through the message handler
    const auto now = clock_();
    std::scoped_lock lock(mutex_);
    push_event(EventKind::data_loss, now, 0, {}, {}, {}, loss->detail);
    // A sequence that straddles the gap may be torn; never finish it with later bytes.
    note_events(now, stream_.drop_pending());
}

void SummitSession::apply_incoming(const Nanos now, const Slot slot, const ControlValue& value) {
    if (!in_range(value.param, value.value)) {
        push_event(EventKind::out_of_range, now, value.channel, slot, value.param, value.value,
                   "outside the documented range; not applied");
        return;
    }
    const auto match = std::find_if(expected_.begin(), expected_.end(),
                                    [&](const ExpectedEcho& item) {
                                        return item.slot == slot && item.param == value.param &&
                                               item.value == value.value;
                                    });
    auto& current = state(slot, value.param);
    if (match != expected_.end()) {
        // Echoes return in send order, so older expectations for the same parameter
        // can no longer be answered.
        const auto token = match->token;
        if (token == sending_token_) sending_echoed_ = true;
        std::erase_if(expected_, [&](const ExpectedEcho& item) {
            return item.slot == slot && item.param == value.param && item.token <= token;
        });
        if (current.value == value.value &&
            (current.origin == Origin::editor || current.origin == Origin::host)) {
            current.echo_confirmed = true;
        }
        // The visible state is left alone: an echo of an older send must not replace a
        // genuine device edit that arrived in the meantime.
        push_event(EventKind::echo, now, value.channel, slot, value.param, value.value);
        return;
    }
    const auto sequence = next_sequence_;
    push_event(EventKind::device_edit, now, value.channel, slot, value.param, value.value, {},
               true);
    current = {value.value, Origin::device, sequence, now, false};
}

void SummitSession::push_event(const EventKind kind, const Nanos now, const std::uint8_t channel,
                               const std::optional<Slot> slot, const std::optional<ParamId> param,
                               const std::optional<std::uint16_t> value, std::string detail,
                               const bool applied) {
    // The report is queued behind the drop, so at least one stays whenever anything was
    // lost since the last drain.
    if (const auto dropped = make_room(events_, max_queued_events)) {
        events_.push_back({EventKind::queue_overflow, next_sequence_++, now, 0, {}, {}, {},
                           std::to_string(dropped) + " queued session events dropped", false});
    }
    events_.push_back({kind, next_sequence_++, now, channel, slot, param, value,
                       std::move(detail), applied});
}

void SummitSession::note_events(const Nanos now, const std::vector<StreamNote>& notes) {
    for (const auto& note : notes) {
        EventKind kind = EventKind::incomplete_sequence;
        switch (note.kind) {
        case StreamNoteKind::nrpn_unknown_address:
        case StreamNoteKind::nrpn_data_lsb_ignored:
        case StreamNoteKind::unmapped_controller:
            kind = EventKind::unmapped_controller;
            break;
        case StreamNoteKind::pending_dropped:
            kind = EventKind::pending_dropped;
            break;
        default:
            break;
        }
        push_event(kind, now, note.channel, {}, {}, note.value,
                   std::string(describe(note.kind)) + " (CC " + std::to_string(note.controller) +
                       ")");
    }
}

void SummitSession::expire_echoes(const Nanos now) {
    while (!expected_.empty() && expected_.front().deadline < now) {
        const auto item = expected_.front();
        expected_.pop_front();
        push_event(EventKind::echo_expired, now, 0, item.slot, item.param, item.value,
                   "no echo within the window");
    }
}

void SummitSession::drop_volatile(const Nanos now, const std::string& reason) {
    note_events(now, stream_.drop_pending());
    if (!expected_.empty()) {
        push_event(EventKind::pending_dropped, now, 0, {}, {}, {},
                   std::to_string(expected_.size()) + " expected echo(es) discarded: " + reason);
        expected_.clear();
    }
}

std::optional<Slot> SummitSession::slot_for_channel(const std::uint8_t channel,
                                                    bool& ambiguous) const {
    ambiguous = false;
    if (config_.mode == Mode::single) {
        return channel == config_.channels.global ? std::optional<Slot>(Slot::single)
                                                  : std::nullopt;
    }
    const bool is_a = channel == config_.channels.part_a;
    const bool is_b = channel == config_.channels.part_b;
    if (is_a && is_b) {
        ambiguous = true;
        return std::nullopt;
    }
    if (is_a) return Slot::part_a;
    if (is_b) return Slot::part_b;
    // Includes the Global channel: a Multi patch transmits nothing there.
    return std::nullopt;
}

ParamState& SummitSession::state(const Slot slot, const ParamId id) {
    return values_[static_cast<std::size_t>(slot)][static_cast<std::size_t>(id)];
}

const char* to_string(const Mode mode) noexcept {
    return mode == Mode::single ? "single" : "multi";
}

const char* to_string(const Slot slot) noexcept {
    switch (slot) {
    case Slot::single: return "single";
    case Slot::part_a: return "part-a";
    case Slot::part_b: return "part-b";
    }
    return "";
}

const char* to_string(const Origin origin) noexcept {
    switch (origin) {
    case Origin::none: return "none";
    case Origin::device: return "device";
    case Origin::editor: return "editor";
    case Origin::host: return "host";
    }
    return "";
}

const char* to_string(const EventKind kind) noexcept {
    switch (kind) {
    case EventKind::device_edit: return "device-edit";
    case EventKind::echo: return "echo";
    case EventKind::local_edit: return "local-edit";
    case EventKind::send_failed: return "send-failed";
    case EventKind::incomplete_sequence: return "incomplete-sequence";
    case EventKind::out_of_range: return "out-of-range";
    case EventKind::unassigned_channel: return "unassigned-channel";
    case EventKind::ambiguous_channel: return "ambiguous-channel";
    case EventKind::ignored_message: return "ignored-message";
    case EventKind::unmapped_controller: return "unmapped-controller";
    case EventKind::pending_dropped: return "pending-dropped";
    case EventKind::echo_expired: return "echo-expired";
    case EventKind::data_loss: return "data-loss";
    case EventKind::queue_overflow: return "queue-overflow";
    }
    return "";
}

} // namespace zenith::summit
