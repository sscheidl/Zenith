#include <zenith/app/PreviewFeed.hpp>

#include <algorithm>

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
                  const std::vector<summit::SessionEvent>& events,
                  const std::vector<summit::PerformanceEvent>& performance) {
    std::vector<Step> steps;
    steps.reserve(events.size() + performance.size());
    for (const auto& event : events) steps.push_back({event.time, &event, nullptr});
    for (const auto& item : performance) steps.push_back({item.time, nullptr, &item});
    const auto is_loss = [](const Step& step) {
        return step.event != nullptr && step.event->kind == summit::EventKind::data_loss;
    };
    std::stable_sort(steps.begin(), steps.end(), [&](const Step& a, const Step& b) {
        return a.time != b.time ? a.time < b.time : !is_loss(a) && is_loss(b);
    });

    for (const auto& step : steps) {
        if (step.event != nullptr) {
            const auto& event = *step.event;
            if (event.kind == summit::EventKind::data_loss) {
                preview.input_lost(event.time);
                continue;
            }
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
}

} // namespace zenith::app
