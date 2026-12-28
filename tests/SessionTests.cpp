#include "Check.hpp"
#include "FakeTransport.hpp"

#include <zenith/summit/SummitSession.hpp>

#include <algorithm>
#include <chrono>
#include <vector>

using namespace zenith::summit;
using zenith::test::FakeTransport;
using Bytes = FakeTransport::Bytes;
using namespace std::chrono_literals;

namespace {

// Global channel 1, Part A channel 2, Part B channel 3 in user terms.
constexpr ChannelConfig channels{0, 1, 2};

struct Rig {
    explicit Rig(const Mode mode, const ChannelConfig config = channels) {
        static_cast<void>(transport.open({}));
        SessionConfig session_config;
        session_config.mode = mode;
        session_config.channels = config;
        session.emplace(transport, session_config, [this] { return now; });
    }
    FakeTransport transport;
    Nanos now{1ms};
    std::optional<SummitSession> session;
};

std::vector<EventKind> kinds(const std::vector<SessionEvent>& events) {
    std::vector<EventKind> result;
    for (const auto& event : events) result.push_back(event.kind);
    return result;
}

std::size_t count(const std::vector<SessionEvent>& events, const EventKind kind) {
    return static_cast<std::size_t>(std::count_if(
        events.begin(), events.end(), [&](const auto& event) { return event.kind == kind; }));
}

void test_single_mode_uses_global_channel_only() {
    Rig rig(Mode::single);
    auto& session = *rig.session;
    CHECK(session.active_slot() == Slot::single);

    rig.transport.receive({0xb0, 79, 64});
    const auto state = session.parameter(Slot::single, ParamId::filter_resonance);
    CHECK(state.value == 64 && state.origin == Origin::device && !state.echo_confirmed);
    CHECK(state.time == rig.now);

    // The Part channels carry nothing for a Single patch.
    rig.transport.receive({0xb1, 79, 1});
    rig.transport.receive({0xb2, 79, 2});
    CHECK(session.parameter(Slot::single, ParamId::filter_resonance).value == 64);
    CHECK(!session.parameter(Slot::part_a, ParamId::filter_resonance).value);
    CHECK(!session.parameter(Slot::part_b, ParamId::filter_resonance).value);
    const auto events = session.drain_events();
    CHECK(count(events, EventKind::device_edit) == 1);
    CHECK(count(events, EventKind::unassigned_channel) == 2);

    CHECK(session.set_parameter(ParamId::filter_resonance, 10));
    CHECK((rig.transport.sent() == std::vector<Bytes>{{0xb0, 79, 10}}));
    // No Part addressing and no Part selection in Single mode.
    CHECK(!session.set_parameter(ParamId::filter_resonance, 11, Origin::editor, Part::b));
    CHECK(!session.select_part(Part::b));
    CHECK(rig.transport.sent().size() == 1);
}

void test_multi_mode_interleaved_parts() {
    Rig rig(Mode::multi);
    auto& session = *rig.session;

    // Part A (channel 2) and Part B (channel 3) with every sequence interleaved.
    rig.transport.receive_all({
        {0xb1, 29, 100}, // A: frequency, first half
        {0xb2, 29, 5},   // B: frequency, first half
        {0xb1, 99, 0},   // A: NRPN select
        {0xb2, 79, 33},  // B: resonance
        {0xb2, 61, 64},  // B: frequency complete = 11
        {0xb1, 98, 70},
        {0xb2, 99, 0},
        {0xb1, 61, 0},   // A: frequency complete = 200
        {0xb2, 98, 70},
        {0xb1, 6, 120},  // A: phase = 120
        {0xb1, 79, 77},  // A: resonance
        {0xb2, 6, 1},    // B: phase = 1
    });
    CHECK(session.parameter(Slot::part_a, ParamId::filter_frequency).value == 200);
    CHECK(session.parameter(Slot::part_b, ParamId::filter_frequency).value == 11);
    CHECK(session.parameter(Slot::part_a, ParamId::filter_resonance).value == 77);
    CHECK(session.parameter(Slot::part_b, ParamId::filter_resonance).value == 33);
    CHECK(session.parameter(Slot::part_a, ParamId::lfo1_phase).value == 120);
    CHECK(session.parameter(Slot::part_b, ParamId::lfo1_phase).value == 1);
    CHECK(!session.parameter(Slot::single, ParamId::filter_frequency).value);
    auto events = session.drain_events();
    CHECK(count(events, EventKind::device_edit) == 6);
    CHECK(events.size() == 6);

    // A Multi patch transmits nothing on the Global channel.
    rig.transport.receive({0xb0, 79, 9});
    CHECK(session.parameter(Slot::part_a, ParamId::filter_resonance).value == 77);
    CHECK(count(session.drain_events(), EventKind::unassigned_channel) == 1);

    // Sends go to the selected part's channel, or to the part named explicitly.
    CHECK(session.active_slot() == Slot::part_a);
    CHECK(session.set_parameter(ParamId::filter_frequency, 255));
    CHECK(session.select_part(Part::b));
    CHECK(session.active_slot() == Slot::part_b);
    CHECK(session.set_parameter(ParamId::lfo1_phase, 0, Origin::host));
    CHECK(session.set_parameter(ParamId::filter_resonance, 127, Origin::editor, Part::a));
    CHECK((rig.transport.sent() == std::vector<Bytes>{{0xb1, 29, 127},
                                                       {0xb1, 61, 64},
                                                       {0xb2, 99, 0},
                                                       {0xb2, 98, 70},
                                                       {0xb2, 6, 0},
                                                       {0xb1, 79, 127}}));
    CHECK(session.parameter(Slot::part_a, ParamId::filter_frequency).origin == Origin::editor);
    CHECK(session.parameter(Slot::part_b, ParamId::lfo1_phase).origin == Origin::host);
    CHECK(session.parameter(Slot::part_b, ParamId::lfo1_phase).value == 0);
    // Switching the focus leaves the other part's state untouched.
    CHECK(session.parameter(Slot::part_b, ParamId::filter_frequency).value == 11);
    CHECK(session.parameter(Slot::part_b, ParamId::filter_frequency).origin == Origin::device);
}

void test_shared_part_channel_is_ambiguous() {
    Rig rig(Mode::multi, ChannelConfig{0, 4, 4});
    auto& session = *rig.session;
    rig.transport.receive({0xb4, 79, 50});
    CHECK(!session.parameter(Slot::part_a, ParamId::filter_resonance).value);
    CHECK(!session.parameter(Slot::part_b, ParamId::filter_resonance).value);
    CHECK(count(session.drain_events(), EventKind::ambiguous_channel) == 1);
    const auto refused = session.set_parameter(ParamId::filter_resonance, 1);
    CHECK(!refused && refused.error().code == taureon::midi::MidiErrorCode::invalid_state);
    CHECK(rig.transport.sent().empty());

    CHECK(session.set_channels(ChannelConfig{0, 4, 5}));
    CHECK(session.set_parameter(ParamId::filter_resonance, 1));
    CHECK(!session.set_channels(ChannelConfig{0, 16, 5}));
}

void test_limits() {
    Rig rig(Mode::single);
    auto& session = *rig.session;

    // Incoming boundaries.
    rig.transport.receive_all({{0xb0, 79, 0}});
    CHECK(session.parameter(Slot::single, ParamId::filter_resonance).value == 0);
    rig.transport.receive_all({{0xb0, 79, 127}});
    CHECK(session.parameter(Slot::single, ParamId::filter_resonance).value == 127);
    rig.transport.receive_all({{0xb0, 29, 0}, {0xb0, 61, 0}});
    CHECK(session.parameter(Slot::single, ParamId::filter_frequency).value == 0);
    rig.transport.receive_all({{0xb0, 29, 127}, {0xb0, 61, 64}});
    CHECK(session.parameter(Slot::single, ParamId::filter_frequency).value == 255);
    rig.transport.receive_all({{0xb0, 99, 0}, {0xb0, 98, 70}, {0xb0, 6, 120}});
    CHECK(session.parameter(Slot::single, ParamId::lfo1_phase).value == 120);
    CHECK(session.drain_events().size() == 5);

    // LFO 1 Phase is 0-120: 121 and above are reported and not applied.
    rig.transport.receive_all({{0xb0, 6, 121}, {0xb0, 6, 127}});
    CHECK(session.parameter(Slot::single, ParamId::lfo1_phase).value == 120);
    auto events = session.drain_events();
    CHECK(count(events, EventKind::out_of_range) == 2);
    CHECK(events.size() == 2 && events[0].value == 121);

    // Outgoing limits: nothing is sent and the state is unchanged.
    CHECK(!session.set_parameter(ParamId::filter_resonance, 128));
    CHECK(!session.set_parameter(ParamId::filter_frequency, 256));
    CHECK(!session.set_parameter(ParamId::lfo1_phase, 121));
    CHECK(!session.set_parameter(ParamId::filter_resonance, 1, Origin::device));
    CHECK(!session.set_parameter(ParamId::filter_resonance, 1, Origin::none));
    CHECK(rig.transport.sent().empty());
    CHECK(session.parameter(Slot::single, ParamId::filter_resonance).value == 127);
    CHECK(session.pending_echo_count() == 0);

    CHECK(session.set_parameter(ParamId::filter_resonance, 0));
    CHECK(session.set_parameter(ParamId::filter_frequency, 0));
    CHECK(session.set_parameter(ParamId::filter_frequency, 255));
    CHECK(session.set_parameter(ParamId::lfo1_phase, 120));
    CHECK(rig.transport.sent().size() == 1 + 2 + 2 + 3);
}

void test_incomplete_sequences_never_apply() {
    Rig rig(Mode::single);
    auto& session = *rig.session;

    rig.transport.receive({0xb0, 29, 90}); // first half only
    CHECK(!session.parameter(Slot::single, ParamId::filter_frequency).value);
    CHECK(session.drain_events().empty());

    rig.transport.receive({0xb0, 29, 91}); // first half again: the old one is incomplete
    auto events = session.drain_events();
    CHECK(count(events, EventKind::incomplete_sequence) == 1);
    CHECK(!session.parameter(Slot::single, ParamId::filter_frequency).value);

    rig.transport.receive({0xb0, 61, 1}); // unexpected second byte
    CHECK(count(session.drain_events(), EventKind::incomplete_sequence) == 1);
    rig.transport.receive({0xb0, 61, 64}); // orphan second half
    CHECK(count(session.drain_events(), EventKind::incomplete_sequence) == 1);
    CHECK(!session.parameter(Slot::single, ParamId::filter_frequency).value);

    rig.transport.receive({0xb0, 6, 30}); // data entry with no selection
    rig.transport.receive({0xb0, 99, 0});
    rig.transport.receive({0xb0, 6, 30}); // data entry with half a selection
    CHECK(count(session.drain_events(), EventKind::incomplete_sequence) == 2);
    CHECK(!session.parameter(Slot::single, ParamId::lfo1_phase).value);

    // Reported input loss discards the open pair; later bytes cannot complete it.
    rig.transport.receive({0xb0, 29, 50});
    rig.transport.receive_data_loss();
    rig.transport.receive({0xb0, 61, 0});
    events = session.drain_events();
    CHECK(count(events, EventKind::data_loss) == 1);
    CHECK(count(events, EventKind::pending_dropped) >= 1);
    CHECK(count(events, EventKind::incomplete_sequence) == 1);
    CHECK(!session.parameter(Slot::single, ParamId::filter_frequency).value);

    // Malformed and truncated messages are reported, not guessed.
    rig.transport.receive({0xb0, 79});
    rig.transport.receive({});
    CHECK(count(session.drain_events(), EventKind::ignored_message) == 2);
    CHECK(!session.parameter(Slot::single, ParamId::filter_resonance).value);
}

void test_immediate_echo_is_not_a_device_edit() {
    Rig rig(Mode::single);
    auto& session = *rig.session;
    rig.transport.set_loopback(true); // every send returns from inside send()

    CHECK(session.set_parameter(ParamId::filter_resonance, 42));
    CHECK(session.set_parameter(ParamId::filter_frequency, 201));
    CHECK(session.set_parameter(ParamId::lfo1_phase, 61, Origin::host));
    const auto resonance = session.parameter(Slot::single, ParamId::filter_resonance);
    CHECK(resonance.value == 42 && resonance.origin == Origin::editor && resonance.echo_confirmed);
    const auto frequency = session.parameter(Slot::single, ParamId::filter_frequency);
    CHECK(frequency.value == 201 && frequency.origin == Origin::editor &&
          frequency.echo_confirmed);
    const auto phase = session.parameter(Slot::single, ParamId::lfo1_phase);
    CHECK(phase.value == 61 && phase.origin == Origin::host && phase.echo_confirmed);

    const auto events = session.drain_events();
    CHECK(count(events, EventKind::echo) == 3);
    CHECK(count(events, EventKind::local_edit) == 3);
    CHECK(count(events, EventKind::device_edit) == 0);
    CHECK(count(events, EventKind::incomplete_sequence) == 0);
    CHECK(session.pending_echo_count() == 0);
}

void test_delayed_echo_and_expiry() {
    Rig rig(Mode::single);
    auto& session = *rig.session;

    CHECK(session.set_parameter(ParamId::filter_resonance, 10));
    auto state = session.parameter(Slot::single, ParamId::filter_resonance);
    CHECK(state.value == 10 && state.origin == Origin::editor && !state.echo_confirmed);
    CHECK(session.pending_echo_count() == 1);

    rig.now += 20ms;
    rig.transport.receive({0xb0, 79, 10});
    state = session.parameter(Slot::single, ParamId::filter_resonance);
    CHECK(state.value == 10 && state.origin == Origin::editor && state.echo_confirmed);
    CHECK((kinds(session.drain_events()) ==
           std::vector<EventKind>{EventKind::local_edit, EventKind::echo}));

    // The same value again, with nothing pending, is a genuine device edit.
    rig.now += 20ms;
    rig.transport.receive({0xb0, 79, 10});
    state = session.parameter(Slot::single, ParamId::filter_resonance);
    CHECK(state.origin == Origin::device && !state.echo_confirmed);
    CHECK((kinds(session.drain_events()) == std::vector<EventKind>{EventKind::device_edit}));

    // An echo that never comes expires; a late identical value then counts as genuine.
    CHECK(session.set_parameter(ParamId::filter_resonance, 99));
    rig.now += 251ms;
    rig.transport.receive({0xb0, 79, 99});
    state = session.parameter(Slot::single, ParamId::filter_resonance);
    CHECK(state.value == 99 && state.origin == Origin::device);
    CHECK((kinds(session.drain_events()) ==
           std::vector<EventKind>{EventKind::local_edit, EventKind::echo_expired,
                                  EventKind::device_edit}));
    CHECK(session.pending_echo_count() == 0);
}

void test_genuine_edit_during_echo_stays_visible() {
    Rig rig(Mode::multi);
    auto& session = *rig.session;

    // The editor sends 10 to Part A. Before the echo returns, the front panel moves
    // the same control to 50.
    CHECK(session.set_parameter(ParamId::filter_resonance, 10));
    rig.now += 5ms;
    rig.transport.receive({0xb1, 79, 50});
    auto state = session.parameter(Slot::part_a, ParamId::filter_resonance);
    CHECK(state.value == 50 && state.origin == Origin::device);

    // The echo of the older send arrives afterwards and must not hide the edit.
    rig.now += 5ms;
    rig.transport.receive({0xb1, 79, 10});
    state = session.parameter(Slot::part_a, ParamId::filter_resonance);
    CHECK(state.value == 50 && state.origin == Origin::device && !state.echo_confirmed);
    CHECK((kinds(session.drain_events()) ==
           std::vector<EventKind>{EventKind::local_edit, EventKind::device_edit,
                                  EventKind::echo}));
    CHECK(session.pending_echo_count() == 0);

    // The same with a two-message pair: the genuine edit lands between the editor's
    // send and its echo, and the echo's halves interleave with Part B traffic.
    CHECK(session.set_parameter(ParamId::filter_frequency, 200));
    rig.transport.receive_all({{0xb1, 29, 15}, {0xb1, 61, 64}}); // device: 31
    rig.transport.receive_all({{0xb1, 29, 100}, {0xb2, 79, 3}, {0xb1, 61, 0}}); // echo: 200
    state = session.parameter(Slot::part_a, ParamId::filter_frequency);
    CHECK(state.value == 31 && state.origin == Origin::device);
    CHECK(session.parameter(Slot::part_b, ParamId::filter_resonance).value == 3);
    CHECK((kinds(session.drain_events()) ==
           std::vector<EventKind>{EventKind::local_edit, EventKind::device_edit,
                                  EventKind::device_edit, EventKind::echo}));

    // An echo for Part A does not answer an expectation for Part B.
    CHECK(session.set_parameter(ParamId::filter_resonance, 70, Origin::editor, Part::b));
    rig.transport.receive({0xb1, 79, 70});
    CHECK(session.parameter(Slot::part_a, ParamId::filter_resonance).origin == Origin::device);
    CHECK(session.parameter(Slot::part_a, ParamId::filter_resonance).value == 70);
    CHECK(session.pending_echo_count() == 1);

    // Rapid sends: echoes return in order; a skipped one cannot linger.
    static_cast<void>(session.drain_events());
    CHECK(session.set_parameter(ParamId::filter_resonance, 1));
    CHECK(session.set_parameter(ParamId::filter_resonance, 2));
    CHECK(session.set_parameter(ParamId::filter_resonance, 3));
    rig.transport.receive({0xb1, 79, 2});
    rig.transport.receive({0xb1, 79, 3});
    state = session.parameter(Slot::part_a, ParamId::filter_resonance);
    CHECK(state.value == 3 && state.origin == Origin::editor && state.echo_confirmed);
    CHECK(count(session.drain_events(), EventKind::device_edit) == 0);
    CHECK(session.pending_echo_count() == 1); // only Part B's
}

void test_device_edit_during_send_stays_visible() {
    Rig rig(Mode::single);
    auto& session = *rig.session;

    // The panel moves resonance to 50 while the editor's send of 10 is still inside
    // send(). The device edit is the newer one.
    rig.transport.set_during_send([&] { rig.transport.receive({0xb0, 79, 50}); });
    CHECK(session.set_parameter(ParamId::filter_resonance, 10));
    rig.transport.set_during_send({});
    auto state = session.parameter(Slot::single, ParamId::filter_resonance);
    CHECK(state.value == 50 && state.origin == Origin::device && !state.echo_confirmed);
    CHECK((kinds(session.drain_events()) ==
           std::vector<EventKind>{EventKind::device_edit, EventKind::local_edit}));
    CHECK((rig.transport.sent() == std::vector<Bytes>{{0xb0, 79, 10}}));

    // The send's own echo is still expected and still does not replace the edit.
    CHECK(session.pending_echo_count() == 1);
    rig.transport.receive({0xb0, 79, 10});
    state = session.parameter(Slot::single, ParamId::filter_resonance);
    CHECK(state.value == 50 && state.origin == Origin::device);
    CHECK(session.pending_echo_count() == 0);

    // A device edit from before the send does not block the next editor edit, and an
    // edit of another parameter during the send does not either.
    static_cast<void>(session.drain_events());
    rig.transport.set_during_send([&] { rig.transport.receive({0xb0, 79, 77}); });
    CHECK(session.set_parameter(ParamId::lfo1_phase, 61));
    rig.transport.set_during_send({});
    state = session.parameter(Slot::single, ParamId::lfo1_phase);
    CHECK(state.value == 61 && state.origin == Origin::editor);
    CHECK(session.set_parameter(ParamId::filter_resonance, 20));
    state = session.parameter(Slot::single, ParamId::filter_resonance);
    CHECK(state.value == 20 && state.origin == Origin::editor);
}

void test_send_failure_is_not_an_edit() {
    Rig rig(Mode::single);
    auto& session = *rig.session;
    rig.transport.receive_all({{0xb0, 29, 5}, {0xb0, 61, 0}});
    static_cast<void>(session.drain_events());

    rig.transport.fail_send_at(1); // the second half of the pair is refused
    const auto result = session.set_parameter(ParamId::filter_frequency, 222);
    CHECK(!result && result.error().code == taureon::midi::MidiErrorCode::io_error);
    const auto state = session.parameter(Slot::single, ParamId::filter_frequency);
    CHECK(state.value == 10 && state.origin == Origin::device);
    CHECK(session.pending_echo_count() == 0);
    const auto events = session.drain_events();
    CHECK(events.size() == 1 && events[0].kind == EventKind::send_failed);
    CHECK(events[0].detail.find("1 of 2") != std::string::npos);
    CHECK(rig.transport.sent().size() == 1);

    // A closed transport refuses the edit as well.
    static_cast<void>(rig.transport.close());
    CHECK(!session.set_parameter(ParamId::filter_resonance, 5));
    CHECK(!session.parameter(Slot::single, ParamId::filter_resonance).value);
}

void test_mode_change_forgets_the_old_patch() {
    Rig rig(Mode::single);
    auto& session = *rig.session;
    rig.transport.receive({0xb0, 79, 64});
    rig.transport.receive({0xb0, 29, 9}); // open pair
    CHECK(session.set_parameter(ParamId::lfo1_phase, 4));
    CHECK(session.pending_echo_count() == 1);
    static_cast<void>(session.drain_events());

    session.set_mode(Mode::multi);
    CHECK(session.mode() == Mode::multi);
    CHECK(!session.parameter(Slot::single, ParamId::filter_resonance).value);
    CHECK(session.parameter(Slot::single, ParamId::lfo1_phase).origin == Origin::none);
    CHECK(session.pending_echo_count() == 0);
    CHECK(count(session.drain_events(), EventKind::pending_dropped) == 2);

    // The old Global-channel stream means nothing now, and its open pair is gone.
    rig.transport.receive({0xb0, 61, 0});
    rig.transport.receive({0xb1, 61, 0});
    const auto events = session.drain_events();
    CHECK(count(events, EventKind::unassigned_channel) == 1);
    CHECK(count(events, EventKind::incomplete_sequence) == 1);
    CHECK(!session.parameter(Slot::part_a, ParamId::filter_frequency).value);
}

void test_mode_change_during_send_stays_empty() {
    Rig rig(Mode::single);
    auto& session = *rig.session;

    // The mode changes while the edit is inside send(): the value belongs to the old
    // patch and must not reappear in the state the change just cleared.
    rig.transport.set_during_send([&] { session.set_mode(Mode::multi); });
    CHECK(session.set_parameter(ParamId::filter_resonance, 10));
    rig.transport.set_during_send({});
    auto state = session.parameter(Slot::single, ParamId::filter_resonance);
    CHECK(!state.value && state.origin == Origin::none && !state.echo_confirmed);
    CHECK((kinds(session.drain_events()) ==
           std::vector<EventKind>{EventKind::pending_dropped, EventKind::local_edit}));
    CHECK(session.pending_echo_count() == 0);

    // Going there and back within one send is still another patch.
    rig.transport.set_during_send([&] {
        session.set_mode(Mode::single);
        session.set_mode(Mode::multi);
    });
    CHECK(session.set_parameter(ParamId::filter_resonance, 11, Origin::editor, Part::a));
    rig.transport.set_during_send({});
    CHECK(!session.parameter(Slot::part_a, ParamId::filter_resonance).value);

    // The next edit in the new mode is recorded as usual.
    CHECK(session.set_parameter(ParamId::filter_resonance, 12, Origin::editor, Part::a));
    state = session.parameter(Slot::part_a, ParamId::filter_resonance);
    CHECK(state.value == 12 && state.origin == Origin::editor);
}

void test_channel_change_during_send_is_not_an_echo() {
    Rig rig(Mode::single);
    auto& session = *rig.session;
    auto moved = channels;
    moved.global = 9;

    // A channel change discards the expected echo. That is no confirmation: the value
    // stays visible for the same patch, but unconfirmed.
    rig.transport.set_during_send([&] { CHECK(session.set_channels(moved)); });
    CHECK(session.set_parameter(ParamId::filter_resonance, 10));
    rig.transport.set_during_send({});
    const auto state = session.parameter(Slot::single, ParamId::filter_resonance);
    CHECK(state.value == 10 && state.origin == Origin::editor && !state.echo_confirmed);
}

void test_echo_expiry_during_send_is_not_an_echo() {
    Rig rig(Mode::single);
    auto& session = *rig.session;
    // A send slower than the echo window: the expectation expires, nothing came back.
    rig.transport.set_during_send([&] {
        rig.now += 10s;
        CHECK(count(session.drain_events(), EventKind::echo_expired) == 1);
    });
    CHECK(session.set_parameter(ParamId::filter_resonance, 10));
    rig.transport.set_during_send({});
    const auto state = session.parameter(Slot::single, ParamId::filter_resonance);
    CHECK(state.value == 10 && state.origin == Origin::editor && !state.echo_confirmed);
}

void test_reset_forgets_the_old_connection() {
    Rig rig(Mode::single);
    auto& session = *rig.session;
    rig.transport.receive({0xb0, 79, 64});
    CHECK(session.set_parameter(ParamId::lfo1_phase, 10));
    CHECK(session.pending_echo_count() == 1);
    rig.transport.receive({0xb0, 29, 50}); // first half of a cutoff pair, then the cut
    rig.transport.receive({0x90, 60, 100}); // a note still queued at the cut

    session.reset();
    const auto after_reset = session.drain();
    CHECK(after_reset.events.empty() && after_reset.performance.empty());
    CHECK(!session.parameter(Slot::single, ParamId::filter_resonance).value);
    CHECK(!session.parameter(Slot::single, ParamId::lfo1_phase).value);
    CHECK(session.pending_echo_count() == 0);
    CHECK(session.mode() == Mode::single && session.channels() == channels);

    // The second half arriving on the new connection must not complete the old first.
    rig.transport.receive({0xb0, 61, 64});
    CHECK(!session.parameter(Slot::single, ParamId::filter_frequency).value);
    const auto events = session.drain_events();
    CHECK(count(events, EventKind::device_edit) == 0);
    // A complete pair afterwards works as usual.
    rig.transport.receive_all({{0xb0, 29, 50}, {0xb0, 61, 64}});
    CHECK(session.parameter(Slot::single, ParamId::filter_frequency).value == 101);
}

void test_performance_events() {
    Rig rig(Mode::multi);
    auto& session = *rig.session;
    rig.transport.receive_all({
        {0x91, 60, 100}, // Part A note on
        {0x92, 64, 0},   // Part B note on with velocity 0 = note off
        {0x82, 64, 0},   // Part B note off
        {0x90, 60, 100}, // Global channel: no slot in Multi mode
        {0xf8},
        {0xfa},
        {0xfc},
        {0xfb},
    });
    const auto performance = session.drain_performance();
    CHECK(performance.size() == 7);
    CHECK(performance[0].kind == PerformanceKind::note_on && performance[0].slot == Slot::part_a);
    CHECK(performance[0].note == 60 && performance[0].velocity == 100);
    CHECK(performance[1].kind == PerformanceKind::note_off && performance[1].slot == Slot::part_b);
    CHECK(performance[2].kind == PerformanceKind::note_off);
    CHECK(performance[3].kind == PerformanceKind::timing_clock && !performance[3].slot);
    CHECK(performance[4].kind == PerformanceKind::transport_start);
    CHECK(performance[5].kind == PerformanceKind::transport_stop);
    CHECK(performance[6].kind == PerformanceKind::transport_continue);
    CHECK(session.drain_events().empty());
    CHECK(session.drain_performance().empty());
}

void test_handlers_are_released() {
    FakeTransport transport;
    {
        SummitSession session(transport, SessionConfig{}, [] { return Nanos{}; });
        CHECK(transport.has_handlers());
    }
    CHECK(!transport.has_handlers());
    transport.receive({0xb0, 79, 1}); // must not reach a destroyed session
}

} // namespace

int main() {
    test_single_mode_uses_global_channel_only();
    test_multi_mode_interleaved_parts();
    test_shared_part_channel_is_ambiguous();
    test_limits();
    test_incomplete_sequences_never_apply();
    test_immediate_echo_is_not_a_device_edit();
    test_delayed_echo_and_expiry();
    test_genuine_edit_during_echo_stays_visible();
    test_device_edit_during_send_stays_visible();
    test_send_failure_is_not_an_edit();
    test_mode_change_forgets_the_old_patch();
    test_mode_change_during_send_stays_empty();
    test_channel_change_during_send_is_not_an_echo();
    test_echo_expiry_during_send_is_not_an_echo();
    test_reset_forgets_the_old_connection();
    test_performance_events();
    test_handlers_are_released();
    return zenith::test::finish("SessionTests");
}
