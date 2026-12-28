#include "Check.hpp"

#include <zenith/app/HostParams.hpp>

#include <cstdio>
#include <set>

using namespace zenith::app;
using namespace zenith::summit;

int main() {
    // The hash, on values worked out by hand: 'a' = 97, "ab" = 97 * 31 + 98.
    CHECK(vst3_param_id("") == 0);
    CHECK(vst3_param_id("a") == 97);
    CHECK(vst3_param_id("ab") == 3105);

    const auto params = host_params();
    CHECK(params.size() == slot_count * param_count);
    std::set<std::string> ids;
    std::set<std::uint32_t> numbers;
    for (const auto& param : params) {
        CHECK(ids.insert(param.id).second);
        CHECK(numbers.insert(param.vst3_id).second); // no two parameters share a ParamID
        CHECK(param.vst3_id == vst3_param_id(param.id));
        CHECK(param.vst3_id <= 0x7fffffffu);
        CHECK(param.id.rfind(std::string(spec(param.param).stable_id) + "/", 0) == 0);
        std::printf("vstp%-11u %-34s %s\n", param.vst3_id, param.id.c_str(), param.name.c_str());
    }
    CHECK(params.front().id == "summit.filter.resonance/single");
    CHECK(params.front().name == "Single Filter Resonance");
    CHECK(params.back().id == "summit.lfo1.phase/b" && params.back().slot == Slot::part_b);

    // Published numbers. A change here breaks saved host automation and the MCP route;
    // never edit an existing line, only add new ones.
    const auto number = [&](const char* id) { return vst3_param_id(id); };
    CHECK(number("summit.filter.resonance/single") == 157447710u);
    CHECK(number("summit.filter.frequency/single") == 815484240u);
    CHECK(number("summit.lfo1.phase/single") == 1017888749u);
    CHECK(number("summit.filter.resonance/a") == 965722315u);
    CHECK(number("summit.filter.frequency/a") == 1404416601u);
    CHECK(number("summit.lfo1.phase/a") == 300241308u);
    CHECK(number("summit.filter.resonance/b") == 965722316u);
    CHECK(number("summit.filter.frequency/b") == 1404416602u);
    CHECK(number("summit.lfo1.phase/b") == 300241309u);
    return zenith::test::finish("HostParamTests");
}
