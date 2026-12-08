#pragma once

#include "HookAim.h"

// 4.0.0 C 方案原型：动作只负责姿势，玩家位移由插件按钩爪锚点驱动。
//   施放链 / OAR 动作 / 木偶钩爪不变；自拉动作 HKX 的 extractedMotion 由构建脚本清零
//   （hook_ids.PULL_ROOT_ZERO），插件在自拉剪辑开始后按 HookAim 算出的钩点把玩家拉过去。
//   与 3.9.x 的区别：前冲距离不再固定 1375，而是“钩点水平距离 − fPullStopBefore”；
//   打在近处墙上就只拉近处，打在远处地面才拉满。3.9.2 的锁朝向保留。
//   原型只做水平拉拽（保留竖直速度，不关闭重力）；任意高度 / 斜坡贴地留到后续版本。
namespace HookPull
{
    void Install();       // 挂接 bhkCharProxyController / bhkCharRigidBodyController 的 SetLinearVelocityImpl（槽 0x07）
    void OnGameLoaded();  // 读档重置，挂动画事件（钩爪跳 / 派生攻击 / 受击时立即结束拉拽）
    void OnCast();        // 4.11.1：新一发施放时清「自本发施放以来落地过」标志
    // a_castAirborne = ResolveTarget 在施放瞬间算的 st.airborne（不在出膛帧才采物理状态）
    void Begin(RE::PlayerCharacter* a_player, const HookAim::Shot& a_shot, bool a_castAirborne);
    void End(const char* a_why);
    void Apply(RE::bhkCharacterController* a_cc, RE::hkVector4& a_io);        // 物理步：active 时改写水平速度
    bool IsInAir();       // 4.8.0：由空中 / 起跳状态物理模拟钩子维护，替代会闪烁的 bInJumpState
}
