#pragma once

#include <zenith/modulation/LfoPreview.hpp>
#include <zenith/summit/SummitSession.hpp>

#include <vector>

namespace zenith::app {

// Carries what a session observed for one slot into the LFO preview of
// "LFO 1 > Filter Frequency". Strictly one way: it takes already drained events by
// const reference and has no access to the session or its transport.
//
// Values Zenith itself sent (local edits) also become the preview's base, because they
// are the value the editor shows; they are not device confirmations. A send that a newer
// device edit overtook is skipped. Reported input loss makes the phase unavailable until
// the next retrigger.
void feed_preview(modulation::LfoPreview& preview, summit::Slot slot,
                  const std::vector<summit::SessionEvent>& events,
                  const std::vector<summit::PerformanceEvent>& performance);

} // namespace zenith::app
