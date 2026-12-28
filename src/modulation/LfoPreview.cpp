#include <zenith/modulation/LfoPreview.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <utility>

namespace zenith::modulation {
namespace {

constexpr double ticks_per_beat = 24.0;

double wrap(const double phase) noexcept { return phase - std::floor(phase); }

double seconds(const Nanos duration) noexcept {
    return static_cast<double>(duration.count()) / 1e9;
}

// Avoids "-0.000" in formatted output.
double tidy(const double value) noexcept { return std::fabs(value) < 0.0005 ? 0.0 : value; }

std::string milliseconds(const Nanos time) {
    const auto micros = time.count() / 1000;
    char buffer[48];
    std::snprintf(buffer, sizeof buffer, "%lld.%03lld", static_cast<long long>(micros / 1000),
                  static_cast<long long>(micros % 1000));
    return buffer;
}

std::string number(const double value) {
    char buffer[48];
    std::snprintf(buffer, sizeof buffer, "%.3f", tidy(value));
    return buffer;
}

} // namespace

std::optional<double> start_phase_cycles(const std::uint16_t raw_phase) noexcept {
    if (raw_phase == 0 || raw_phase > 120) return std::nullopt;
    return static_cast<double>(raw_phase - 1) * 3.0 / 360.0;
}

double waveform_value(const Waveform waveform, const double phase_cycles) noexcept {
    const double phase = wrap(phase_cycles);
    switch (waveform) {
    case Waveform::sine:
        return std::sin(2.0 * std::numbers::pi * phase);
    case Waveform::triangle:
        if (phase < 0.25) return 4.0 * phase;
        if (phase < 0.75) return 2.0 - 4.0 * phase;
        return 4.0 * phase - 4.0;
    case Waveform::sawtooth:
        return 2.0 * phase - 1.0;
    case Waveform::square:
        return phase < 0.5 ? 1.0 : -1.0;
    }
    return 0.0;
}

LfoPreview::LfoPreview(LfoRoute route) : route_(std::move(route)) {}

void LfoPreview::observe_base(const Nanos time, const int value) {
    base_ = value;
    base_time_ = time;
}

void LfoPreview::set_phase_setting(const Nanos, const std::uint16_t raw_phase) {
    phase_setting_ = raw_phase;
    // The retrigger rule changed; the running phase is unknown until the next retrigger.
    anchor_phase_.reset();
}

void LfoPreview::note_on(const Nanos time) {
    // Assumption A5: every observed key press restarts the model at the set phase.
    // Per-voice LFO state and legato behaviour are NOT MEASURED.
    anchor_phase_ = phase_setting_ ? start_phase_cycles(*phase_setting_) : std::nullopt;
    anchor_time_ = time;
}

void LfoPreview::clock_tick(const Nanos time) {
    // A gap is a discontinuity for a clock-driven phase: do not carry it across. A
    // free-rate phase runs on the monotonic timebase and is unaffected, and a phase
    // anchored after the last tick (a start or key press during the gap) is still fresh.
    if (route_.authority == TimeAuthority::midi_clock && last_tick_ &&
        time - *last_tick_ > route_.clock_timeout && anchor_time_ <= *last_tick_) {
        anchor_phase_.reset();
    }
    last_tick_ = time;
    if (route_.authority == TimeAuthority::midi_clock && !clock_stopped_ && anchor_phase_) {
        anchor_phase_ = wrap(*anchor_phase_ + route_.cycles_per_beat / ticks_per_beat);
    }
}

void LfoPreview::transport_start(const Nanos time) {
    clock_stopped_ = false;
    if (route_.authority == TimeAuthority::midi_clock) {
        anchor_phase_ = phase_setting_ ? start_phase_cycles(*phase_setting_) : std::nullopt;
        anchor_time_ = time;
    }
}

void LfoPreview::transport_continue(const Nanos) { clock_stopped_ = false; }

void LfoPreview::transport_stop(const Nanos) { clock_stopped_ = true; }

void LfoPreview::input_lost(const Nanos) { anchor_phase_.reset(); }

void LfoPreview::reset() {
    base_.reset();
    base_time_.reset();
    phase_setting_.reset();
    anchor_phase_.reset();
    anchor_time_ = {};
    last_tick_.reset();
    clock_stopped_ = false;
}

std::optional<double> LfoPreview::phase_at(const Nanos now, std::string& limit) const {
    if (route_.authority == TimeAuthority::midi_clock) {
        if (clock_stopped_) {
            limit = "MIDI clock stopped";
            return std::nullopt;
        }
        if (!last_tick_) {
            limit = "no MIDI clock observed";
            return std::nullopt;
        }
        if (now - *last_tick_ > route_.clock_timeout) {
            limit = "MIDI clock missing";
            return std::nullopt;
        }
    }
    if (!phase_setting_) {
        limit = "LFO phase setting not observed";
        return std::nullopt;
    }
    if (!start_phase_cycles(*phase_setting_)) {
        limit = "LFO phase is Free: the hardware phase cannot be known";
        return std::nullopt;
    }
    if (!anchor_phase_) {
        limit = "no retrigger observed since the last change or gap";
        return std::nullopt;
    }
    if (route_.authority == TimeAuthority::midi_clock) return *anchor_phase_;
    return wrap(*anchor_phase_ + route_.rate_hz * seconds(now - anchor_time_));
}

ModulationSnapshot LfoPreview::snapshot(const Nanos now) {
    ModulationSnapshot result;
    result.sequence = next_sequence_++;
    result.time = now;
    result.route_id = route_.route_id;
    result.destination_id = route_.destination_id;

    result.observed.value = base_;
    result.observed.last_input = base_time_;
    if (base_ && base_time_) {
        result.observed.provenance = now - *base_time_ > route_.base_stale_after
                                         ? Provenance::stale
                                         : Provenance::last_midi_value;
    }

    const double reach = std::fabs(route_.depth);
    result.lfo.span_low = -reach;
    result.lfo.span_high = reach;
    if (const auto phase = phase_at(now, result.lfo.limit)) {
        result.lfo.phase_cycles = *phase;
        result.lfo.current = route_.depth * waveform_value(route_.waveform, *phase);
        result.lfo.provenance = Provenance::estimated;
    }

    if (base_) {
        const auto clamp = [&](const double value) {
            return std::clamp(value, static_cast<double>(route_.destination_min),
                              static_cast<double>(route_.destination_max));
        };
        result.estimated_low = clamp(*base_ - reach);
        result.estimated_high = clamp(*base_ + reach);
        if (result.lfo.current) result.estimated_value = clamp(*base_ + *result.lfo.current);
        result.estimate_provenance = result.observed.provenance == Provenance::stale
                                         ? Provenance::stale
                                         : Provenance::estimated;
    }
    return result;
}

const char* to_string(const Provenance provenance) noexcept {
    switch (provenance) {
    case Provenance::hardware: return "hardware";
    case Provenance::estimated: return "estimated";
    case Provenance::last_midi_value: return "last-midi-value";
    case Provenance::stale: return "stale";
    case Provenance::unavailable: return "unavailable";
    }
    return "";
}

const char* to_string(const Waveform waveform) noexcept {
    switch (waveform) {
    case Waveform::sine: return "sine";
    case Waveform::triangle: return "triangle";
    case Waveform::sawtooth: return "sawtooth";
    case Waveform::square: return "square";
    }
    return "";
}

std::string format_snapshot(const ModulationSnapshot& snapshot) {
    std::string line = "#" + std::to_string(snapshot.sequence) + " t=" +
                       milliseconds(snapshot.time) + "ms route=" + snapshot.route_id;
    line += " | observed=";
    line += snapshot.observed.value ? std::to_string(*snapshot.observed.value) : "-";
    line += std::string(" (") + to_string(snapshot.observed.provenance);
    if (snapshot.observed.last_input) {
        line += ", input t=" + milliseconds(*snapshot.observed.last_input) + "ms";
    }
    line += ") | lfo=";
    line += snapshot.lfo.current ? number(*snapshot.lfo.current) : "-";
    line += " phase=";
    line += snapshot.lfo.phase_cycles ? number(*snapshot.lfo.phase_cycles) : "-";
    line += " span=[" + number(snapshot.lfo.span_low) + "," + number(snapshot.lfo.span_high) +
            "] (" + to_string(snapshot.lfo.provenance) + ")";
    line += " | estimate=";
    line += snapshot.estimated_value ? number(*snapshot.estimated_value) : "-";
    line += " range=";
    line += snapshot.estimated_low && snapshot.estimated_high
                ? "[" + number(*snapshot.estimated_low) + "," + number(*snapshot.estimated_high) +
                      "]"
                : "-";
    line += std::string(" (") + to_string(snapshot.estimate_provenance) + ")";
    if (!snapshot.lfo.limit.empty()) line += " | limit: " + snapshot.lfo.limit;
    return line;
}

std::vector<ModulationSnapshot> run_fixture(const Fixture& fixture) {
    LfoPreview preview(fixture.route);
    std::vector<ModulationSnapshot> snapshots;
    for (const auto& event : fixture.events) {
        switch (event.kind) {
        case FixtureEventKind::base_value:
            preview.observe_base(event.time, event.value);
            break;
        case FixtureEventKind::phase_setting:
            preview.set_phase_setting(event.time, static_cast<std::uint16_t>(event.value));
            break;
        case FixtureEventKind::note_on:
            preview.note_on(event.time);
            break;
        case FixtureEventKind::clock_tick:
            preview.clock_tick(event.time);
            break;
        case FixtureEventKind::transport_start:
            preview.transport_start(event.time);
            break;
        case FixtureEventKind::transport_continue:
            preview.transport_continue(event.time);
            break;
        case FixtureEventKind::transport_stop:
            preview.transport_stop(event.time);
            break;
        case FixtureEventKind::reset:
            preview.reset();
            break;
        case FixtureEventKind::sample:
            snapshots.push_back(preview.snapshot(event.time));
            break;
        }
    }
    return snapshots;
}

namespace {

constexpr Nanos us(const long long value) { return std::chrono::microseconds(value); }

LfoRoute filter_route() {
    LfoRoute route;
    route.route_id = "summit.lfo1>summit.filter.frequency";
    route.destination_id = "summit.filter.frequency";
    route.destination_min = 0;
    route.destination_max = 255;
    route.waveform = Waveform::triangle;
    return route;
}

} // namespace

Fixture reference_note_fixture() {
    using K = FixtureEventKind;
    Fixture fixture;
    fixture.name = "free-rate triangle, 2 Hz, depth 64, key retrigger";
    fixture.route = filter_route();
    fixture.route.depth = 64.0;
    fixture.route.authority = TimeAuthority::free_rate;
    fixture.route.rate_hz = 2.0;
    fixture.route.base_stale_after = std::chrono::seconds(2);
    fixture.events = {
        {us(0), K::sample, 0},            // nothing observed
        {us(10'000), K::base_value, 128},
        {us(20'000), K::sample, 0},       // base known, phase setting not observed
        {us(30'000), K::phase_setting, 0}, // Free
        {us(40'000), K::note_on, 0},
        {us(50'000), K::sample, 0},       // Free: range only
        {us(60'000), K::phase_setting, 1}, // 0 degrees
        {us(100'000), K::note_on, 0},
        {us(100'000), K::sample, 0},      // phase 0
        {us(162'500), K::sample, 0},      // phase 0.125
        {us(225'000), K::sample, 0},      // phase 0.25, peak
        {us(350'000), K::sample, 0},      // phase 0.5
        {us(475'000), K::sample, 0},      // phase 0.75, trough
        {us(500'000), K::note_on, 0},     // retrigger resets the phase
        {us(562'500), K::sample, 0},      // phase 0.125 again
        {us(600'000), K::phase_setting, 31}, // 90 degrees
        {us(650'000), K::sample, 0},      // setting changed, no retrigger yet
        {us(700'000), K::note_on, 0},
        {us(700'000), K::sample, 0},      // starts at the peak
        {us(750'000), K::base_value, 240},
        {us(762'500), K::sample, 0},      // phase 0.375, clamped at 255
        {us(3'000'000), K::sample, 0},    // base input is stale
        {us(3'100'000), K::reset, 0},
        {us(3'110'000), K::sample, 0},    // unavailable again
    };
    return fixture;
}

Fixture reference_clock_fixture() {
    using K = FixtureEventKind;
    Fixture fixture;
    fixture.name = "clock-synchronised triangle, 1 cycle per beat, depth 40";
    fixture.route = filter_route();
    fixture.route.depth = 40.0;
    fixture.route.authority = TimeAuthority::midi_clock;
    fixture.route.cycles_per_beat = 1.0;
    fixture.route.clock_timeout = std::chrono::milliseconds(100);
    auto& events = fixture.events;
    const auto ticks = [&](const long long first_ms, const long long last_ms) {
        for (auto ms = first_ms; ms <= last_ms; ms += 20) {
            events.push_back({us(ms * 1000), K::clock_tick, 0});
        }
    };
    events.push_back({us(0), K::base_value, 100});
    events.push_back({us(0), K::phase_setting, 1});
    events.push_back({us(5'000), K::sample, 0});    // no clock observed
    events.push_back({us(10'000), K::transport_start, 0});
    ticks(20, 120);                                 // 6 ticks: phase 0.25
    events.push_back({us(125'000), K::sample, 0});
    ticks(140, 240);                                // 6 more: phase 0.5
    events.push_back({us(245'000), K::sample, 0});
    events.push_back({us(250'000), K::transport_stop, 0});
    ticks(260, 280);                                // ignored while stopped
    events.push_back({us(285'000), K::sample, 0});  // clock stopped
    events.push_back({us(290'000), K::transport_continue, 0});
    ticks(300, 400);                                // 6 ticks: phase 0.75
    events.push_back({us(405'000), K::sample, 0});
    events.push_back({us(600'000), K::sample, 0});  // clock missing
    ticks(620, 620);                                // clock returns after a gap
    events.push_back({us(625'000), K::sample, 0});  // phase not carried across the gap
    events.push_back({us(700'000), K::transport_start, 0});
    events.push_back({us(705'000), K::sample, 0});  // restarted at phase 0
    return fixture;
}

} // namespace zenith::modulation
