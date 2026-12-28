// Receive-only MIDI capture for hardware sessions.
//
//   zenith_listen --list
//   zenith_listen --in <port name> --seconds <n> [--out <file>] [--label <text>]
//
// The tool opens one WinMM input and nothing else. The connection request carries no
// transmit route and the program contains no call to send(), so it cannot write to a
// device. Every received message is logged as raw bytes with a monotonic timestamp;
// nothing is interpreted. Timing clock (F8) and active sensing (FE) are counted and
// not listed.
#include <taureon/transports/winmm/WinmmTransport.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <variant>
#include <vector>

namespace midi = taureon::midi;
using Clock = std::chrono::steady_clock;

namespace {

struct Captured {
    Clock::time_point time;
    std::string text;
};

std::string hex(const std::vector<std::uint8_t>& bytes) {
    static const char digits[] = "0123456789abcdef";
    std::string text;
    text.reserve(bytes.size() * 3);
    for (const auto byte : bytes) {
        if (!text.empty()) text += ' ';
        text += digits[byte >> 4];
        text += digits[byte & 0x0f];
    }
    return text;
}

int usage() {
    std::fputs("usage: zenith_listen --list\n"
               "       zenith_listen --in <port name> --seconds <n> [--out <file>] "
               "[--label <text>]\n",
               stderr);
    return 2;
}

int list_endpoints(midi::winmm::WinmmTransport& transport) {
    const auto endpoints = transport.enumerate();
    if (!endpoints) {
        std::fprintf(stderr, "enumeration failed: %s\n", endpoints.error().message.c_str());
        return 1;
    }
    for (const auto& endpoint : endpoints.value()) {
        std::printf("%-6s %s\n", midi::to_string(endpoint.identity.direction),
                    endpoint.display_name.c_str());
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    bool list = false;
    std::string port;
    std::string out_path;
    std::string label;
    long seconds = 0;
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        const auto next = [&]() -> const char* {
            return index + 1 < argc ? argv[++index] : nullptr;
        };
        if (argument == "--list") {
            list = true;
        } else if (argument == "--in" || argument == "--out" || argument == "--label" ||
                   argument == "--seconds") {
            const char* value = next();
            if (value == nullptr) return usage();
            if (argument == "--in") port = value;
            if (argument == "--out") out_path = value;
            if (argument == "--label") label = value;
            if (argument == "--seconds") seconds = std::strtol(value, nullptr, 10);
        } else {
            return usage();
        }
    }

    midi::winmm::WinmmTransport transport;
    if (list) return list_endpoints(transport);
    if (port.empty() || seconds <= 0 || seconds > 3600) return usage();

    const auto endpoints = transport.enumerate();
    if (!endpoints) {
        std::fprintf(stderr, "enumeration failed: %s\n", endpoints.error().message.c_str());
        return 1;
    }
    std::optional<midi::MidiRouteIdentity> route;
    for (const auto& endpoint : endpoints.value()) {
        if (endpoint.identity.direction != midi::MidiDirection::input) continue;
        if (endpoint.display_name != port) continue;
        if (route) {
            std::fprintf(stderr, "more than one input is named \"%s\"\n", port.c_str());
            return 1;
        }
        route = endpoint.identity;
    }
    if (!route) {
        std::fprintf(stderr, "no input named \"%s\"; see --list\n", port.c_str());
        return 1;
    }

    std::mutex mutex;
    std::vector<Captured> queue;
    std::uint64_t clocks = 0;
    std::uint64_t sensing = 0;
    transport.set_message_handler([&](const midi::NativeMidiMessage& message) {
        const auto now = Clock::now();
        const auto* midi1 = std::get_if<midi::Midi1NativeMessage>(&message.data);
        std::scoped_lock lock(mutex);
        if (midi1 == nullptr) {
            queue.push_back({now, "(UMP message, not listed)"});
            return;
        }
        if (midi1->bytes.size() == 1 && midi1->bytes[0] == 0xf8) {
            ++clocks;
            return;
        }
        if (midi1->bytes.size() == 1 && midi1->bytes[0] == 0xfe) {
            ++sensing;
            return;
        }
        queue.push_back({now, hex(midi1->bytes)});
    });
    transport.set_stream_event_handler([&](const midi::MidiStreamEvent& event) {
        const auto* loss = std::get_if<midi::MidiDataLossEvent>(&event.payload);
        if (loss == nullptr) return;
        const auto now = Clock::now();
        std::scoped_lock lock(mutex);
        queue.push_back({now, "DATA LOSS: " + loss->detail});
    });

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

    midi::MidiConnectionRequest request;
    request.receive_route = route; // no transmit route: nothing can be sent
    const auto opened = transport.open(request);
    if (!opened) {
        std::fprintf(stderr, "open failed: %s\n", opened.error().message.c_str());
        return 1;
    }
    const auto start = Clock::now();
    emit("# zenith_listen, receive only; input \"" + port + "\", " + std::to_string(seconds) +
         " s" + (label.empty() ? "" : ", label: " + label));
    emit("# columns: milliseconds since open, raw bytes (hex)");

    std::uint64_t listed = 0;
    const auto drain = [&] {
        std::vector<Captured> batch;
        {
            std::scoped_lock lock(mutex);
            batch.swap(queue);
        }
        for (const auto& item : batch) {
            const auto micros =
                std::chrono::duration_cast<std::chrono::microseconds>(item.time - start).count();
            char stamp[32];
            std::snprintf(stamp, sizeof stamp, "%9.3f  ", static_cast<double>(micros) / 1000.0);
            emit(stamp + item.text);
            ++listed;
        }
    };
    const auto end = start + std::chrono::seconds(seconds);
    while (Clock::now() < end) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        drain();
    }

    const auto closed = transport.close();
    drain();
    const auto diagnostics = transport.diagnostics();
    std::uint64_t clock_count = 0;
    std::uint64_t sensing_count = 0;
    {
        std::scoped_lock lock(mutex);
        clock_count = clocks;
        sensing_count = sensing;
    }
    emit("# end: " + std::to_string(listed) + " message(s) listed, " +
         std::to_string(clock_count) + " timing clock, " + std::to_string(sensing_count) +
         " active sensing, " + std::to_string(diagnostics.dropped_events) + " dropped, " +
         std::to_string(diagnostics.transmitted_messages) + " transmitted" +
         (closed ? "" : ", close failed: " + closed.error().message));
    transport.set_message_handler({});
    transport.set_stream_event_handler({});
    return closed ? 0 : 1;
}
