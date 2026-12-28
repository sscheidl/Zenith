#include "Check.hpp"
#include "FakeTransport.hpp"

#include <zenith/app/SessionScript.hpp>

#include <algorithm>
#include <chrono>
#include <functional>
#include <string>
#include <vector>

using namespace zenith::summit;
using namespace zenith::app;
using zenith::test::FakeTransport;
using Bytes = FakeTransport::Bytes;
using namespace std::chrono_literals;

namespace {

// A session on the fake transport with a clock that only the script's waits advance.
// Channels as on the owner's Summit: Global 1, Part A 2, Part B 3.
struct Rig {
    explicit Rig(const Mode mode) {
        static_cast<void>(transport.open({}));
        SessionConfig config;
        config.mode = mode;
        config.channels = {0, 1, 2};
        session.emplace(transport, config, [this] { return now; });
    }
    ScriptResult run(const std::vector<std::string>& arguments) {
        std::vector<ScriptStep> steps;
        for (const auto& argument : arguments) {
            const auto step = parse_script_step(argument);
            CHECK(step);
            if (step) steps.push_back(*step);
        }
        const ScriptIo io{[this] { return now; },
                          [this](const std::chrono::milliseconds time) {
                              now += time;
                              if (during_wait) during_wait();
                          },
                          [this](const std::string& line) { lines.push_back(line); }};
        return run_session_script(*session, steps, io);
    }
    bool logged(const std::string& text) const {
        return std::any_of(lines.begin(), lines.end(), [&](const std::string& line) {
            return line.find(text) != std::string::npos;
        });
    }
    FakeTransport transport;
    Nanos now{1ms};
    std::optional<SummitSession> session;
    std::function<void()> during_wait;
    std::vector<std::string> lines;
};

void test_parse() {
    for (const char* good :
         {"wait=0", "wait=60000", "note=", "note=any text = here", "mode=single", "mode=multi",
          "part=a", "part=b", "set=resonance:0", "set=resonance:127", "set=cutoff:255",
          "set=lfo1-phase:120", "set=cutoff:7@a", "set=cutoff:7@b",
          "set=summit.filter.frequency:1"}) {
        CHECK(parse_script_step(good));
    }
    for (const char* bad :
         {"", "wait", "wait=", "wait=-1", "wait=60001", "wait=5s", "mode=", "mode=dual",
          "part=c", "part=", "set=", "set=resonance", "set=resonance:", "set=resonance:128",
          "set=cutoff:256", "set=lfo1-phase:121", "set=resonance:-1", "set=resonance:1.5",
          "set=resonance:1@", "set=resonance:1@c", "set=volume:1", "set=:1", "read=single",
          "b0,4f,40", "f0,00,f7", "c0,05", "send=b0,4f,40", "Set=resonance:1"}) {
        CHECK(!parse_script_step(bad));
    }
    const auto step = parse_script_step("set=cutoff:201@b");
    CHECK(step && step->kind == ScriptStep::Kind::set);
    CHECK(step && step->param == ParamId::filter_frequency && step->value == 201);
    CHECK(step && step->part == Part::b);
}

void test_single_edit_without_echo() {
    Rig rig(Mode::single);
    const auto result = rig.run({"note=start", "set=resonance:90", "wait=300"});
    const std::vector<Bytes> expected{{0xb0, 79, 90}};
    CHECK(rig.transport.sent() == expected);
    CHECK(result.edits_sent == 1 && result.edits_refused == 0 && result.problems == 0);
    CHECK(rig.logged("--  start"));
    CHECK(rig.logged("local-edit"));
    CHECK(rig.logged("echo-expired")); // the Summit returns nothing; that is no problem
    for (const auto& line : rig.lines) { // an expired echo has no channel to show
        CHECK(line.find("echo-expired") == std::string::npos ||
              line.find("  ch ") == std::string::npos);
    }
    CHECK(rig.logged("Filter Resonance = 90  ch 1"));
    CHECK(rig.logged("# state  single  Filter Resonance = 90  from editor"));
    CHECK(!rig.logged("echo confirmed"));
    CHECK(rig.now >= 301ms);
}

void test_multi_parts() {
    Rig rig(Mode::multi);
    const auto result =
        rig.run({"set=cutoff:160", "set=cutoff:201@b", "part=b", "set=resonance:5", "wait=10"});
    const std::vector<Bytes> expected{
        {0xb1, 29, 80}, {0xb1, 61, 0}, {0xb2, 29, 100}, {0xb2, 61, 64}, {0xb2, 79, 5}};
    CHECK(rig.transport.sent() == expected);
    CHECK(result.edits_sent == 3 && result.edits_refused == 0);
    CHECK(rig.logged("# state  part-a  Filter Frequency = 160  from editor"));
    CHECK(rig.logged("# state  part-b  Filter Frequency = 201  from editor"));
    CHECK(rig.logged("# state  part-b  Filter Resonance = 5  from editor"));
    CHECK(!rig.logged("# state  single"));
}

void test_device_edit_during_wait() {
    Rig rig(Mode::multi);
    int waits = 0;
    rig.during_wait = [&] {
        if (++waits == 2) rig.transport.receive_all({{0xb2, 29, 44}, {0xb2, 61, 0}});
        if (waits == 3) rig.transport.receive({0xb0, 79, 1}); // Global channel in Multi
        if (waits == 4) rig.transport.receive({0x91, 60, 100});
    };
    const auto result = rig.run({"wait=50"});
    CHECK(rig.transport.sent().empty()); // a script without set transmits nothing
    CHECK(result.device_edits == 1 && result.edits_sent == 0 && result.problems == 1);
    CHECK(rig.logged("device-edit"));
    CHECK(rig.logged("part-b  Filter Frequency = 88  ch 3"));
    CHECK(rig.logged("unassigned-channel"));
    CHECK(rig.logged("note on"));
    CHECK(rig.logged("# state  part-b  Filter Frequency = 88  from device"));
}

void test_refused_edits() {
    {
        Rig rig(Mode::single);
        const auto result = rig.run({"set=resonance:5@a", "part=b"});
        CHECK(rig.transport.sent().empty());
        CHECK(result.edits_sent == 0 && result.edits_refused == 1 && result.problems == 1);
        CHECK(rig.logged("set refused"));
        CHECK(rig.logged("part b refused"));
    }
    {
        Rig rig(Mode::single);
        static_cast<void>(rig.transport.close());
        const auto result = rig.run({"set=cutoff:100"});
        CHECK(result.edits_sent == 0 && result.edits_refused == 1);
        CHECK(rig.logged("send-failed"));
        CHECK(!rig.logged("# state"));
    }
}

void test_echo_and_mode_step() {
    Rig rig(Mode::single);
    rig.transport.set_loopback(true);
    const auto result = rig.run({"set=lfo1-phase:61", "mode=multi", "set=resonance:9", "wait=5"});
    const std::vector<Bytes> expected{{0xb0, 99, 0}, {0xb0, 98, 70}, {0xb0, 6, 61}, {0xb1, 79, 9}};
    CHECK(rig.transport.sent() == expected);
    CHECK(result.echoes == 2 && result.device_edits == 0);
    CHECK(rig.logged("--  mode multi"));
    CHECK(!rig.logged("# state  single")); // the mode change cleared it
    CHECK(rig.logged("# state  part-a  Filter Resonance = 9  from editor, echo confirmed"));
}

} // namespace

int main() {
    test_parse();
    test_single_edit_without_echo();
    test_multi_parts();
    test_device_edit_during_wait();
    test_refused_edits();
    test_echo_and_mode_step();
    return zenith::test::finish("SessionScriptTests");
}
