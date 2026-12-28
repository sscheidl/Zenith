// Links the engine's installed WinMM transport and puts a SummitSession on top of it
// through the same IMidiTransport seam the fake uses. This is a link and boundary test,
// not a hardware test:
//
//   - open() is never called, so no MIDI port is opened and nothing can be sent;
//   - enumerate() only asks Windows which ports exist. The test passes with any
//     number of ports, including none, and prints the counts only.
//
// It is the one place in milestone 1 where a physical backend is linked. The Zenith
// libraries themselves still link the engine's Core component alone.
#include "Check.hpp"

#include <zenith/summit/SummitSession.hpp>

#include <taureon/transports/winmm/WinmmTransport.hpp>

#include <algorithm>
#include <cstdio>

using namespace zenith::summit;
namespace midi = taureon::midi;

int main() {
    midi::winmm::WinmmTransport transport;
    CHECK(transport.backend() == midi::MidiBackend::winmm);
    const auto capabilities = transport.capabilities();
    CHECK(capabilities.supports_input && capabilities.supports_output);
    CHECK(capabilities.supports_midi1 && !capabilities.supports_ump);
    CHECK(transport.state() == midi::TransportState::closed);

    const auto endpoints = transport.enumerate();
    CHECK(endpoints);
    if (endpoints) {
        const auto inputs = std::count_if(
            endpoints.value().begin(), endpoints.value().end(), [](const auto& endpoint) {
                return endpoint.identity.direction == midi::MidiDirection::input;
            });
        std::printf("WinMM enumeration: %zu endpoint(s), %lld input(s), none opened\n",
                    endpoints.value().size(), static_cast<long long>(inputs));
        for (const auto& endpoint : endpoints.value()) {
            CHECK(endpoint.identity.backend == midi::MidiBackend::winmm);
            CHECK(midi::is_valid(endpoint.identity));
        }
    }
    CHECK(transport.state() == midi::TransportState::closed); // enumerating opens nothing

    {
        // The session accepts the real backend unchanged. With the transport closed an
        // edit is refused by the transport, is not recorded as a value and leaves no
        // expected echo behind.
        SessionConfig config;
        config.mode = Mode::multi;
        config.channels = {0, 1, 2};
        SummitSession session(transport, config, [] { return Nanos{1}; });

        const auto refused = session.set_parameter(ParamId::filter_frequency, 200);
        CHECK(!refused);
        CHECK(!session.parameter(Slot::part_a, ParamId::filter_frequency).value);
        CHECK(session.pending_echo_count() == 0);
        const auto events = session.drain_events();
        CHECK(events.size() == 1 && events[0].kind == EventKind::send_failed);
        if (!events.empty()) {
            CHECK(events[0].detail.find("0 of 2") != std::string::npos);
        }
        CHECK(transport.diagnostics().transmitted_messages == 0);
        CHECK(transport.state() == midi::TransportState::closed);
    }
    // The session has released its handlers; destroying the transport is now safe.
    return zenith::test::finish("WinmmBoundaryTests");
}
