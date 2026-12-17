#pragma once
#include "HookAim.h"

namespace HookDrag
{
    void Reset();
    float Height(RE::Actor* target);
    void Schedule(const HookAim::Shot& shot, RE::Actor* target, RE::SpellItem* spell, bool pullTarget, bool airborne);
    void Tick();
    bool Anchor(std::uint32_t serial, RE::NiPoint3& out);
}
