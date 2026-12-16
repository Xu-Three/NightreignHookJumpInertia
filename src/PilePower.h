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

    // 8F0 持续一秒。同一发、同一目标共享计时，进出火场不会刷新。
    struct ContactTimer
    {
        float next{};

        bool Ready(float age, float& nextScan)
        {
            if (age >= next) {
                next = age + 1.f;
                return true;
            }
            // 快到期时提前复查，避免每次都取整到下一个 0.1 秒检测点。
            if (next < nextScan) nextScan = next;
            return false;
        }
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
