#include "Check.hpp"
#include "FakeTransport.hpp"

#include <zenith/app/PreviewFeed.hpp>
#include <zenith/modulation/LfoPreview.hpp>
#include <zenith/summit/SummitSession.hpp>

#include <chrono>
#include <cmath>

using namespace zenith;
using namespace std::chrono_literals;
using zenith::test::FakeTransport;

namespace {

bool near(const std::optional<double>& value, const double expected) {
    return value && std::fabs(*value - expected) < 1e-9;
}

modulation::LfoRoute route() {
    auto result = modulation::reference_note_fixture().route; // 2 Hz triangle, depth 64
    return result;
}

// The whole path a front-panel move takes to the dial: fake MIDI in, session state,
// one-way feed, snapshot. Nothing may be transmitted at any point.
void test_fake_midi_stream_drives_the_preview_without_writes() {
    FakeTransport transport;
    static_cast<void>(transport.open({}));
    summit::Nanos now{0ms};
    summit::SessionConfig config;
    config.mode = summit::Mode::multi;
    config.channels = {0, 1, 2};
    summit::SummitSession session(transport, config, [&] { return now; });
    modulation::LfoPreview preview(route());

    const auto pump = [&] {
        app::feed_preview(preview, summit::Slot::part_a, session.drain_events(),
                          session.drain_performance());
    };

    // Before any input the preview has nothing to show.
    auto snapshot = preview.snapshot(now);
    CHECK(!snapshot.observed.value);
    CHECK(snapshot.observed.provenance == modulation::Provenance::unavailable);

    // Part B traffic must not reach Part A's dial.
    now = 5ms;
    transport.receive_all({{0xb2, 29, 10}, {0xb2, 61, 0}, {0x92, 60, 100}});
    pump();
    CHECK(!preview.snapshot(now).observed.value);

    // Part A: filter frequency 128, LFO 1 phase 0 degrees, then a key press.
    now = 10ms;
    transport.receive_all({{0xb1, 29, 64}, {0xb1, 61, 0}});
    now = 20ms;
    transport.receive_all({{0xb1, 99, 0}, {0xb1, 98, 70}, {0xb1, 6, 1}});
    now = 100ms;
    transport.receive({0x91, 60, 100});
    pump();

    now = 162'500us; // an eighth of a 2 Hz cycle after the key press
    snapshot = preview.snapshot(now);
    CHECK(snapshot.observed.value == 128);
    CHECK(snapshot.observed.provenance == modulation::Provenance::last_midi_value);
    CHECK(snapshot.observed.last_input == 10ms);
    CHECK(near(snapshot.lfo.current, 32));
    CHECK(snapshot.lfo.provenance == modulation::Provenance::estimated);
    CHECK(near(snapshot.estimated_value, 160));
    // The session still holds the observed value, untouched by the estimate.
    const auto state = session.parameter(summit::Slot::part_a, summit::ParamId::filter_frequency);
    CHECK(state.value == 128 && state.origin == summit::Origin::device);

    // Many snapshots later, still nothing was sent.
    for (int step = 0; step < 100; ++step) {
        now += 7ms;
        pump();
        static_cast<void>(preview.snapshot(now));
    }
    CHECK(transport.sent().empty());
    CHECK(transport.diagnostics().transmitted_messages == 0);
}

void test_editor_edit_is_the_shown_base_but_not_a_device_reading() {
    FakeTransport transport;
    static_cast<void>(transport.open({}));
    summit::Nanos now{0ms};
    summit::SessionConfig config;
    config.channels = {0, 1, 2};
    summit::SummitSession session(transport, config, [&] { return now; });
    modulation::LfoPreview preview(route());

    CHECK(session.set_parameter(summit::ParamId::filter_frequency, 40));
    const auto sent_by_editor = transport.sent().size();
    CHECK(sent_by_editor == 2);
    app::feed_preview(preview, summit::Slot::single, session.drain_events(),
                      session.drain_performance());
    const auto snapshot = preview.snapshot(1ms);
    CHECK(snapshot.observed.value == 40);
    CHECK(snapshot.observed.provenance == modulation::Provenance::last_midi_value);
    CHECK(near(snapshot.estimated_low, 0) && near(snapshot.estimated_high, 104));
    // Feeding and sampling added no traffic of their own.
    CHECK(transport.sent().size() == sent_by_editor);
}

} // namespace

int main() {
    test_fake_midi_stream_drives_the_preview_without_writes();
    test_editor_edit_is_the_shown_base_but_not_a_device_reading();
    return zenith::test::finish("PreviewIntegrationTests");
}
