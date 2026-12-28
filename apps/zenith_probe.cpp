// Sends a short, fixed script of control changes to one MIDI port and logs everything
// that comes back, for hardware sessions the owner has approved.
//
//   zenith_probe --port <name> [--out <file>] [--label <text>] <step>...
//
// A step is either
//   wait=<milliseconds>          pause, at most 60000
//   note=<text>                  a line in the log, nothing sent
//   <hex bytes, comma separated> one message, e.g. b0,4f,40
//   read=single                  ask for the Single edit buffer (SysEx command 40)
//   read=multi                   ask for the Multi edit buffer (SysEx command 42)
//
// Guard rail: only control changes (Bn) and note on/off (9n, 8n) with two data bytes
// below 80 are accepted, plus the two fixed read requests behind read=. Program changes,
// any other SysEx and everything else are refused before any port is opened, so the tool
// can alter the edit buffer and nothing stored. A sustain or sostenuto pedal the script
// left on is switched off at the end, and notes still sounding are released.
#include <taureon/transports/winmm/WinmmTransport.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace midi = taureon::midi;
using Clock = std::chrono::steady_clock;

namespace {

struct Step {
    enum class Kind { wait, note, send } kind{};
    long milliseconds{};
    std::string text;
    std::vector<std::uint8_t> bytes;
};

struct Captured {
    Clock::time_point time;
    std::string text;
};

// Requests for the Single and the Multi edit buffer, Summit product bytes. Constant on
// purpose: no part of a SysEx message can be given on the command line.
const std::vector<std::uint8_t> read_single_request{0xf0, 0x00, 0x20, 0x29, 0x01, 0x11, 0x01, 0x33,
                                                    0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf7};
const std::vector<std::uint8_t> read_multi_request{0xf0, 0x00, 0x20, 0x29, 0x01, 0x11, 0x01, 0x33,
                                                   0x42, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf7};

std::string hex(const std::vector<std::uint8_t>& bytes) {
    static const char digits[] = "0123456789abcdef";
    std::string text;
    for (const auto byte : bytes) {
        if (!text.empty()) text += ' ';
        text += digits[byte >> 4];
        text += digits[byte & 0x0f];
    }
    return text;
}

std::optional<Step> parse_step(const std::string& argument) {
    Step step;
    if (argument.rfind("wait=", 0) == 0) {
        step.kind = Step::Kind::wait;
        char* end = nullptr;
        step.milliseconds = std::strtol(argument.c_str() + 5, &end, 10);
        if (*end != '\0' || step.milliseconds < 0 || step.milliseconds > 60000) return {};
        return step;
    }
    if (argument.rfind("note=", 0) == 0) {
        step.kind = Step::Kind::note;
        step.text = argument.substr(5);
        return step;
    }
    step.kind = Step::Kind::send;
    if (argument == "read=single") {
        step.bytes = read_single_request;
        return step;
    }
    if (argument == "read=multi") {
        step.bytes = read_multi_request;
        return step;
    }
    std::size_t position = 0;
    while (position <= argument.size()) {
        const auto comma = argument.find(',', position);
        const auto token = argument.substr(
            position, comma == std::string::npos ? std::string::npos : comma - position);
        char* end = nullptr;
        const auto value = std::strtol(token.c_str(), &end, 16);
        if (token.empty() || *end != '\0' || value < 0 || value > 0xff) return {};
        step.bytes.push_back(static_cast<std::uint8_t>(value));
        if (comma == std::string::npos) break;
        position = comma + 1;
    }
    const auto status = step.bytes.empty() ? 0 : step.bytes[0] & 0xf0;
    const bool allowed = step.bytes.size() == 3 &&
                         (status == 0xb0 || status == 0x90 || status == 0x80) &&
                         step.bytes[1] < 0x80 && step.bytes[2] < 0x80;
    if (!allowed) return {};
    return step;
}

int usage() {
    std::fputs("usage: zenith_probe --port <name> [--out <file>] [--label <text>] <step>...\n"
               "  step: wait=<ms> | note=<text> | bN,cc,vv | 9N,key,vel | 8N,key,vel |\n"
               "        read=single | read=multi\n",
               stderr);
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    std::string port;
    std::string out_path;
    std::string label;
    std::vector<Step> steps;
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "--port" || argument == "--out" || argument == "--label") {
            if (index + 1 >= argc) return usage();
            const std::string value = argv[++index];
            if (argument == "--port") port = value;
            if (argument == "--out") out_path = value;
            if (argument == "--label") label = value;
            continue;
        }
        const auto step = parse_step(argument);
        if (!step) {
            std::fprintf(stderr, "refused step \"%s\"\n", argument.c_str());
            return usage();
        }
        steps.push_back(*step);
    }
    if (port.empty() || steps.empty()) return usage();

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
    if (!input || !output) {
        std::fprintf(stderr, "\"%s\" needs one input and one output of that name\n",
                     port.c_str());
        return 1;
    }

    std::mutex mutex;
    std::vector<Captured> queue;
    transport.set_message_handler([&](const midi::NativeMidiMessage& message) {
        const auto now = Clock::now();
        const auto* midi1 = std::get_if<midi::Midi1NativeMessage>(&message.data);
        std::scoped_lock lock(mutex);
        queue.push_back({now, midi1 != nullptr ? "RX  " + hex(midi1->bytes) : "RX  (UMP)"});
    });
    transport.set_stream_event_handler([&](const midi::MidiStreamEvent& event) {
        const auto* loss = std::get_if<midi::MidiDataLossEvent>(&event.payload);
        if (loss == nullptr) return;
        const auto now = Clock::now();
        std::scoped_lock lock(mutex);
        queue.push_back({now, "RX  DATA LOSS: " + loss->detail});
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
    request.receive_route = input;
    request.transmit_route = output;
    const auto opened = transport.open(request);
    if (!opened) {
        std::fprintf(stderr, "open failed: %s\n", opened.error().message.c_str());
        return 1;
    }
    const auto start = Clock::now();
    const auto stamped = [&](const Clock::time_point time, const std::string& text) {
        const auto micros =
            std::chrono::duration_cast<std::chrono::microseconds>(time - start).count();
        char stamp[32];
        std::snprintf(stamp, sizeof stamp, "%9.3f  ", static_cast<double>(micros) / 1000.0);
        emit(stamp + text);
    };
    const auto drain = [&] {
        std::vector<Captured> batch;
        {
            std::scoped_lock lock(mutex);
            batch.swap(queue);
        }
        for (const auto& item : batch) stamped(item.time, item.text);
    };
    emit("# zenith_probe, control changes, notes and edit-buffer reads only; port \"" + port + "\"" +
         (label.empty() ? "" : ", label: " + label));
    emit("# columns: milliseconds since open, direction, raw bytes (hex)");

    int failures = 0;
    std::vector<std::pair<std::uint8_t, std::uint8_t>> sounding; // channel, key
    // Sustain (CC 64) and sostenuto (CC 66) the script switched on: channel, controller.
    // A held pedal keeps notes sounding after their note-off, so it is released first.
    std::vector<std::pair<std::uint8_t, std::uint8_t>> pedals;
    for (const auto& step : steps) {
        drain();
        if (step.kind == Step::Kind::note) {
            stamped(Clock::now(), "--  " + step.text);
        } else if (step.kind == Step::Kind::wait) {
            const auto until = Clock::now() + std::chrono::milliseconds(step.milliseconds);
            while (Clock::now() < until) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                drain();
            }
        } else {
            midi::NativeMidiMessage message;
            message.backend = transport.backend();
            message.data = midi::Midi1NativeMessage{step.bytes};
            const auto time = Clock::now();
            const auto sent = transport.send(message);
            stamped(time, (sent ? "TX  " : "TX FAILED  ") + hex(step.bytes) +
                              (sent ? "" : ": " + sent.error().message));
            if (!sent) ++failures;
            const auto status = static_cast<std::uint8_t>(step.bytes[0] & 0xf0);
            const std::pair<std::uint8_t, std::uint8_t> key{
                static_cast<std::uint8_t>(step.bytes[0] & 0x0f), step.bytes[1]};
            if (status == 0x90 && step.bytes[2] != 0) {
                sounding.push_back(key);
            } else if ((status == 0x90 || status == 0x80) && sent) {
                // A release that was not sent leaves the note sounding: keep it listed so
                // the end of the script tries again.
                std::erase(sounding, key);
            } else if (status == 0xb0 && (step.bytes[1] == 64 || step.bytes[1] == 66)) {
                // On from 64 up, as MIDI defines it. A switch-on is listed even when the
                // send failed, and a switch-off only clears it once it was sent.
                if (step.bytes[2] >= 64) {
                    if (std::find(pedals.begin(), pedals.end(), key) == pedals.end()) {
                        pedals.push_back(key);
                    }
                } else if (sent) {
                    std::erase(pedals, key);
                }
            }
        }
    }
    for (const auto& [channel, controller] : pedals) {
        midi::NativeMidiMessage message;
        message.backend = transport.backend();
        const std::vector<std::uint8_t> bytes{static_cast<std::uint8_t>(0xb0 | channel),
                                              controller, 0};
        message.data = midi::Midi1NativeMessage{bytes};
        const auto sent = transport.send(message);
        stamped(Clock::now(), std::string(sent ? "TX  " : "TX FAILED  ") + hex(bytes) +
                                  "  (pedal released at end)");
        if (!sent) ++failures;
    }
    for (const auto& [channel, key] : sounding) {
        midi::NativeMidiMessage message;
        message.backend = transport.backend();
        const std::vector<std::uint8_t> bytes{static_cast<std::uint8_t>(0x80 | channel), key, 0};
        message.data = midi::Midi1NativeMessage{bytes};
        const auto sent = transport.send(message);
        stamped(Clock::now(), std::string(sent ? "TX  " : "TX FAILED  ") + hex(bytes) +
                                  "  (released at end)");
        if (!sent) ++failures;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const auto closed = transport.close();
    drain();
    const auto diagnostics = transport.diagnostics();
    emit("# end: " + std::to_string(diagnostics.transmitted_messages) + " transmitted, " +
         std::to_string(diagnostics.delivered_messages) + " received, " +
         std::to_string(diagnostics.dropped_events) + " dropped, " +
         std::to_string(failures) + " send failure(s)" +
         (closed ? "" : ", close failed: " + closed.error().message));
    transport.set_message_handler({});
    transport.set_stream_event_handler({});
    return closed && failures == 0 ? 0 : 1;
}
