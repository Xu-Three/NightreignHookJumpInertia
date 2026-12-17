#pragma once

#include "HookAim.h"

// 游戏世界的读取集中在 HookWorld.cpp。轨迹计算和测试使用同一组相机、射线接口。
namespace HookTrajectory
{
    struct Hit
    {
        bool         hit = false;
        RE::NiPoint3 point{};
        float        fraction = 1.0f;
        int          layer = -1;
    };

    bool Camera(RE::PlayerCharacter* player, RE::NiPoint3& position, RE::NiPoint3& forward);
    void SightRay(const RE::NiPoint3& pos, RE::NiPoint3& forward);
    Hit Raycast(RE::PlayerCharacter* player, const RE::NiPoint3& from, const RE::NiPoint3& to);

    // 有锁定钩点时不再计算准心。空中位移取水平锚点，爪头路径仍保留高度。
    void Trace(RE::PlayerCharacter* player, const RE::NiPoint3& origin, HookAim::Shot& shot,
        bool airborne, const RE::NiPoint3* lockedAnchor);

    inline RE::NiPoint3 Normalize(const RE::NiPoint3& a_v)
    {
        const float n = a_v.Length();
        return n > 1e-6f ? a_v / n : RE::NiPoint3(0.0f, 1.0f, 0.0f);
    }
}
