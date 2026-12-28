#include "Check.hpp"

#include <zenith/summit/ControlStream.hpp>
#include <zenith/summit/Parameters.hpp>

using namespace zenith::summit;

namespace {

void test_parameter_map() {
    // Addresses and ranges as published in Novation's MIDI parameters list.
    const auto& resonance = spec(ParamId::filter_resonance);
    CHECK(resonance.kind == AddressKind::cc && resonance.first == 79);
    CHECK(resonance.min == 0 && resonance.max == 127);
    const auto& frequency = spec(ParamId::filter_frequency);
    CHECK(frequency.kind == AddressKind::cc_pair && frequency.first == 29 &&
          frequency.second == 61);
    CHECK(frequency.min == 0 && frequency.max == 255);
    const auto& phase = spec(ParamId::lfo1_phase);
    CHECK(phase.kind == AddressKind::nrpn && phase.first == 0 && phase.second == 70);
    CHECK(phase.min == 0 && phase.max == 120);
    for (const auto& item : all_params()) {
        CHECK(!item.source.empty());
        CHECK(!item.stable_id.empty());
    }
    CHECK(in_range(ParamId::lfo1_phase, 120));
    CHECK(!in_range(ParamId::lfo1_phase, 121));
    CHECK(!in_range(ParamId::filter_resonance, 128));
    CHECK(!in_range(ParamId::filter_frequency, 256));
}

void test_pair_split_assumption_a1() {
    // Every 8-bit value survives the split, and only 0 or 64 is a valid second byte.
    for (std::uint16_t value = 0; value <= 255; ++value) {
        const auto bytes = split_pair(value);
        CHECK(bytes.first <= 127);
        CHECK(bytes.second == 0 || bytes.second == 64);
        CHECK(join_pair(bytes.first, bytes.second) == value);
    }
    CHECK(split_pair(0).first == 0 && split_pair(0).second == 0);
    CHECK(split_pair(1).first == 0 && split_pair(1).second == 64);
    CHECK(split_pair(255).first == 127 && split_pair(255).second == 64);
    CHECK(!join_pair(10, 1));
    CHECK(!join_pair(10, 127));
}

void test_encoding() {
    const auto resonance = encode_edit(2, ParamId::filter_resonance, 127);
    CHECK(resonance.count == 1);
    CHECK((resonance.messages[0] == ControlChangeBytes{0xb2, 79, 127}));

    const auto frequency = encode_edit(0, ParamId::filter_frequency, 255);
    CHECK(frequency.count == 2);
    CHECK((frequency.messages[0] == ControlChangeBytes{0xb0, 29, 127}));
    CHECK((frequency.messages[1] == ControlChangeBytes{0xb0, 61, 64}));

    const auto phase = encode_edit(15, ParamId::lfo1_phase, 120);
    CHECK(phase.count == 3);
    CHECK((phase.messages[0] == ControlChangeBytes{0xbf, 99, 0}));
    CHECK((phase.messages[1] == ControlChangeBytes{0xbf, 98, 70}));
    CHECK((phase.messages[2] == ControlChangeBytes{0xbf, 6, 120}));

    CHECK(encode_edit(0, ParamId::lfo1_phase, 121).count == 0);
    CHECK(encode_edit(0, ParamId::filter_resonance, 128).count == 0);
    CHECK(encode_edit(0, ParamId::filter_frequency, 256).count == 0);
    CHECK(encode_edit(16, ParamId::filter_resonance, 1).count == 0);
}

void test_single_controller() {
    ControlStream stream;
    const auto result = stream.on_control_change(3, 79, 0);
    CHECK(result.notes.empty());
    CHECK((result.value == ControlValue{3, ParamId::filter_resonance, 0}));
    CHECK((stream.on_control_change(3, 79, 127).value ==
           ControlValue{3, ParamId::filter_resonance, 127}));
}

void test_pair_boundaries_and_partials() {
    ControlStream stream;
    CHECK(!stream.on_control_change(0, 29, 127).value); // first half only
    CHECK(stream.has_pending(0));
    CHECK((stream.on_control_change(0, 61, 64).value ==
           ControlValue{0, ParamId::filter_frequency, 255}));
    CHECK(!stream.has_pending(0));

    CHECK(!stream.on_control_change(0, 29, 0).value);
    CHECK((stream.on_control_change(0, 61, 0).value ==
           ControlValue{0, ParamId::filter_frequency, 0}));

    // Second half without a first: reported, no value.
    auto orphan = stream.on_control_change(0, 61, 64);
    CHECK(!orphan.value);
    CHECK(orphan.notes.size() == 1 &&
          orphan.notes[0].kind == StreamNoteKind::pair_second_without_first);

    // First half twice: the earlier one is reported and the later one wins.
    CHECK(stream.on_control_change(0, 29, 10).notes.empty());
    auto replaced = stream.on_control_change(0, 29, 20);
    CHECK(!replaced.value);
    CHECK(replaced.notes.size() == 1 &&
          replaced.notes[0].kind == StreamNoteKind::pair_first_replaced);
    CHECK((stream.on_control_change(0, 61, 0).value ==
           ControlValue{0, ParamId::filter_frequency, 40}));

    // A second byte outside assumption A1 is never decoded and ends the pair.
    CHECK(!stream.on_control_change(0, 29, 10).value);
    auto unexpected = stream.on_control_change(0, 61, 1);
    CHECK(!unexpected.value);
    CHECK(unexpected.notes.size() == 1 &&
          unexpected.notes[0].kind == StreamNoteKind::pair_second_unexpected);
    CHECK(!stream.has_pending(0));

    // Another controller between the halves does not break the pair.
    CHECK(!stream.on_control_change(0, 29, 64).value);
    CHECK((stream.on_control_change(0, 79, 5).value ==
           ControlValue{0, ParamId::filter_resonance, 5}));
    CHECK((stream.on_control_change(0, 61, 64).value ==
           ControlValue{0, ParamId::filter_frequency, 129}));
}

void test_interleaved_channels() {
    ControlStream stream;
    // Part A on channel 1, Part B on channel 2, halves and NRPN steps interleaved.
    CHECK(!stream.on_control_change(1, 29, 100).value);
    CHECK(!stream.on_control_change(2, 29, 5).value);
    CHECK(!stream.on_control_change(1, 99, 0).value);
    CHECK(!stream.on_control_change(2, 99, 0).value);
    CHECK((stream.on_control_change(2, 61, 64).value ==
           ControlValue{2, ParamId::filter_frequency, 11}));
    CHECK(!stream.on_control_change(2, 98, 70).value);
    CHECK((stream.on_control_change(1, 61, 0).value ==
           ControlValue{1, ParamId::filter_frequency, 200}));
    // Channel 1 has only half an NRPN selection; channel 2 is complete.
    auto incomplete = stream.on_control_change(1, 6, 9);
    CHECK(!incomplete.value);
    CHECK(incomplete.notes.size() == 1 &&
          incomplete.notes[0].kind == StreamNoteKind::nrpn_data_without_selection);
    CHECK((stream.on_control_change(2, 6, 120).value ==
           ControlValue{2, ParamId::lfo1_phase, 120}));
    CHECK(!stream.on_control_change(1, 98, 70).value);
    CHECK((stream.on_control_change(1, 6, 1).value == ControlValue{1, ParamId::lfo1_phase, 1}));
}

void test_nrpn_rules() {
    ControlStream stream;
    // The selection persists for further data entry.
    CHECK(!stream.on_control_change(0, 99, 0).value);
    CHECK(!stream.on_control_change(0, 98, 70).value);
    CHECK((stream.on_control_change(0, 6, 0).value == ControlValue{0, ParamId::lfo1_phase, 0}));
    CHECK((stream.on_control_change(0, 6, 60).value == ControlValue{0, ParamId::lfo1_phase, 60}));

    // The assembler passes 121 through; the session applies the documented range.
    CHECK((stream.on_control_change(0, 6, 121).value ==
           ControlValue{0, ParamId::lfo1_phase, 121}));

    // Data entry LSB is reported and not used (assumption A2).
    auto lsb = stream.on_control_change(0, 38, 3);
    CHECK(!lsb.value);
    CHECK(lsb.notes.size() == 1 && lsb.notes[0].kind == StreamNoteKind::nrpn_data_lsb_ignored);

    // An NRPN outside the map.
    CHECK(!stream.on_control_change(0, 98, 71).value);
    auto unknown = stream.on_control_change(0, 6, 5);
    CHECK(!unknown.value);
    CHECK(unknown.notes.size() == 1 &&
          unknown.notes[0].kind == StreamNoteKind::nrpn_unknown_address);

    // An RPN selection takes data entry away from the NRPN.
    CHECK(!stream.on_control_change(0, 98, 70).value);
    CHECK(!stream.on_control_change(0, 101, 0).value);
    CHECK(!stream.on_control_change(0, 100, 0).value);
    auto after_rpn = stream.on_control_change(0, 6, 5);
    CHECK(!after_rpn.value);
    CHECK(after_rpn.notes.size() == 1 &&
          after_rpn.notes[0].kind == StreamNoteKind::nrpn_data_without_selection);

    // The null function deselects.
    CHECK(!stream.on_control_change(0, 99, 0).value);
    CHECK(!stream.on_control_change(0, 98, 70).value);
    CHECK(!stream.on_control_change(0, 99, 127).value);
    CHECK(!stream.on_control_change(0, 98, 127).value);
    CHECK(!stream.on_control_change(0, 6, 5).value);
    CHECK(!stream.has_pending(0));
}

void test_unmapped_and_drop() {
    ControlStream stream;
    auto unmapped = stream.on_control_change(0, 7, 100);
    CHECK(!unmapped.value);
    CHECK(unmapped.notes.size() == 1 &&
          unmapped.notes[0].kind == StreamNoteKind::unmapped_controller);

    CHECK(!stream.on_control_change(4, 29, 1).value);
    CHECK(!stream.on_control_change(5, 99, 0).value);
    const auto dropped = stream.drop_pending();
    CHECK(dropped.size() == 2);
    CHECK(dropped[0].kind == StreamNoteKind::pending_dropped && dropped[0].channel == 4);
    CHECK(dropped[1].kind == StreamNoteKind::pending_dropped && dropped[1].channel == 5);
    CHECK(!stream.has_pending(4) && !stream.has_pending(5));
    // The second half that follows a drop is an orphan, not a value.
    CHECK(!stream.on_control_change(4, 61, 0).value);
    CHECK(stream.drop_pending().empty());
}

} // namespace

int main() {
    test_parameter_map();
    test_pair_split_assumption_a1();
    test_encoding();
    test_single_controller();
    test_pair_boundaries_and_partials();
    test_interleaved_channels();
    test_nrpn_rules();
    test_unmapped_and_drop();
    return zenith::test::finish("ControlStreamTests");
}
