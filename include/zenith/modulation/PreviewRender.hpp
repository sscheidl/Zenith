#pragma once

#include <zenith/modulation/LfoPreview.hpp>

#include <string>
#include <vector>

namespace zenith::modulation {

struct RenderedRun {
    Fixture fixture;
    std::vector<ModulationSnapshot> snapshots;
};

// A self-contained HTML page: one dial per snapshot, drawn from the snapshot alone.
// The observed value and the estimate are separate marks with separate labels. The
// output depends only on its input, so two runs of the same fixture give equal pages.
[[nodiscard]] std::string render_preview_html(const std::vector<RenderedRun>& runs);

} // namespace zenith::modulation
