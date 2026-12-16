#include "PilePower.h"
#include <cassert>
#include <cstdio>
#include <limits>
#include <initializer_list>

int main()
{
    using namespace PilePower;
    // 含抖动的帧间隔，连续接触十秒应恰好结算十次。多片或同帧重复查询不能叠加。
    for (int fps : { 24, 30, 49, 60, 90, 120, 144 }) {
        ContactTimer timer;
        int count = 0;
        float age = 0, scan = 0, last = -1;
        for (int i = 0; age < 10.f; ++i, age += (i % 2 ? 1.15f : .85f) / fps) {
            if (age < scan) continue;
            do { scan += .1f; } while (scan <= age);
            if (timer.Ready(age, scan)) {
                assert(age >= last + 1.f);
                last = age;
                ++count;
            }
            assert(!timer.Ready(age, scan));
        }
        assert(count == 10);
    }
    ContactTimer late;
    float scan = 4.f;
    assert(late.Ready(.1f, scan) && !late.Ready(.9f, scan) && scan == 1.1f);
    assert(late.Ready(7.f, scan) && !late.Ready(7.05f, scan));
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
