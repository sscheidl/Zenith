// SummitSession with handlers arriving on several threads at once, while the owner
// sends edits and a reader polls. A transport delivers one stream in order, so each
// MIDI channel is fed by exactly one thread here; the threads only differ in channel.
// The checks are invariants that must hold under any interleaving, not event counts:
// the polled queues are bounded and may drop their oldest entries under load.
#include "Check.hpp"
#include "FakeTransport.hpp"

#include <zenith/summit/SummitSession.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

using namespace zenith::summit;
using zenith::test::FakeTransport;

namespace {

constexpr int rounds = 20'000;

void run_once() {
    FakeTransport transport;
    static_cast<void>(transport.open({}));
    transport.set_loopback(true); // editor sends come back from inside send()

    std::atomic<std::int64_t> ticks{0};
    SessionConfig config;
    config.mode = Mode::multi;
    config.channels = {0, 1, 2};
    // Wide enough that no echo can expire while the test runs on a loaded machine.
    config.echo_window = std::chrono::hours(1);
    SummitSession session(transport, config, [&] { return Nanos{ticks.fetch_add(1) + 1}; });

    std::atomic<bool> stop{false};
    std::atomic<int> bad_events{0};
    std::atomic<int> bad_values{0};

    // Part A's channel: filter frequency as CC pairs, as the device would send a sweep.
    std::thread part_a([&] {
        for (int round = 0; round < rounds; ++round) {
            const auto bytes = split_pair(static_cast<std::uint16_t>(round % 256));
            transport.receive({0xb1, 29, bytes.first});
            transport.receive({0xb1, 61, bytes.second});
        }
    });
    // Part B's channel: LFO 1 phase as NRPN sequences, plus notes and clock.
    std::thread part_b([&] {
        for (int round = 0; round < rounds; ++round) {
            transport.receive({0xb2, 99, 0});
            transport.receive({0xb2, 98, 70});
            transport.receive({0xb2, 6, static_cast<std::uint8_t>(round % 121)});
            if (round % 16 == 0) transport.receive({0x92, 60, 100});
            if (round % 4 == 0) transport.receive({0xf8});
        }
    });
    // The owner: resonance edits to Part A. Their echoes arrive on Part A's channel
    // between the halves of the device's pairs.
    std::thread editor([&] {
        for (int round = 0; round < rounds; ++round) {
            const auto origin = round % 2 == 0 ? Origin::editor : Origin::host;
            if (!session.set_parameter(ParamId::filter_resonance,
                                       static_cast<std::uint16_t>(round % 128), origin, Part::a)) {
                ++bad_values;
            }
            if (round % 64 == 0) static_cast<void>(session.select_part(Part::b));
            if (round % 64 == 32) static_cast<void>(session.select_part(Part::a));
        }
    });
    // A user interface polling state and queues.
    std::thread reader([&] {
        while (!stop.load()) {
            for (const auto& event : session.drain_events()) {
                switch (event.kind) {
                case EventKind::device_edit:
                    // Resonance on Part A only ever comes from the editor here.
                    if (event.slot == Slot::part_a && event.param == ParamId::filter_resonance) {
                        ++bad_events;
                    }
                    break;
                case EventKind::echo:
                case EventKind::local_edit:
                case EventKind::queue_overflow: // this reader may fall behind
                    break;
                default:
                    // No sequence may be torn, misrouted, out of range or expired.
                    ++bad_events;
                    break;
                }
            }
            static_cast<void>(session.drain_performance());
            const auto frequency = session.parameter(Slot::part_a, ParamId::filter_frequency);
            const auto phase = session.parameter(Slot::part_b, ParamId::lfo1_phase);
            const auto resonance = session.parameter(Slot::part_a, ParamId::filter_resonance);
            if (frequency.value && (*frequency.value > 255 || frequency.origin != Origin::device)) {
                ++bad_values;
            }
            if (phase.value && (*phase.value > 120 || phase.origin != Origin::device)) ++bad_values;
            if (resonance.value && (*resonance.value > 127 || resonance.origin == Origin::device)) {
                ++bad_values;
            }
            static_cast<void>(session.active_slot());
            static_cast<void>(session.pending_echo_count());
        }
    });

    part_a.join();
    part_b.join();
    editor.join();
    stop.store(true);
    reader.join();

    CHECK(bad_events.load() == 0);
    CHECK(bad_values.load() == 0);

    // Final state: the last value of each stream, with the right origin.
    const auto frequency = session.parameter(Slot::part_a, ParamId::filter_frequency);
    CHECK(frequency.value == (rounds - 1) % 256 && frequency.origin == Origin::device);
    const auto phase = session.parameter(Slot::part_b, ParamId::lfo1_phase);
    CHECK(phase.value == (rounds - 1) % 121 && phase.origin == Origin::device);
    const auto resonance = session.parameter(Slot::part_a, ParamId::filter_resonance);
    CHECK(resonance.value == (rounds - 1) % 128);
    CHECK(resonance.origin == Origin::host && resonance.echo_confirmed);
    // Nothing crossed over to the other part or to the Single slot.
    CHECK(!session.parameter(Slot::part_b, ParamId::filter_frequency).value);
    CHECK(!session.parameter(Slot::part_b, ParamId::filter_resonance).value);
    CHECK(!session.parameter(Slot::part_a, ParamId::lfo1_phase).value);
    CHECK(!session.parameter(Slot::single, ParamId::filter_frequency).value);
    // Every echo was matched, and exactly the editor's messages were transmitted.
    CHECK(session.pending_echo_count() == 0);
    CHECK(transport.sent().size() == static_cast<std::size_t>(rounds));
    for (const auto& event : session.drain_events()) {
        CHECK(event.kind == EventKind::device_edit || event.kind == EventKind::echo ||
              event.kind == EventKind::local_edit || event.kind == EventKind::queue_overflow);
    }
}

// Every note follows its own phase change. A drain must never return the note while
// the change that came before it is still queued.
void drain_keeps_notes_behind_their_changes() {
    FakeTransport transport;
    static_cast<void>(transport.open({}));
    SessionConfig config;
    config.channels = {0, 1, 2};
    SummitSession session(transport, config, [] {
        return std::chrono::duration_cast<Nanos>(
            std::chrono::steady_clock::now().time_since_epoch());
    });
    constexpr int pairs = 20000;
    std::atomic<bool> done{false};
    std::thread device([&] {
        for (int index = 0; index < pairs; ++index) {
            transport.receive({0xb0, 99, 0});
            transport.receive({0xb0, 98, 70});
            transport.receive({0xb0, 6, static_cast<std::uint8_t>(index % 121)});
            transport.receive({0x90, 60, 100});
        }
        done.store(true);
    });
    long long changes = 0;
    long long notes = 0;
    int overtaken = 0;
    bool overflow = false;
    for (bool last = false; !last;) {
        last = done.load();
        const auto batch = session.drain();
        for (const auto& event : batch.events) {
            if (event.kind == EventKind::device_edit) ++changes;
            if (event.kind == EventKind::queue_overflow) overflow = true;
        }
        notes += static_cast<long long>(batch.performance.size());
        if (!overflow && notes > changes) ++overtaken;
    }
    device.join();
    CHECK(overtaken == 0);
    if (!overflow) CHECK(changes == pairs && notes == pairs);
}

} // namespace

int main() {
    drain_keeps_notes_behind_their_changes();
    for (int repeat = 0; repeat < 5; ++repeat) run_once();
    return zenith::test::finish("SessionStressTests");
}
