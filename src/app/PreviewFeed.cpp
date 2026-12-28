#include <zenith/app/PreviewFeed.hpp>

#include <algorithm>
#include <optional>
#include <vector>

namespace zenith::app {
namespace {

// The two queues are each in time order; replay them merged so a note and a phase
// change keep their relative order. At equal times parameter events go first and a loss
// goes last: whether a note came before or after it is unknown, so the phase is dropped.
struct Step {
    summit::Nanos time;
    const summit::SessionEvent* event{};
    const summit::PerformanceEvent* performance{};
};

} // namespace

void feed_preview(modulation::LfoPreview& preview, const summit::Slot slot,
                  const summit::SessionBatch& batch) {
    std::vector<Step> steps;
    steps.reserve(batch.events.size() + batch.performance.size());
    for (const auto& event : batch.events) steps.push_back({event.time, &event, nullptr});
    for (const auto& item : batch.performance) steps.push_back({item.time, nullptr, &item});
    const auto is_loss = [](const Step& step) {
        return step.event != nullptr && step.event->kind == summit::EventKind::data_loss;
    };
    std::stable_sort(steps.begin(), steps.end(), [&](const Step& a, const Step& b) {
        return a.time != b.time ? a.time < b.time : !is_loss(a) && is_loss(b);
    });

    std::optional<summit::Nanos> overflow;
    for (const auto& step : steps) {
        if (step.event != nullptr) {
            const auto& event = *step.event;
            if (event.kind == summit::EventKind::data_loss) {
                preview.input_lost(event.time);
                continue;
            }
            if (event.kind == summit::EventKind::queue_overflow) overflow = event.time;
            // Only values that became the visible state; a send overtaken by a newer
            // device edit is reported but not shown.
            if (!event.applied || event.slot != slot || !event.param || !event.value) continue;
            if (*event.param == summit::ParamId::filter_frequency) {
                preview.observe_base(event.time, *event.value);
            } else if (*event.param == summit::ParamId::lfo1_phase) {
                preview.set_phase_setting(event.time, *event.value);
            }
            continue;
        }
        const auto& item = *step.performance;
        using Kind = summit::PerformanceKind;
        switch (item.kind) {
        case Kind::note_on:
            if (item.slot == slot) preview.note_on(item.time);
            break;
        case Kind::timing_clock:
            preview.clock_tick(item.time);
            break;
        case Kind::transport_start:
            preview.transport_start(item.time);
            break;
        case Kind::transport_continue:
            preview.transport_continue(item.time);
            break;
        case Kind::transport_stop:
            preview.transport_stop(item.time);
            break;
        case Kind::note_off:
            break;
        }
    }

    if (!overflow) return;
    // Dropped entries may have held value changes, ticks or a key press. The session's
    // state is complete, so take the values from there and drop the phase.
    const auto& base = batch.value(slot, summit::ParamId::filter_frequency);
    if (base.value) preview.observe_base(base.time, *base.value);
    const auto& phase = batch.value(slot, summit::ParamId::lfo1_phase);
    if (phase.value) preview.set_phase_setting(phase.time, *phase.value);
    preview.input_lost(*overflow);
}

} // namespace zenith::app
