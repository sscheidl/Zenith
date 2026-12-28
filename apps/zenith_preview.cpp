// Runs the two reference modulation fixtures and shows their snapshots: as text on
// stdout and, with --out <file>, as a self-contained HTML page with one dial per
// snapshot. Offline by construction: this program links the modulation library only,
// which contains no MIDI transport.
#include <zenith/modulation/LfoPreview.hpp>
#include <zenith/modulation/PreviewRender.hpp>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

int main(int argc, char** argv) {
    std::filesystem::path output;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument = argv[index];
        if (argument == "--out" && index + 1 < argc) {
            output = argv[++index];
        } else {
            std::fprintf(stderr, "usage: zenith_preview [--out <file.html>]\n");
            return 2;
        }
    }

    using namespace zenith::modulation;
    std::vector<RenderedRun> runs;
    for (auto fixture : {reference_note_fixture(), reference_clock_fixture()}) {
        auto snapshots = run_fixture(fixture);
        std::printf("== %s\n", fixture.name.c_str());
        for (const auto& snapshot : snapshots) {
            std::printf("%s\n", format_snapshot(snapshot).c_str());
        }
        runs.push_back({std::move(fixture), std::move(snapshots)});
    }

    if (!output.empty()) {
        std::ofstream stream(output, std::ios::binary | std::ios::trunc);
        const auto html = render_preview_html(runs);
        stream.write(html.data(), static_cast<std::streamsize>(html.size()));
        if (!stream.good()) {
            std::fprintf(stderr, "cannot write %s\n", output.string().c_str());
            return 1;
        }
        std::printf("wrote %s\n", output.string().c_str());
    }
    return 0;
}
