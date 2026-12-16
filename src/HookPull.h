#pragma once

#include "HookAim.h"

// 水平自拉、钩爪跳交接和落地滑行共用控制器。竖直速度始终由游戏处理。
namespace HookPull
{
    void Install();
    void Reset();
    void OnCast();
    void OnGraphEvent(std::string_view tag);
    void Begin(RE::PlayerCharacter* player, const HookAim::Shot& shot, bool castAirborne);
    void End(const char* why);
    bool IsInAir();
}
