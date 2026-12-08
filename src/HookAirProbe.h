#pragma once

// 4.10.9 A+B：空中钩爪沿水平方向多点向下探测，选最远的可扎实体落点。
//   从 HookAim.cpp 拆出（该文件已 967 行，按仓库规范不再膨胀）；射线仍由 HookAim::Raycast 通过回调提供。
#include "HookAim.h"

#include <functional>

namespace HookAirProbe
{
    struct DownHit
    {
        bool         hit = false;
        RE::NiPoint3 point{};
        int          layer = -1;
    };
    using RayFn = std::function<DownHit(RE::PlayerCharacter*, const RE::NiPoint3&, const RE::NiPoint3&)>;

    struct Result
    {
        bool                        ok = false;
        std::vector<HookAim::Sample> path;
        RE::NiPoint3                anchor{};
        float tEnd = 0.0f;
        float dist = 0.0f;   // 选中的下坠起点水平距离
        float fall = 0.0f;   // 出膛点到落点的高差（正数）
        int   rays = 0;
        int   layer = -1;
    };

    // a_currentFlat：3D 判定已有命中点时的水平距离（0 = 未命中）。远处命中点不被更近的地面点抢走。
    Result Probe(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_origin,
        const RE::NiPoint3& a_dir, float a_currentFlat, const RayFn& a_ray);
}
