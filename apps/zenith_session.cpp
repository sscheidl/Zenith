// Puts a SummitSession on a physical MIDI port and runs a short script against it, for
// hardware sessions the owner has approved.
//
//   zenith_session --port <name> --mode single|multi
//                  --global <1-16> --part-a <1-16> --part-b <1-16>
//                  [--out <file>] [--label <text>] <step>...
//
// Steps are described in zenith/app/SessionScript.hpp: wait=, note=, mode=, part= and
// set=<parameter>:<value>[@a|@b].
//
// Guard rails: the whole command line is checked before any port is opened. All MIDI
// leaves through SummitSession::set_parameter, so the program can send the session's
// mapped parameters and nothing else: no SysEx, no Program Change, no notes. A script
// without a set step opens the input only and cannot transmit at all. The channels are
// never guessed; they must be given as shown on the Summit.
#include <zenith/app/SessionScript.hpp>

#include <taureon/transports/winmm/WinmmTransport.hpp>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace midi = taureon::midi;
using namespace zenith;

namespace {

int usage() {
    std::fputs("usage: zenith_session --port <name> --mode single|multi\n"
               "                      --global <1-16> --part-a <1-16> --part-b <1-16>\n"
               "                      [--out <file>] [--label <text>] <step>...\n"
               "  step: wait=<ms> | note=<text> | mode=single|multi | part=a|b |\n"
               "        set=<resonance|cutoff|lfo1-phase>:<value>[@a|@b]\n",
               stderr);
    return 2;
}

// A channel as shown on the Summit, 1-16, returned as 0-15.
std::optional<std::uint8_t> parse_channel(const std::string& text) {
    int value{};
    const auto* end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != end || value < 1 || value > 16) {
        return {};
    }
    return static_cast<std::uint8_t>(value - 1);
}

} // namespace

int main(int argc, char** argv) {
    std::string port;
    std::string out_path;
    std::string label;
    std::optional<summit::Mode> mode;
    std::optional<std::uint8_t> global;
    std::optional<std::uint8_t> part_a;
    std::optional<std::uint8_t> part_b;
    std::vector<app::ScriptStep> steps;
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument.rfind("--", 0) == 0) {
            if (index + 1 >= argc) return usage();
            const std::string value = argv[++index];
            if (argument == "--port") {
                port = value;
            } else if (argument == "--out") {
                out_path = value;
            } else if (argument == "--label") {
                label = value;
            } else if (argument == "--mode" && (value == "single" || value == "multi")) {
                mode = value == "single" ? summit::Mode::single : summit::Mode::multi;
            } else if (argument == "--global" && parse_channel(value)) {
                global = parse_channel(value);
            } else if (argument == "--part-a" && parse_channel(value)) {
                part_a = parse_channel(value);
            } else if (argument == "--part-b" && parse_channel(value)) {
                part_b = parse_channel(value);
            } else {
                std::fprintf(stderr, "refused option \"%s %s\"\n", argument.c_str(), value.c_str());
                return usage();
            }
            continue;
        }
        const auto step = app::parse_script_step(argument);
        if (!step) {
            std::fprintf(stderr, "refused step \"%s\"\n", argument.c_str());
            return usage();
        }
        steps.push_back(*step);
    }
    if (port.empty() || !mode || !global || !part_a || !part_b || steps.empty()) return usage();
    const bool sends = std::any_of(steps.begin(), steps.end(), [](const app::ScriptStep& step) {
        return step.kind == app::ScriptStep::Kind::set;
    });

    midi::winmm::WinmmTransport transport;
    const auto endpoints = transport.enumerate();
    if (!endpoints) {
        std::fprintf(stderr, "enumeration failed: %s\n", endpoints.error().message.c_str());
        return 1;
    }
    std::optional<midi::MidiRouteIdentity> input;
    std::optional<midi::MidiRouteIdentity> output;
    for (const auto& endpoint : endpoints.value()) {
        if (endpoint.display_name != port) continue;
        auto& slot = endpoint.identity.direction == midi::MidiDirection::input ? input : output;
        if (slot) {
            std::fprintf(stderr, "more than one port is named \"%s\"\n", port.c_str());
            return 1;
        }
        slot = endpoint.identity;
    }
    if (!input || (sends && !output)) {
        std::fprintf(stderr, "\"%s\" needs an input%s of that name\n", port.c_str(),
                     sends ? " and an output" : "");
        return 1;
    }

    std::ofstream file;
    if (!out_path.empty()) {
        file.open(out_path, std::ios::out | std::ios::trunc);
        if (!file) {
            std::fprintf(stderr, "cannot write %s\n", out_path.c_str());
            return 1;
        }
    }
    const auto emit = [&](const std::string& line) {
        std::puts(line.c_str());
        std::fflush(stdout);
        if (file.is_open()) file << line << '\n' << std::flush;
    };

    const auto start = std::chrono::steady_clock::now();
    const summit::SummitSession::Clock clock = [start] {
        return std::chrono::duration_cast<summit::Nanos>(std::chrono::steady_clock::now() - start);
    };
    summit::SessionConfig config;
    config.mode = *mode;
    config.channels = {*global, *part_a, *part_b};

    app::ScriptResult result;
    bool closed_cleanly = false;
    {
        summit::SummitSession session(transport, config, clock);
        midi::MidiConnectionRequest request;
        request.receive_route = input;
        if (sends) request.transmit_route = output;
        const auto opened = transport.open(request);
        if (!opened) {
            std::fprintf(stderr, "open failed: %s\n", opened.error().message.c_str());
            return 1;
        }
        emit("# zenith_session, port \"" + port + "\", " + summit::to_string(*mode) +
             ", channels global " + std::to_string(*global + 1) + ", part A " +
             std::to_string(*part_a + 1) + ", part B " + std::to_string(*part_b + 1) +
             (sends ? ", input and output open" : ", input only, nothing can be sent") +
             (label.empty() ? "" : ", label: " + label));
        emit("# columns: milliseconds since start, event, slot, parameter and value");

        const app::ScriptIo io{
            clock, [](const std::chrono::milliseconds time) { std::this_thread::sleep_for(time); },
            emit};
        result = app::run_session_script(session, steps, io);

        // Close before the session goes away, so no handler is still running in it.
        const auto closed = transport.close();
        closed_cleanly = static_cast<bool>(closed);
        const auto diagnostics = transport.diagnostics();
        emit("# transport: " + std::to_string(diagnostics.transmitted_messages) +
             " message(s) transmitted, " + std::to_string(diagnostics.delivered_messages) +
             " received, " + std::to_string(diagnostics.dropped_events) + " dropped" +
             (closed ? "" : ", close failed: " + closed.error().message));
    }
    return closed_cleanly && result.edits_refused == 0 ? 0 : 1;
}
