// 4.10.9 A+B：空中钩爪多点向下探测。解决 4.10.8 的「脚下有地、前方一处是悬崖」仍 MISS，
//   以及近距命中把位移压到 163~517 的问题；钩点始终是射线真实命中的实体，不虚构钩点（定稿第 3 条不变）。
#include "HookAirProbe.h"
#include "Settings.h"

#include <algorithm>

namespace HookAirProbe
{
    namespace
    {
        RE::NiPoint3 Normalize(const RE::NiPoint3& a_v)
        {
            const float n = a_v.Length();
            return n > 1e-6f ? a_v / n : RE::NiPoint3(0.0f, 1.0f, 0.0f);
        }
    }

    Result Probe(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_origin,
        const RE::NiPoint3& a_dir, float a_currentFlat, const RayFn& a_ray)
    {
        Result r;
        RE::NiPoint3 dir = a_dir;
        // B 硬约束：空中下坠起点方向不允许朝上（3D 判定 aim 仍在 HookAim 里保持原样）
        if (dir.z > 0.0f) {
            dir.z = 0.0f;
            dir = Normalize(dir);
        }
        const float maxDist = (std::min)(Settings::airDropStart, Settings::range);
        const int   steps = std::clamp(Settings::airProbeSteps, 1, 8);
        // A2：远处已有真实命中点时不抢；只改善近距命中（当前水平 < 最大探测距离的 55%）
        if (a_currentFlat > 0.0f && a_currentFlat >= maxDist * 0.55f) {
            return r;
        }
        RE::NiPoint3 best{};
        float        bestD = 0.0f;
        for (int i = 1; i <= steps; ++i) {
            const float d = maxDist * static_cast<float>(i) / static_cast<float>(steps);
            const auto  from = a_origin + dir * d;
            const auto  down = a_ray(a_player, from,
                from - RE::NiPoint3(0.0f, 0.0f, Settings::airDownProbeRange));
            ++r.rays;
            if (down.hit && d > bestD) {
                bestD = d;
                best = down.point;
                r.layer = down.layer;
            }
        }
        if (bestD <= 0.0f || (a_currentFlat > 0.0f && bestD < a_currentFlat + 100.0f)) {
            return r;
        }
        // 三点折线：先水平飞到探测点，再斜向下坠到真实落点（B 的 3D 视觉，Z 单调不增）。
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
