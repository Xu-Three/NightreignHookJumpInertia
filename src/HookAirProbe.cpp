#include "HookAirProbe.h"
#include "HookTrajectory.h"
#include "Settings.h"

namespace HookAirProbe
{
    Result Probe(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_origin,
        const RE::NiPoint3& a_dir, float a_currentFlat)
    {
        Result r;
        RE::NiPoint3 dir = a_dir;
        // B 硬约束：空中下坠起点方向不允许朝上
        if (dir.z > 0.0f) {
            dir.z = 0.0f;
            dir = HookTrajectory::Normalize(dir);
        }
        const float maxDist = (std::min)(Settings::airDropStart, Settings::range);
        const int   steps = std::clamp(Settings::airProbeSteps, 1, 8);
        // A2：远处已有真实命中点时不抢；只改善近距命中（当前水平 < 最大探测距离的 55%）
        if (a_currentFlat > 0.0f && a_currentFlat >= maxDist * 0.55f) {
            return r;
        }
        // 按原有采样距离从远到近检查，第一个命中就是最远落点。
        // 点距小于已有落点 + 100 时，所有更近的点也不可能通过筛选。
        RE::NiPoint3 best{};
        float bestD = 0.0f;
        for (int i = steps; i >= 1; --i) {
            const float d = maxDist * static_cast<float>(i) / static_cast<float>(steps);
            if (a_currentFlat > 0.f && d < a_currentFlat + 100.f) break;
            const auto from = a_origin + dir * d;
            const auto down = HookTrajectory::Raycast(a_player, from,
                from - RE::NiPoint3(0.f, 0.f, Settings::airDownProbeRange));
            ++r.rays;
            if (down.hit) {
                bestD = d;
                best = down.point;
                r.layer = down.layer;
                break;
            }
        }
        if (bestD <= 0.f) return r;

        const float        tStraight = bestD / Settings::speed;
        const RE::NiPoint3 horizEnd = a_origin + dir * bestD;
        const float        fallDist = (best - horizEnd).Length();
        const float        tEnd = tStraight + std::clamp(fallDist / Settings::speed, 0.02f, 1.2f);
        r.path = { { 0.0f, a_origin }, { tStraight, horizEnd }, { tEnd, best } };
        r.anchor = best;
        r.tEnd = tEnd;
        r.dist = bestD;
        r.fall = a_origin.z - best.z;
        r.ok = true;
        return r;
    }
}
