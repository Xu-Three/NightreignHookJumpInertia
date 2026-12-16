#pragma once

// 4.11.4：跨来源互斥 / 去重——攻击键与热键在很近的间隔内争抢同一套 BFCO 跳跃攻击行为图状态。
#include "HookAim.h"

#include <string_view>

namespace HookAttackGuard
{
    void Reset();
    void OnGraphEvent(std::string_view a_tag);  // 记录 BfcoJumpStop（BFCO 跳跃攻击进入的图事件）
    void OnLanding();                           // GroundHook 落地时记时间，保护「落地立刻再射」
    // 返回本发最终是否按空中处理；冲突时同帧发停止事件并输出 [攻击守卫] 诊断行。
    bool Resolve(bool a_airborne, RE::PlayerCharacter* a_player, HookAim::Clock::time_point a_cast);
}
