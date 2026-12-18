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
    bool SampleOrigin(RE::PlayerCharacter* player, const State& target, HookAim::Shot& shot);
    // 预瞄与实发共用选点。预览用角色局部偏移，出膛从本发爪口复测。
    bool Plan(RE::PlayerCharacter* player, const State& state, HookAim::Shot& shot);
    State Resolve(std::uint32_t serial, HookAim::Clock::time_point cast);
    void CheckToken(RE::PlayerCharacter* player, std::uint32_t serial, bool cooldownAtCast);
}
