#pragma once
#include "PileSurface.h"

namespace PileFire
{
    void Enable();
    void Reset();
    void Tick();
    // 返回 false 时还未施法，调用方才可以走兼容路径。
    bool Start(RE::Actor* actor, RE::SpellItem* spell, RE::NiPoint3 origin, bool charged);
}
