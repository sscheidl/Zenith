#include <zenith/app/SessionScript.hpp>

#include <algorithm>
#include <charconv>
#include <cstdio>

namespace zenith::app {
namespace {

using summit::EventKind;
using summit::Nanos;
using summit::PerformanceKind;

std::optional<long> parse_number(const std::string_view text) {
    long value{};
    const auto* end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != end) return {};
    return value;
}

std::optional<summit::ParamId> parse_param(const std::string_view name) {
    if (name == "resonance") return summit::ParamId::filter_resonance;
    if (name == "cutoff") return summit::ParamId::filter_frequency;
    if (name == "lfo1-phase") return summit::ParamId::lfo1_phase;
    for (const auto& item : summit::all_params()) {
        if (item.stable_id == name) return item.id;
    }
    return {};
}

std::optional<summit::Part> parse_part(const std::string_view name) {
    if (name == "a") return summit::Part::a;
    if (name == "b") return summit::Part::b;
    return {};
}

std::string describe(const summit::SessionEvent& event) {
    std::string text = summit::to_string(event.kind);
    text.resize(std::max<std::size_t>(text.size(), 20), ' ');
    if (event.slot) text += std::string(summit::to_string(*event.slot)) + "  ";
    if (event.param) text += std::string(summit::spec(*event.param).name);
    if (event.value) text += " = " + std::to_string(*event.value);
    if (event.kind == EventKind::local_edit && !event.applied) text += "  (not applied)";
    // An expired echo is not tied to a received or sent message and carries no channel.
    if ((event.slot && event.kind != EventKind::echo_expired) ||
        event.kind == EventKind::unassigned_channel ||
        event.kind == EventKind::ambiguous_channel) {
        text += "  ch " + std::to_string(event.channel + 1);
    }
    if (!event.detail.empty()) text += "  [" + event.detail + "]";
    return text;
}

} // namespace

std::optional<ScriptStep> parse_script_step(const std::string_view argument) {
    const auto equals = argument.find('=');
    if (equals == std::string_view::npos) return {};
    const auto key = argument.substr(0, equals);
    const auto rest = argument.substr(equals + 1);
    ScriptStep step;
    if (key == "wait") {
        const auto value = parse_number(rest);
        if (!value || *value < 0 || *value > 60000) return {};
        step.kind = ScriptStep::Kind::wait;
        step.duration = std::chrono::milliseconds(*value);
        return step;
    }
    if (key == "note") {
        step.kind = ScriptStep::Kind::note;
        step.text = std::string(rest);
        return step;
    }
    if (key == "mode") {
        if (rest != "single" && rest != "multi") return {};
        step.kind = ScriptStep::Kind::mode;
        step.mode = rest == "single" ? summit::Mode::single : summit::Mode::multi;
        return step;
    }
    if (key == "part") {
        step.kind = ScriptStep::Kind::part;
        step.part = parse_part(rest);
        if (!step.part) return {};
        return step;
    }
    if (key == "set") {
        auto target = rest;
        if (const auto at = rest.find('@'); at != std::string_view::npos) {
            step.part = parse_part(rest.substr(at + 1));
            if (!step.part) return {};
            target = rest.substr(0, at);
        }
        const auto colon = target.rfind(':');
        if (colon == std::string_view::npos) return {};
        const auto param = parse_param(target.substr(0, colon));
        const auto value = parse_number(target.substr(colon + 1));
        if (!param || !value || *value < 0 || !summit::in_range(*param, static_cast<std::uint32_t>(*value))) {
            return {};
        }
        step.kind = ScriptStep::Kind::set;
        step.param = *param;
        step.value = static_cast<std::uint16_t>(*value);
        return step;
    }
    return {};
}

ScriptResult run_session_script(summit::SummitSession& session,
                                const std::span<const ScriptStep> steps, const ScriptIo& io) {
    ScriptResult result;
    const auto start = io.clock();
    std::size_t clock_ticks = 0;

    const auto stamped = [&](const Nanos time, const std::string& text) {
        char stamp[32];
        const auto micros = std::chrono::duration_cast<std::chrono::microseconds>(time - start);
        std::snprintf(stamp, sizeof stamp, "%9.3f  ", static_cast<double>(micros.count()) / 1000.0);
        io.emit(stamp + text);
    };
    const auto flush = [&] {
        const auto batch = session.drain();
        for (const auto& event : batch.events) {
            stamped(event.time, describe(event));
            switch (event.kind) {
            case EventKind::device_edit:
                ++result.device_edits;
                break;
            case EventKind::echo:
                ++result.echoes;
                break;
            case EventKind::local_edit:
            case EventKind::send_failed: // counted where set_parameter returns
            case EventKind::echo_expired:
                break;
            default:
                ++result.problems;
            }
        }
        for (const auto& event : batch.performance) {
            if (event.kind == PerformanceKind::timing_clock) {
                ++clock_ticks;
                continue;
            }
            std::string text;
            switch (event.kind) {
            case PerformanceKind::note_on:
                text = "note on";
                break;
            case PerformanceKind::note_off:
                text = "note off";
                break;
            case PerformanceKind::transport_start:
                text = "clock start";
                break;
            case PerformanceKind::transport_continue:
                text = "clock continue";
                break;
            default:
                text = "clock stop";
            }
            text.resize(20, ' ');
            if (event.slot) {
                text += std::string(summit::to_string(*event.slot)) + "  key " +
                        std::to_string(event.note) + " velocity " + std::to_string(event.velocity);
            }
            stamped(event.time, text);
        }
    };

    for (const auto& step : steps) {
        flush();
        switch (step.kind) {
        case ScriptStep::Kind::note:
            stamped(io.clock(), "--  " + step.text);
            break;
        case ScriptStep::Kind::wait: {
            const auto until = io.clock() + step.duration;
            for (auto now = io.clock(); now < until; now = io.clock()) {
                io.sleep(std::min(std::chrono::milliseconds(5),
                                  std::chrono::ceil<std::chrono::milliseconds>(until - now)));
                flush();
            }
            break;
        }
        case ScriptStep::Kind::mode:
            session.set_mode(step.mode);
            stamped(io.clock(), std::string("--  mode ") + summit::to_string(step.mode));
            break;
        case ScriptStep::Kind::part: {
            const auto selected = session.select_part(*step.part);
            stamped(io.clock(), std::string("--  part ") +
                                    (*step.part == summit::Part::a ? "a" : "b") +
                                    (selected ? "" : " refused: " + selected.error().message));
            if (!selected) ++result.problems;
            break;
        }
        case ScriptStep::Kind::set: {
            const auto sent = session.set_parameter(step.param, step.value,
                                                    summit::Origin::editor, step.part);
            if (sent) {
                ++result.edits_sent;
            } else {
                ++result.edits_refused;
                stamped(io.clock(), "set refused         " +
                                        std::string(summit::spec(step.param).name) + " = " +
                                        std::to_string(step.value) + "  [" +
                                        sent.error().message + "]");
            }
            break;
        }
        }
    }
    flush();

    for (const auto slot : {summit::Slot::single, summit::Slot::part_a, summit::Slot::part_b}) {
        for (const auto& item : summit::all_params()) {
            const auto state = session.parameter(slot, item.id);
            if (!state.value) continue;
            io.emit(std::string("# state  ") + summit::to_string(slot) + "  " +
                    std::string(item.name) + " = " + std::to_string(*state.value) + "  from " +
                    summit::to_string(state.origin) +
                    (state.echo_confirmed ? ", echo confirmed" : ""));
        }
    }
    io.emit("# end: " + std::to_string(result.edits_sent) + " edit(s) sent, " +
            std::to_string(result.edits_refused) + " refused, " +
            std::to_string(result.device_edits) + " device edit(s), " +
            std::to_string(result.echoes) + " echo(es), " + std::to_string(result.problems) +
            " problem(s), " + std::to_string(clock_ticks) + " clock tick(s)");
    return result;
}

} // namespace zenith::app
