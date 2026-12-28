#pragma once

#include <zenith/summit/SummitSession.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace zenith::app {

// One step of a session script, as typed on the command line of zenith_session:
//
//   wait=<milliseconds>          keep reporting what the session observes, at most 60000
//   note=<text>                  a line in the log
//   mode=single|multi            tell the session which kind of patch the Summit shows
//   part=a|b                     select the part that edits go to in a Multi patch
//   set=<parameter>:<value>      send one edit; append @a or @b to name a part
//
// <parameter> is resonance, cutoff or lfo1-phase, or the parameter's stable id. Only
// "set" transmits, and only through SummitSession::set_parameter, so a script can send
// the mapped parameters and nothing else.
struct ScriptStep {
    enum class Kind : std::uint8_t { wait, note, mode, part, set };
    Kind kind{};
    std::chrono::milliseconds duration{};
    std::string text;
    summit::Mode mode{};
    std::optional<summit::Part> part; // the part of a part step, or the one named by a set
    summit::ParamId param{};
    std::uint16_t value{};
};

// Unset for anything that is not exactly one of the forms above, including a value
// outside the parameter's range.
[[nodiscard]] std::optional<ScriptStep> parse_script_step(std::string_view argument);

struct ScriptIo {
    summit::SummitSession::Clock clock;                    // the session's clock
    std::function<void(std::chrono::milliseconds)> sleep;  // called while waiting
    std::function<void(const std::string&)> emit;          // one log line
};

struct ScriptResult {
    std::size_t edits_sent{};
    std::size_t edits_refused{}; // by the session or by the transport
    std::size_t device_edits{};
    std::size_t echoes{};
    std::size_t problems{}; // every other event kind except expired echoes
};

// Runs the steps in order and reports every session event as one line.
ScriptResult run_session_script(summit::SummitSession& session,
                                std::span<const ScriptStep> steps, const ScriptIo& io);

} // namespace zenith::app
