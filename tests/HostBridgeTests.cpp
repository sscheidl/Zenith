#include "Check.hpp"
#include "FakeTransport.hpp"

#include <zenith/app/HostBridge.hpp>

#include <chrono>
#include <optional>
#include <vector>

using namespace zenith::summit;
using namespace zenith::app;
using zenith::test::FakeTransport;
using Bytes = FakeTransport::Bytes;
using Updates = std::vector<HostBridge::Update>;
using namespace std::chrono_literals;

namespace {

// Host parameter order: Single, Part A, Part B, each resonance, frequency, phase.
constexpr std::size_t single_reso = 0, single_cutoff = 1, single_phase = 2, a_reso = 3,
                      a_cutoff = 4, a_phase = 5, b_reso = 6, b_cutoff = 7, b_phase = 8;

// Channels as on the owner's Summit: Global 1, Part A 2, Part B 3.
struct Rig {
    explicit Rig(const Mode mode, const bool enabled = true) {
        static_cast<void>(transport.open({}));
        SessionConfig config;
        config.mode = mode;
        config.channels = {0, 1, 2};
        session.emplace(transport, config, [this] { return now; });
        bridge.emplace(*session);
        bridge->set_enabled(enabled);
    }
    FakeTransport transport;
    Nanos now{1ms};
    std::optional<SummitSession> session;
    std::optional<HostBridge> bridge;
};

void test_order_matches_the_host_list() {
    Rig rig(Mode::single);
    const auto& params = rig.bridge->params();
    CHECK(params.size() == 9);
    CHECK(params[single_cutoff].id == "summit.filter.frequency/single");
    CHECK(params[a_reso].id == "summit.filter.resonance/a");
    CHECK(params[b_phase].id == "summit.lfo1.phase/b");
    CHECK(!rig.bridge->pump().sent); // nothing pending, nothing sent
    CHECK(rig.transport.sent().empty());
}

void test_host_edit_is_sent_once() {
    Rig rig(Mode::single);
    rig.bridge->host_changed(single_reso, 90);
    auto result = rig.bridge->pump();
    CHECK(result.sent == 1 && result.failed == 0 && result.to_host.empty());
    const std::vector<Bytes> expected{{0xb0, 79, 90}};
    CHECK(rig.transport.sent() == expected);

    rig.bridge->host_changed(single_reso, 90); // the host repeats the value
    result = rig.bridge->pump();
    CHECK(result.sent == 0);
    CHECK(rig.transport.sent() == expected);

    rig.bridge->host_changed(single_cutoff, 201); // a pair is always both controllers
    static_cast<void>(rig.bridge->pump());
    const std::vector<Bytes> with_pair{{0xb0, 79, 90}, {0xb0, 29, 100}, {0xb0, 61, 64}};
    CHECK(rig.transport.sent() == with_pair);
}

void test_only_the_latest_value_is_sent() {
    Rig rig(Mode::single);
    for (std::uint16_t value = 1; value <= 50; ++value) rig.bridge->host_changed(single_reso, value);
    CHECK(rig.bridge->pump().sent == 1);
    const std::vector<Bytes> expected{{0xb0, 79, 50}};
    CHECK(rig.transport.sent() == expected);
}

void test_slots_follow_the_mode() {
    Rig rig(Mode::multi);
    rig.bridge->host_changed(a_reso, 10);
    rig.bridge->host_changed(b_cutoff, 3);
    rig.bridge->host_changed(single_reso, 77); // a Multi patch has no Single slot
    auto result = rig.bridge->pump();
    CHECK(result.sent == 2 && result.not_addressed == 1);
    const std::vector<Bytes> expected{{0xb1, 79, 10}, {0xb2, 29, 1}, {0xb2, 61, 64}};
    CHECK(rig.transport.sent() == expected);

    // The skipped value is not sent later, when the mode fits.
    rig.session->set_mode(Mode::single);
    static_cast<void>(rig.bridge->pump());
    rig.bridge->host_changed(single_reso, 77);
    rig.bridge->host_changed(a_reso, 11);
    result = rig.bridge->pump();
    CHECK(result.sent == 0 && result.not_addressed == 1);
    CHECK(rig.transport.sent() == expected);
}

void test_change_waiting_across_a_mode_change_is_not_sent() {
    Rig rig(Mode::multi);
    rig.bridge->host_changed(single_reso, 77); // not pumped yet
    rig.session->set_mode(Mode::single);       // now the slot would be addressed
    rig.bridge->host_changed(single_cutoff, 9);
    CHECK(rig.bridge->pump().sent == 0);
    CHECK(rig.transport.sent().empty());
    rig.bridge->host_changed(single_reso, 78); // an edit in the new mode
    CHECK(rig.bridge->pump().sent == 1);
}

void test_phase_travels_as_nrpn_per_slot() {
    {
        Rig rig(Mode::single);
        rig.bridge->host_changed(single_phase, 5);
        CHECK(rig.bridge->pump().sent == 1);
        const std::vector<Bytes> expected{{0xb0, 99, 0}, {0xb0, 98, 70}, {0xb0, 6, 5}};
        CHECK(rig.transport.sent() == expected);
    }
    Rig rig(Mode::multi);
    rig.bridge->host_changed(a_phase, 6);
    rig.bridge->host_changed(b_phase, 119);
    rig.bridge->host_changed(single_phase, 7);
    const auto result = rig.bridge->pump();
    CHECK(result.sent == 2 && result.not_addressed == 1);
    const std::vector<Bytes> expected{{0xb1, 99, 0}, {0xb1, 98, 70}, {0xb1, 6, 6},
                                      {0xb2, 99, 0}, {0xb2, 98, 70}, {0xb2, 6, 119}};
    CHECK(rig.transport.sent() == expected);
}

void test_device_edit_reaches_the_host_without_a_loop() {
    Rig rig(Mode::multi);
    rig.transport.receive_all({{0xb2, 79, 100}, {0xb1, 29, 80}, {0xb1, 61, 64}});
    auto result = rig.bridge->pump();
    const Updates expected{{a_cutoff, 161}, {b_reso, 100}};
    CHECK(result.to_host == expected);
    CHECK(result.sent == 0 && result.problems == 0);

    // The host applies the update and reports it back as a change, as hosts do.
    rig.bridge->host_changed(b_reso, 100);
    rig.bridge->host_changed(a_cutoff, 161);
    result = rig.bridge->pump();
    CHECK(result.sent == 0 && result.to_host.empty());
    CHECK(rig.transport.sent().empty());

    // The same device value again changes nothing for the host.
    rig.transport.receive({0xb2, 79, 100});
    CHECK(rig.bridge->pump().to_host.empty());
    // Input the session cannot place is counted.
    rig.transport.receive({0xb0, 79, 1});
    CHECK(rig.bridge->pump().problems == 1);
}

void test_late_feedback_is_not_an_edit() {
    Rig rig(Mode::single);
    rig.transport.receive({0xb0, 79, 30});
    const Updates first{{single_reso, 30}};
    CHECK(rig.bridge->pump().to_host == first);
    rig.transport.receive({0xb0, 79, 70});
    const Updates second{{single_reso, 70}};
    CHECK(rig.bridge->pump().to_host == second);

    // The host hands back the older value after the newer one: not an edit. The Summit
    // gets nothing and the host is told the current value again.
    rig.bridge->host_changed(single_reso, 30);
    auto result = rig.bridge->pump();
    CHECK(result.sent == 0 && result.to_host == second);
    CHECK(rig.transport.sent().empty());
    rig.bridge->host_changed(single_reso, 70); // and its feedback of that
    result = rig.bridge->pump();
    CHECK(result.sent == 0 && result.to_host.empty());

    // A real edit ends the window for this parameter: 30 is then an edit like any other.
    rig.bridge->host_changed(single_reso, 50);
    CHECK(rig.bridge->pump().sent == 1);
    rig.bridge->host_changed(single_reso, 30);
    CHECK(rig.bridge->pump().sent == 1);
    const std::vector<Bytes> expected{{0xb0, 79, 50}, {0xb0, 79, 30}};
    CHECK(rig.transport.sent() == expected);
}

void test_feedback_window_closes() {
    Rig rig(Mode::single);
    rig.transport.receive({0xb0, 79, 30});
    static_cast<void>(rig.bridge->pump());
    rig.transport.receive({0xb0, 79, 70});
    static_cast<void>(rig.bridge->pump());
    // Two pumps per round, so this stays inside the window that began when 30 was told.
    for (unsigned round = 0; round < HostBridge::feedback_window / 2; ++round) {
        rig.bridge->host_changed(single_reso, 30); // still inside: never sent
        const auto result = rig.bridge->pump();
        CHECK(result.sent == 0);
        rig.bridge->host_changed(single_reso, 70);
        static_cast<void>(rig.bridge->pump());
    }
    CHECK(rig.transport.sent().empty());
    // Past the window, 30 is an edit again.
    for (unsigned pump = 0; pump < 2; ++pump) static_cast<void>(rig.bridge->pump());
    rig.bridge->host_changed(single_reso, 30);
    CHECK(rig.bridge->pump().sent == 1);
    const std::vector<Bytes> expected{{0xb0, 79, 30}};
    CHECK(rig.transport.sent() == expected);
}

void test_adopted_values_are_never_sent() {
    Rig rig(Mode::single);
    rig.bridge->host_changed(single_reso, 5); // superseded by the adoption
    rig.bridge->adopt(single_reso, 61);
    rig.bridge->host_changed(single_cutoff, 9); // also superseded, with no later notification
    rig.bridge->adopt(single_cutoff, 201);
    rig.bridge->host_changed(single_reso, 61); // the host's late notification of the load
    CHECK(rig.bridge->pump().sent == 0);
    CHECK(rig.transport.sent().empty());

    rig.bridge->host_changed(single_reso, 62); // a real edit afterwards
    CHECK(rig.bridge->pump().sent == 1);
    const std::vector<Bytes> expected{{0xb0, 79, 62}};
    CHECK(rig.transport.sent() == expected);
}

void test_disabled_sends_nothing_now_or_later() {
    Rig rig(Mode::single, false);
    rig.bridge->host_changed(single_reso, 40);
    rig.transport.receive({0xb0, 79, 7}); // input while disabled is not shown either
    auto result = rig.bridge->pump();
    CHECK(result.sent == 0 && result.to_host.empty());
    rig.bridge->set_enabled(true);
    rig.bridge->host_changed(single_reso, 40);
    CHECK(rig.bridge->pump().sent == 0);
    CHECK(rig.transport.sent().empty());
    rig.bridge->host_changed(single_reso, 41);
    CHECK(rig.bridge->pump().sent == 1);
}

void test_change_from_before_enabling_is_not_sent() {
    Rig rig(Mode::single, false);
    rig.bridge->host_changed(single_reso, 40);
    rig.bridge->set_enabled(true); // no pump in between
    CHECK(rig.bridge->pump().sent == 0);
    CHECK(rig.transport.sent().empty());

    // The same across an off and on while enabled.
    rig.bridge->host_changed(single_reso, 41);
    rig.bridge->set_enabled(false);
    rig.bridge->set_enabled(true);
    CHECK(rig.bridge->pump().sent == 0);
    CHECK(rig.transport.sent().empty());
    rig.bridge->host_changed(single_reso, 42);
    CHECK(rig.bridge->pump().sent == 1);
}

void test_disabling_stops_a_running_pump() {
    Rig rig(Mode::single);
    rig.transport.receive({0xb0, 29, 10});
    rig.transport.receive({0xb0, 61, 64}); // a device value waiting to be shown
    // As a state load on another thread would: disabled while the first edit is sent.
    rig.transport.set_during_send([&] { rig.bridge->set_enabled(false); });
    rig.bridge->host_changed(single_reso, 90);
    rig.bridge->host_changed(single_phase, 5);
    const auto result = rig.bridge->pump();
    rig.transport.set_during_send({});
    CHECK(result.sent == 1 && result.to_host.empty());
    const std::vector<Bytes> expected{{0xb0, 79, 90}};
    CHECK(rig.transport.sent() == expected);
    rig.bridge->set_enabled(true);
    CHECK(rig.bridge->pump().sent == 0); // the second edit is not sent later either
    CHECK(rig.transport.sent() == expected);
}

void test_failed_send_with_no_known_device_value() {
    Rig rig(Mode::single);
    static_cast<void>(rig.transport.close());
    rig.bridge->host_changed(single_reso, 99);
    auto result = rig.bridge->pump();
    CHECK(result.sent == 0 && result.failed == 1 && result.to_host.empty());
    static_cast<void>(rig.transport.open({}));
    rig.bridge->host_changed(single_reso, 99); // the host repeats it: not sent later
    CHECK(rig.bridge->pump().sent == 0);

    rig.transport.fail_send_at(1); // the second controller of the pair fails
    rig.bridge->host_changed(single_cutoff, 201);
    result = rig.bridge->pump();
    CHECK(result.sent == 0 && result.failed == 1 && result.to_host.empty());
    CHECK(!rig.session->parameter(Slot::single, ParamId::filter_frequency).value);
}

void test_queue_overflow_resynchronizes_the_host() {
    Rig rig(Mode::single);
    rig.transport.receive({0xb0, 79, 80});
    // Nobody pumps while far more arrives than the session queues: the edit is evicted.
    for (int count = 0; count < 5000; ++count) rig.transport.receive({0xb0, 3, 1});
    const auto result = rig.bridge->pump();
    CHECK(result.problems >= 1);
    const Updates expected{{single_reso, 80}};
    CHECK(result.to_host == expected);
}

void test_failed_send_returns_the_host_to_the_device_value() {
    Rig rig(Mode::single);
    rig.transport.receive({0xb0, 79, 30});
    static_cast<void>(rig.bridge->pump());
    static_cast<void>(rig.transport.close());
    rig.bridge->host_changed(single_reso, 99);
    const auto result = rig.bridge->pump();
    CHECK(result.sent == 0 && result.failed == 1);
    const Updates expected{{single_reso, 30}}; // the Summit still has 30
    CHECK(result.to_host == expected);
}

void test_crossing_edits_end_on_the_session_value() {
    Rig rig(Mode::single);
    // A panel move arrives while the host edit is being sent: the device value wins in
    // the session, so the host is told that value.
    rig.transport.set_during_send([&] { rig.transport.receive({0xb0, 79, 12}); });
    rig.bridge->host_changed(single_reso, 90);
    const auto result = rig.bridge->pump();
    rig.transport.set_during_send({});
    CHECK(result.sent == 1);
    const Updates expected{{single_reso, 12}};
    CHECK(result.to_host == expected);
    CHECK(rig.session->parameter(Slot::single, ParamId::filter_resonance).value == 12);
}

} // namespace

int main() {
    test_order_matches_the_host_list();
    test_host_edit_is_sent_once();
    test_only_the_latest_value_is_sent();
    test_slots_follow_the_mode();
    test_change_waiting_across_a_mode_change_is_not_sent();
    test_phase_travels_as_nrpn_per_slot();
    test_late_feedback_is_not_an_edit();
    test_feedback_window_closes();
    test_change_from_before_enabling_is_not_sent();
    test_disabling_stops_a_running_pump();
    test_failed_send_with_no_known_device_value();
    test_queue_overflow_resynchronizes_the_host();
    test_device_edit_reaches_the_host_without_a_loop();
    test_adopted_values_are_never_sent();
    test_disabled_sends_nothing_now_or_later();
    test_failed_send_returns_the_host_to_the_device_value();
    test_crossing_edits_end_on_the_session_value();
    return zenith::test::finish("HostBridgeTests");
}
