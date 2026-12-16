#pragma once

#include "HookAim.h"

// 尝试在空中直线命中点以远寻找落脚处。命中距离足够时不额外探地。
namespace HookAirProbe
{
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
        const RE::NiPoint3& a_dir, float a_currentFlat);
}
