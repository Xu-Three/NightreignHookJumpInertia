#include "PilePower.h"
#include <cassert>
#include <cstdio>
#include <limits>

int main()
{
    using namespace PilePower;
    for (int level = 1; level <= 65535; ++level) {
        const auto ground = Compute(static_cast<std::uint16_t>(level), false);
        const auto charged = Compute(static_cast<std::uint16_t>(level), true);
        assert(ground.basic == 39.f + level && charged.basic == ground.basic);
        assert(ground.half * 2 == ground.basic && charged.half == ground.half * 1.5f);
        assert(ground.perSecond * 8 == ground.basic && charged.perSecond == ground.perSecond);
    }
    assert(Compute(0, false).basic == 40.f);
    assert(Compute(41, false).half == 40.f && Compute(41, true).half == 60.f);
    assert(Compute(42, false).perSecond == 10.125f);
    assert(Compute(81, false).perSecond == 15.f && Compute(101, true).half == 105.f);
    const auto fixed = Compute(900, true, { 200, 0, .5f });
    assert(fixed.basic == 200 && fixed.half == 150 && fixed.perSecond == 100);
    assert(Compute(11, false, { 1, -1, .5f }).basic == 50.f);
    assert(Compute(11, false, { 1, std::numeric_limits<float>::max(), .5f }).basic == 50.f);
    std::puts("power: 65535 levels, fixed damage and defaults passed");
}
