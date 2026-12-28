#include <zenith/modulation/PreviewRender.hpp>

#include <cmath>
#include <cstdio>
#include <numbers>

namespace zenith::modulation {
namespace {

// Dial geometry: a 270 degree sweep, like the dials of the compact wireframe.
constexpr double centre = 60.0;
constexpr double radius = 42.0;
constexpr double sweep_start = -135.0;
constexpr double sweep = 270.0;

std::string fixed(const double value, const int digits = 1) {
    char buffer[48];
    std::snprintf(buffer, sizeof buffer, "%.*f", digits, std::fabs(value) < 0.0005 ? 0.0 : value);
    return buffer;
}

std::string escape(const std::string& text) {
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += c;
        }
    }
    return out;
}

struct Point {
    double x;
    double y;
};

Point on_dial(const double fraction, const double r) {
    const double degrees = sweep_start + sweep * fraction;
    const double radians = degrees * std::numbers::pi / 180.0;
    return {centre + r * std::sin(radians), centre - r * std::cos(radians)};
}

std::string arc(const double from, const double to, const double r) {
    const auto a = on_dial(from, r);
    const auto b = on_dial(to, r);
    const bool large = (to - from) * sweep > 180.0;
    return "M" + fixed(a.x, 2) + " " + fixed(a.y, 2) + " A" + fixed(r, 2) + " " + fixed(r, 2) +
           " 0 " + (large ? "1" : "0") + " 1 " + fixed(b.x, 2) + " " + fixed(b.y, 2);
}

std::string milliseconds(const Nanos time) {
    return fixed(static_cast<double>(time.count()) / 1e6, 1) + " ms";
}

std::string dial(const LfoRoute& route, const ModulationSnapshot& s) {
    const double span = static_cast<double>(route.destination_max - route.destination_min);
    const auto fraction = [&](const double value) {
        return span > 0.0 ? (value - route.destination_min) / span : 0.0;
    };
    std::string svg = "<svg viewBox=\"0 0 120 112\" role=\"img\" aria-label=\"" +
                      escape(s.destination_id) + " at " + milliseconds(s.time) + "\">";
    svg += "<path class=\"track\" d=\"" + arc(0.0, 1.0, radius) + "\"/>";
    if (s.estimated_low && s.estimated_high && *s.estimated_high > *s.estimated_low) {
        svg += "<path class=\"range" +
               std::string(s.estimate_provenance == Provenance::stale ? " stale" : "") +
               "\" d=\"" + arc(fraction(*s.estimated_low), fraction(*s.estimated_high), radius) +
               "\"/>";
    }
    if (s.observed.value) {
        const auto inner = on_dial(fraction(*s.observed.value), radius - 16.0);
        const auto outer = on_dial(fraction(*s.observed.value), radius + 7.0);
        svg += "<line class=\"observed" +
               std::string(s.observed.provenance == Provenance::stale ? " stale" : "") +
               "\" x1=\"" + fixed(inner.x, 2) + "\" y1=\"" + fixed(inner.y, 2) + "\" x2=\"" +
               fixed(outer.x, 2) + "\" y2=\"" + fixed(outer.y, 2) + "\"/>";
    }
    if (s.estimated_value) {
        const auto mark = on_dial(fraction(*s.estimated_value), radius);
        svg += "<circle class=\"estimate\" cx=\"" + fixed(mark.x, 2) + "\" cy=\"" +
               fixed(mark.y, 2) + "\" r=\"5\"/>";
    }
    svg += "<text class=\"big\" x=\"60\" y=\"64\">" +
           (s.observed.value ? std::to_string(*s.observed.value) : std::string("\xE2\x80\x93")) +
           "</text>";
    svg += "<text class=\"small\" x=\"60\" y=\"78\">observed</text>";
    svg += "</svg>";
    return svg;
}

std::string card(const LfoRoute& route, const ModulationSnapshot& s) {
    std::string html = "<article class=\"card\"><h3>#" + std::to_string(s.sequence) + " \xC2\xB7 " +
                       milliseconds(s.time) + "</h3>" + dial(route, s) + "<dl>";
    html += "<dt>Observed (MIDI)</dt><dd class=\"obs\">" +
            (s.observed.value ? std::to_string(*s.observed.value) : std::string("none")) +
            " <span>" + to_string(s.observed.provenance) +
            (s.observed.last_input ? ", input at " + milliseconds(*s.observed.last_input) : "") +
            "</span></dd>";
    html += "<dt>Estimate (local model)</dt><dd class=\"est\">";
    if (s.estimated_value) {
        html += fixed(*s.estimated_value);
    } else if (s.estimated_low && s.estimated_high) {
        html += "within " + fixed(*s.estimated_low) + "\xE2\x80\x93" + fixed(*s.estimated_high);
    } else {
        html += "none";
    }
    html += std::string(" <span>") + to_string(s.estimate_provenance) + "</span></dd>";
    html += "<dt>LFO offset</dt><dd class=\"est\">";
    html += s.lfo.current ? (*s.lfo.current >= 0 ? "+" : "") + fixed(*s.lfo.current)
                          : "\xC2\xB1" + fixed(s.lfo.span_high);
    html += std::string(" <span>") + to_string(s.lfo.provenance) +
            (s.lfo.phase_cycles ? ", phase " + fixed(*s.lfo.phase_cycles * 360.0, 0) + "\xC2\xB0"
                                : "") +
            "</span></dd>";
    if (!s.lfo.limit.empty()) {
        html += "<dt>Model limit</dt><dd class=\"limit\">" + escape(s.lfo.limit) + "</dd>";
    }
    html += "</dl></article>";
    return html;
}

} // namespace

std::string render_preview_html(const std::vector<RenderedRun>& runs) {
    std::string html =
        "<!doctype html>\n<html lang=\"en\">\n<meta charset=\"utf-8\">\n"
        "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n"
        "<title>Zenith \xC2\xB7 modulation preview</title>\n<style>\n"
        ":root{color-scheme:dark;--base:#17171f;--card:#22222d;--line:#393848;--text:#f5f0f8;"
        "--soft:#c9c0d0;--gold:#e7c789;--teal:#85dfcc;--violet:#b8a1e5}\n"
        "*{box-sizing:border-box}\n"
        "body{margin:0;padding:16px;background:var(--base);color:var(--text);"
        "font:13px/1.35 \"Segoe UI\",sans-serif}\n"
        "h1{font-size:18px;margin:0 0 4px}h2{font-size:14px;color:var(--violet);margin:22px 0 4px}"
        "h3{font-size:12px;color:var(--soft);margin:0 0 4px;font-variant-numeric:tabular-nums}\n"
        "p{margin:0 0 10px;color:var(--soft);max-width:78ch}\n"
        ".grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(210px,1fr));gap:10px}\n"
        ".card{border:1px solid var(--line);border-radius:8px;background:var(--card);padding:9px}\n"
        "svg{display:block;width:120px;margin:0 auto 4px}\n"
        ".track{fill:none;stroke:#454053;stroke-width:6;stroke-linecap:round}\n"
        ".range{fill:none;stroke:var(--teal);stroke-width:6;stroke-linecap:round;opacity:.55}\n"
        ".range.stale{stroke-dasharray:3 5}\n"
        ".observed{stroke:var(--gold);stroke-width:3;stroke-linecap:round}\n"
        ".observed.stale{stroke-dasharray:3 3}\n"
        ".estimate{fill:var(--teal);stroke:var(--base);stroke-width:2}\n"
        "text{fill:var(--text);text-anchor:middle;font-variant-numeric:tabular-nums}"
        ".big{font-size:20px;font-weight:650;fill:var(--gold)}.small{font-size:9px;fill:var(--soft)}\n"
        "dl{margin:0;display:grid;gap:1px}dt{font-size:11px;color:var(--soft);margin-top:4px}"
        "dd{margin:0;font-variant-numeric:tabular-nums}dd span{color:var(--soft);font-size:11px}\n"
        ".obs{color:var(--gold)}.est{color:var(--teal)}.limit{color:var(--violet)}\n"
        ".key{display:flex;flex-wrap:wrap;gap:16px;margin:8px 0 0;color:var(--soft)}"
        ".key i{display:inline-block;vertical-align:middle;margin-right:6px}\n"
        ".k-obs{width:3px;height:14px;background:var(--gold)}"
        ".k-est{width:10px;height:10px;border-radius:50%;background:var(--teal)}"
        ".k-range{width:22px;height:6px;border-radius:3px;background:var(--teal);opacity:.55}\n"
        "</style>\n<h1>Zenith \xC2\xB7 modulation preview</h1>\n"
        "<p>One locally modelled LFO on one control. The gold line and number are the last value "
        "seen in MIDI. Teal marks are estimates from the local model, never a reading from the "
        "synth. This page is generated from a fixed input script and has no device connection.</p>\n"
        "<div class=\"key\"><span><i class=\"k-obs\"></i>Observed (MIDI)</span>"
        "<span><i class=\"k-est\"></i>Estimated value now</span>"
        "<span><i class=\"k-range\"></i>Estimated range</span></div>\n";
    for (const auto& run : runs) {
        const auto& route = run.fixture.route;
        html += "<h2>" + escape(run.fixture.name) + "</h2>\n<p>Route " + escape(route.route_id) +
                " \xC2\xB7 " + to_string(route.waveform) + " \xC2\xB7 depth " + fixed(route.depth) +
                " \xC2\xB7 destination range " + std::to_string(route.destination_min) + "\xE2\x80\x93" +
                std::to_string(route.destination_max) + "</p>\n<div class=\"grid\">\n";
        for (const auto& snapshot : run.snapshots) html += card(route, snapshot) + "\n";
        html += "</div>\n";
    }
    html += "</html>\n";
    return html;
}

} // namespace zenith::modulation
