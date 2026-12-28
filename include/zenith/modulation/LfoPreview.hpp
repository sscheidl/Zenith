#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// A local model of one LFO acting on one control. It is a preview: nothing in this
// header or its implementation can send MIDI, and the library that holds it links no
// transport at all. Observed values and estimates travel side by side and are never
// merged into one number without a provenance label.
namespace zenith::modulation {

using Nanos = std::chrono::nanoseconds;

// Display states from the Zenith design (taureon-design.md, Modulation Visualization
// Engine). `hardware` is reserved for verified device telemetry; no stock Summit path
// for it is known, so milestone 1 never produces it.
enum class Provenance : std::uint8_t {
    hardware,
    estimated,
    last_midi_value,
    stale,
    unavailable,
};

// Shapes of this model. Whether they match the Summit's LFO shapes, polarity and
// start point is NOT MEASURED (assumption A6).
enum class Waveform : std::uint8_t { sine, triangle, sawtooth, square };

enum class TimeAuthority : std::uint8_t {
    free_rate,  // rate in Hz against the monotonic timebase
    midi_clock, // cycles per quarter note, advanced by timestamped MIDI clock (24 ppqn)
};

struct LfoRoute {
    std::string route_id;       // e.g. "summit.lfo1>summit.filter.frequency"
    std::string destination_id; // stable parameter ID of the control
    int destination_min{};
    int destination_max{};
    Waveform waveform{Waveform::triangle};
    // Peak deviation in destination units. The mapping from a Summit depth parameter
    // to these units is NOT MEASURED; the fixture supplies the number (assumption A6).
    double depth{};
    TimeAuthority authority{TimeAuthority::free_rate};
    double rate_hz{};         // free_rate; the Summit rate-to-Hz mapping is NOT MEASURED
    double cycles_per_beat{}; // midi_clock
    Nanos base_stale_after{std::chrono::seconds(5)};
    Nanos clock_timeout{std::chrono::milliseconds(500)};
};

// LFO 1 Phase, raw 0-120 (NRPN 0:70). The user guide gives "Free; 0deg to 357deg (in
// 3deg increments)", 121 settings. Assumption A3: raw 0 is Free and raw n is (n-1)*3
// degrees. Returns the start phase in cycles, or nothing for Free or out of range.
[[nodiscard]] std::optional<double> start_phase_cycles(std::uint16_t raw_phase) noexcept;

// Unipolar helper for tests and rendering: waveform value in [-1, 1] at a phase in cycles.
[[nodiscard]] double waveform_value(Waveform waveform, double phase_cycles) noexcept;

struct ObservedBase {
    std::optional<int> value;                    // last value seen in MIDI, never an estimate
    Provenance provenance{Provenance::unavailable}; // last_midi_value, stale or unavailable
    std::optional<Nanos> last_input;
};

struct LfoContribution {
    Provenance provenance{Provenance::unavailable}; // estimated or unavailable
    std::optional<double> current;     // signed offset now; unset when the phase is unknown
    std::optional<double> phase_cycles;
    double span_low{};                 // the offset stays within [span_low, span_high]
    double span_high{};
    std::string limit;                 // why `current` is unset, in plain words
};

struct ModulationSnapshot {
    std::uint64_t sequence{};
    Nanos time{};
    std::string route_id;
    std::string destination_id;
    ObservedBase observed;
    LfoContribution lfo;
    // Estimates of the modulated control, clamped to the destination range. Unset
    // without an observed base. Their provenance is estimated, stale or unavailable.
    std::optional<double> estimated_value;
    std::optional<double> estimated_low;
    std::optional<double> estimated_high;
    Provenance estimate_provenance{Provenance::unavailable};
};

class LfoPreview {
public:
    explicit LfoPreview(LfoRoute route);

    // Inputs carry the time at which they were observed. Time must not run backwards.
    void observe_base(Nanos time, int value);
    void set_phase_setting(Nanos time, std::uint16_t raw_phase);
    void note_on(Nanos time);
    void clock_tick(Nanos time);
    void transport_start(Nanos time);
    void transport_continue(Nanos time);
    void transport_stop(Nanos time);
    // Input was lost: ticks or a key press may be missing, so the phase is unknown
    // until the next retrigger. Values observed so far stay.
    void input_lost(Nanos time);
    // Patch, part or connection change: forget everything observed so far.
    void reset();

    [[nodiscard]] ModulationSnapshot snapshot(Nanos now);
    [[nodiscard]] const LfoRoute& route() const noexcept { return route_; }

private:
    [[nodiscard]] std::optional<double> phase_at(Nanos now, std::string& limit) const;

    LfoRoute route_;
    std::uint64_t next_sequence_{1};
    std::optional<int> base_;
    std::optional<Nanos> base_time_;
    std::optional<std::uint16_t> phase_setting_; // unset: never observed
    // free_rate: phase at anchor_time_. midi_clock: phase at the last tick.
    std::optional<double> anchor_phase_;
    Nanos anchor_time_{};
    std::optional<Nanos> last_tick_;
    bool clock_stopped_{};
};

[[nodiscard]] const char* to_string(Provenance provenance) noexcept;
[[nodiscard]] const char* to_string(Waveform waveform) noexcept;

// One line per snapshot, stable across runs; the fixture tests compare these.
[[nodiscard]] std::string format_snapshot(const ModulationSnapshot& snapshot);

// A deterministic input script.
enum class FixtureEventKind : std::uint8_t {
    base_value,    // value: observed control value
    phase_setting, // value: raw LFO phase 0-120
    note_on,
    clock_tick,
    transport_start,
    transport_continue,
    transport_stop,
    reset,
    sample,        // take a snapshot
};

struct FixtureEvent {
    Nanos time{};
    FixtureEventKind kind{};
    int value{};
};

struct Fixture {
    std::string name;
    LfoRoute route;
    std::vector<FixtureEvent> events; // ordered by time
};

[[nodiscard]] std::vector<ModulationSnapshot> run_fixture(const Fixture& fixture);

// The reference fixtures of milestone 1: a free-rate triangle with key retrigger, and
// a clock-synchronised one with stop, continue and a missing clock.
[[nodiscard]] Fixture reference_note_fixture();
[[nodiscard]] Fixture reference_clock_fixture();

} // namespace zenith::modulation
