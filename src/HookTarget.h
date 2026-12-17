#pragma once

#include "HookAim.h"

namespace HookTarget
{
    // 只在主线程持有目标。出膛时整份移动给本发，之后由牵引和破防各自按需持有。
    struct State
    {
        std::uint32_t serial{};
        RE::NiPointer<RE::Actor> target;
        bool pull{};
        bool airborne{};
        bool cooldownAtCast{};
    };

    void OnDataLoaded(RE::TESDataHandler* data);
    State Select(RE::PlayerCharacter* player, State state);
    // 预瞄与实发共用选点。参照坐标只在本次调用读取，真实出膛忽略它。
    bool Plan(RE::PlayerCharacter* player, const State& state, HookAim::Shot& shot, const RE::NiPoint3* sight = nullptr);
    State Resolve(std::uint32_t serial, HookAim::Clock::time_point cast);
    void CheckToken(RE::PlayerCharacter* player, std::uint32_t serial, bool cooldownAtCast);
}
