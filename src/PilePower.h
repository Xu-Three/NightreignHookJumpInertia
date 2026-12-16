#pragma once
#include <cmath>
#include <cstdint>

// 每次击发只读取一次人物等级。成长、蓄力和距离衰减分别只参与一次计算。
namespace PilePower
{
    struct Settings
    {
        float initial = 40.f;
        float perLevel = 1.f;
        float burnRatio = .125f;
    };

    struct Power
    {
        float basic;
        float half;
        float perSecond;
    };

    inline Power Compute(std::uint16_t level, bool charged, Settings settings = {})
    {
        const auto calculate = [&](Settings v) {
            const float base = v.initial + (level > 1 ? level - 1 : 0) * v.perLevel;
            return Power{ base, base * (charged ? .75f : .5f), base * v.burnRatio };
        };
        const Power p = calculate(settings);
        if (!(settings.initial > 0 && settings.perLevel >= 0 && settings.burnRatio > 0) ||
            !std::isfinite(p.half) || !std::isfinite(p.perSecond) || !(p.half > 0 && p.perSecond > 0))
            return calculate({});
        return p;
    }
}
