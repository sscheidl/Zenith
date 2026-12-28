#include "Check.hpp"

#include <zenith/modulation/LfoPreview.hpp>
#include <zenith/modulation/PreviewRender.hpp>

#include <chrono>
#include <cmath>
#include <string>
#include <vector>

using namespace zenith::modulation;
using namespace std::chrono_literals;

namespace {

bool near(const std::optional<double>& value, const double expected) {
    return value && std::fabs(*value - expected) < 1e-9;
}

std::vector<std::string> lines(const std::vector<ModulationSnapshot>& snapshots) {
    std::vector<std::string> result;
    for (const auto& snapshot : snapshots) result.push_back(format_snapshot(snapshot));
    return result;
}

void test_phase_mapping_assumption_a3() {
    CHECK(!start_phase_cycles(0)); // Free
    CHECK(near(start_phase_cycles(1), 0.0));
    CHECK(near(start_phase_cycles(31), 0.25));  // 90 degrees
    CHECK(near(start_phase_cycles(61), 0.5));   // 180 degrees
    CHECK(near(start_phase_cycles(120), 357.0 / 360.0));
    CHECK(!start_phase_cycles(121));
}

void test_waveforms() {
    CHECK(near(waveform_value(Waveform::triangle, 0.0), 0.0));
    CHECK(near(waveform_value(Waveform::triangle, 0.25), 1.0));
    CHECK(near(waveform_value(Waveform::triangle, 0.5), 0.0));
    CHECK(near(waveform_value(Waveform::triangle, 0.75), -1.0));
    CHECK(near(waveform_value(Waveform::triangle, 1.25), 1.0)); // wraps
    CHECK(near(waveform_value(Waveform::sawtooth, 0.0), -1.0));
    CHECK(near(waveform_value(Waveform::sawtooth, 0.5), 0.0));
    CHECK(near(waveform_value(Waveform::square, 0.25), 1.0));
    CHECK(near(waveform_value(Waveform::square, 0.75), -1.0));
    CHECK(std::fabs(waveform_value(Waveform::sine, 0.25) - 1.0) < 1e-12);
    CHECK(std::fabs(waveform_value(Waveform::sine, 0.5)) < 1e-12);
}

void test_note_fixture_values() {
    const auto fixture = reference_note_fixture();
    const auto s = run_fixture(fixture);
    CHECK(s.size() == 14);
    if (s.size() != 14) return;

    // 0 ms: nothing observed. No value is invented.
    CHECK(s[0].time == 0ms && s[0].sequence == 1);
    CHECK(!s[0].observed.value && s[0].observed.provenance == Provenance::unavailable);
    CHECK(!s[0].estimated_value && !s[0].estimated_low);
    CHECK(s[0].estimate_provenance == Provenance::unavailable);
    CHECK(s[0].lfo.provenance == Provenance::unavailable && !s[0].lfo.current);

    // 20 ms: the base is observed; the LFO phase setting is not.
    CHECK(s[1].observed.value == 128 && s[1].observed.provenance == Provenance::last_midi_value);
    CHECK(s[1].observed.last_input == 10ms);
    CHECK(!s[1].estimated_value && near(s[1].estimated_low, 64) && near(s[1].estimated_high, 192));
    CHECK(s[1].lfo.limit == "LFO phase setting not observed");

    // 50 ms: phase Free, even after a key press: range only.
    CHECK(!s[2].lfo.current && s[2].lfo.provenance == Provenance::unavailable);
    CHECK(s[2].lfo.limit == "LFO phase is Free: the hardware phase cannot be known");
    CHECK(near(s[2].lfo.span_low, -64) && near(s[2].lfo.span_high, 64));
    CHECK(s[2].estimate_provenance == Provenance::estimated && !s[2].estimated_value);

    // 100-475 ms: 2 Hz triangle from phase 0 at the key press at 100 ms.
    CHECK(near(s[3].lfo.phase_cycles, 0.0) && near(s[3].estimated_value, 128));
    CHECK(near(s[4].lfo.phase_cycles, 0.125) && near(s[4].lfo.current, 32) &&
          near(s[4].estimated_value, 160));
    CHECK(near(s[5].lfo.phase_cycles, 0.25) && near(s[5].estimated_value, 192));
    CHECK(near(s[6].lfo.phase_cycles, 0.5) && near(s[6].estimated_value, 128));
    CHECK(near(s[7].lfo.phase_cycles, 0.75) && near(s[7].lfo.current, -64) &&
          near(s[7].estimated_value, 64));
    for (std::size_t index = 3; index <= 7; ++index) {
        CHECK(s[index].lfo.provenance == Provenance::estimated);
        CHECK(s[index].estimate_provenance == Provenance::estimated);
        // The observed value is carried unchanged beside every estimate.
        CHECK(s[index].observed.value == 128);
        CHECK(s[index].observed.provenance == Provenance::last_midi_value);
        CHECK(s[index].lfo.limit.empty());
    }

    // 562.5 ms: the key press at 500 ms reset the phase.
    CHECK(near(s[8].lfo.phase_cycles, 0.125) && near(s[8].estimated_value, 160));

    // 650 ms: the phase setting changed and no key was pressed since.
    CHECK(!s[9].lfo.current);
    CHECK(s[9].lfo.limit == "no retrigger observed since the last change or gap");

    // 700 ms: restart at 90 degrees, the peak.
    CHECK(near(s[10].lfo.phase_cycles, 0.25) && near(s[10].estimated_value, 192));

    // 762.5 ms: new base 240, offset +32, clamped to the destination range.
    CHECK(s[11].observed.value == 240 && s[11].observed.last_input == 750ms);
    CHECK(near(s[11].lfo.current, 32) && near(s[11].estimated_value, 255));
    CHECK(near(s[11].estimated_low, 176) && near(s[11].estimated_high, 255));

    // 3000 ms: the base input is older than two seconds.
    CHECK(s[12].observed.provenance == Provenance::stale && s[12].observed.value == 240);
    CHECK(s[12].estimate_provenance == Provenance::stale);
}

void test_reset_forgets_everything() {
    // The fixture ends with a reset at 3100 ms and a sample at 3110 ms.
    const auto s = run_fixture(reference_note_fixture());
    CHECK(s.size() == 14);
    if (s.size() != 14) return;
    const auto& after = s.back();
    CHECK(after.time == 3'110ms);
    CHECK(!after.observed.value && after.observed.provenance == Provenance::unavailable);
    CHECK(!after.observed.last_input);
    CHECK(!after.estimated_value && !after.estimated_low && !after.estimated_high);
    CHECK(after.estimate_provenance == Provenance::unavailable);
    CHECK(!after.lfo.current && after.lfo.limit == "LFO phase setting not observed");
}

void test_clock_fixture_values() {
    const auto s = run_fixture(reference_clock_fixture());
    CHECK(s.size() == 8);
    if (s.size() != 8) return;

    CHECK(!s[0].lfo.current && s[0].lfo.limit == "no MIDI clock observed");
    CHECK(near(s[0].estimated_low, 60) && near(s[0].estimated_high, 140));

    // Six ticks after start: a quarter cycle; twelve: half a cycle.
    CHECK(near(s[1].lfo.phase_cycles, 0.25) && near(s[1].estimated_value, 140));
    CHECK(near(s[2].lfo.phase_cycles, 0.5) && near(s[2].estimated_value, 100));

    // Stopped: ticks keep arriving but the model does not advance or guess.
    CHECK(!s[3].lfo.current && s[3].lfo.limit == "MIDI clock stopped");
    CHECK(s[3].lfo.provenance == Provenance::unavailable);

    // Continue resumes from the held phase.
    CHECK(near(s[4].lfo.phase_cycles, 0.75) && near(s[4].estimated_value, 60));

    // No tick for longer than the timeout.
    CHECK(!s[5].lfo.current && s[5].lfo.limit == "MIDI clock missing");
    CHECK(!s[5].estimated_value && near(s[5].estimated_low, 60));
    CHECK(s[5].observed.value == 100); // the observed value is unaffected

    // The clock returns, but the phase is not carried across the gap.
    CHECK(!s[6].lfo.current);
    CHECK(s[6].lfo.limit == "no retrigger observed since the last change or gap");

    // A new start is a known point again.
    CHECK(near(s[7].lfo.phase_cycles, 0.0) && near(s[7].estimated_value, 100));
}

void test_clock_gaps() {
    // A free-rate phase runs on the monotonic timebase: MIDI clock ticks, with or
    // without a gap between them, do not touch it.
    LfoRoute free_route;
    free_route.authority = TimeAuthority::free_rate;
    free_route.rate_hz = 2.0;
    free_route.depth = 10.0;
    free_route.clock_timeout = 100ms;
    LfoPreview free_running(free_route);
    free_running.set_phase_setting(0ms, 1);
    free_running.note_on(0ms);
    free_running.clock_tick(10ms);
    free_running.clock_tick(900ms); // gap far beyond the timeout
    CHECK(near(free_running.snapshot(1000ms).lfo.phase_cycles, 0.0)); // two full cycles
    CHECK(near(free_running.snapshot(1125ms).lfo.phase_cycles, 0.25));

    LfoRoute clock_route;
    clock_route.authority = TimeAuthority::midi_clock;
    clock_route.cycles_per_beat = 1.0;
    clock_route.depth = 10.0;
    clock_route.clock_timeout = 100ms;

    // A start during the gap is a fresh anchor: the first resumed tick advances it.
    LfoPreview restarted(clock_route);
    restarted.set_phase_setting(0ms, 1);
    restarted.transport_start(0ms);
    restarted.clock_tick(0ms);
    restarted.transport_start(990ms);
    restarted.clock_tick(1000ms);
    CHECK(near(restarted.snapshot(1005ms).lfo.phase_cycles, 1.0 / 24.0));

    // So is a key press during the gap.
    LfoPreview retriggered(clock_route);
    retriggered.set_phase_setting(0ms, 31); // 90 degrees
    retriggered.transport_start(0ms);
    retriggered.clock_tick(0ms);
    retriggered.note_on(990ms);
    retriggered.clock_tick(1000ms);
    CHECK(near(retriggered.snapshot(1005ms).lfo.phase_cycles, 0.25 + 1.0 / 24.0));

    // An anchor from before the gap is still dropped, and later ticks do not revive it.
    LfoPreview stale(clock_route);
    stale.set_phase_setting(0ms, 1);
    stale.transport_start(0ms);
    stale.clock_tick(10ms);
    stale.clock_tick(1000ms);
    stale.clock_tick(1020ms);
    const auto snapshot = stale.snapshot(1025ms);
    CHECK(!snapshot.lfo.current);
    CHECK(snapshot.lfo.limit == "no retrigger observed since the last change or gap");
}

void test_repeatable_output() {
    for (const auto& fixture : {reference_note_fixture(), reference_clock_fixture()}) {
        const auto first = run_fixture(fixture);
        const auto second = run_fixture(fixture);
        CHECK(lines(first) == lines(second));
        CHECK(render_preview_html({{fixture, first}}) == render_preview_html({{fixture, second}}));
    }
    // Fixed text for two snapshots, so a change in the numbers cannot pass unnoticed.
    const auto text = lines(run_fixture(reference_note_fixture()));
    CHECK(text.size() == 14);
    if (text.size() != 14) return;
    CHECK(text[4] ==
          "#5 t=162.500ms route=summit.lfo1>summit.filter.frequency | observed=128 "
          "(last-midi-value, input t=10.000ms) | lfo=32.000 phase=0.125 "
          "span=[-64.000,64.000] (estimated) | estimate=160.000 range=[64.000,192.000] "
          "(estimated)");
    CHECK(text[2] ==
          "#3 t=50.000ms route=summit.lfo1>summit.filter.frequency | observed=128 "
          "(last-midi-value, input t=10.000ms) | lfo=- phase=- span=[-64.000,64.000] "
          "(unavailable) | estimate=- range=[64.000,192.000] (estimated) | limit: LFO phase is "
          "Free: the hardware phase cannot be known");
}

void test_rendering_keeps_observed_and_estimated_apart() {
    const auto fixture = reference_note_fixture();
    const auto html = render_preview_html({{fixture, run_fixture(fixture)}});
    CHECK(html.find("Observed (MIDI)") != std::string::npos);
    CHECK(html.find("Estimate (local model)") != std::string::npos);
    CHECK(html.find("class=\"observed\"") != std::string::npos);
    CHECK(html.find("class=\"estimate\"") != std::string::npos);
    CHECK(html.find("LFO phase is Free") != std::string::npos);
    CHECK(html.find("<script") == std::string::npos);
    CHECK(html.find("http") == std::string::npos); // self-contained, nothing fetched
}

void test_direct_use_never_reports_hardware() {
    LfoRoute route;
    route.route_id = "r";
    route.destination_id = "d";
    route.destination_min = 0;
    route.destination_max = 127;
    route.depth = -10; // negative depth inverts the offset, not the span
    route.rate_hz = 1.0;
    LfoPreview preview(route);
    preview.observe_base(0ms, 5);
    preview.set_phase_setting(0ms, 31);
    preview.note_on(0ms);
    const auto snapshot = preview.snapshot(0ms);
    CHECK(near(snapshot.lfo.current, -10) && near(snapshot.estimated_value, 0)); // clamped
    CHECK(near(snapshot.lfo.span_low, -10) && near(snapshot.lfo.span_high, 10));
    CHECK(snapshot.observed.provenance != Provenance::hardware);
    CHECK(snapshot.lfo.provenance != Provenance::hardware);
    CHECK(snapshot.estimate_provenance != Provenance::hardware);
    CHECK(preview.snapshot(1ms).sequence == 2);
}

} // namespace

int main() {
    test_phase_mapping_assumption_a3();
    test_waveforms();
    test_note_fixture_values();
    test_reset_forgets_everything();
    test_clock_fixture_values();
    test_clock_gaps();
    test_repeatable_output();
    test_rendering_keeps_observed_and_estimated_apart();
    test_direct_use_never_reports_hardware();
    return zenith::test::finish("ModulationTests");
}
