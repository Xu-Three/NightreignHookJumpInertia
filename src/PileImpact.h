#pragma once
#include "PilePower.h"

namespace PileImpact
{
    // 不保留跨帧角色、武器或场景节点裸指针。
    struct Shot
    {
        std::uint32_t serial;
        RE::FormID weapon;
        RE::FormID spell;
        PilePower::Power power;
        bool charged{};
    };

    bool Install();
    void OnDataLoaded();
    void Reset();
    void Release(std::uint32_t serial);
    void Dispatch();
    RE::FormID Create(RE::Actor* actor, RE::BGSExplosion* base, RE::NiPoint3 pos, const Shot& shot);
    void Apply(RE::Actor* player, RE::Actor* target, RE::SpellItem* magic, float amount, std::uint32_t serial);
}
