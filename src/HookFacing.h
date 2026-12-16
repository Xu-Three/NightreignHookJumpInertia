#pragma once

// 3.9.2 钩爪射击锁朝向（用户：3.9.1 没锁住——按热键出钩后再按移动键仍能转向，钩爪方向和位移方向不一致）。
//   3.9.1 实测日志：出膛后到松钩角色转了 90°~178°（14 次里 10 次）。原因：TDM 读锁用 GetGraphVariableBool("TDM_LockRotation")，
//   变量不在行为图里时 Payload @SGVB 写不进、读出来恒为 false；且 TDM 的“瞬时转向”分支本来就不看这个锁。
//   做法：用 TDM 官方模组接口（IVTDM2::RequestYawControl）——拿到偏航控制权期间 TDM 不再按移动输入 / 准心 / 锁定目标 / 磁吸
//   改玩家朝向（源码 DirectionalMovementHandler 2.3.1：_bYawControlledByPlugin 时这些路径全部跳过，不调 SetPlayerYaw 就不转）。
//     施放（动作标记 B08 施加）→ 主线程 RequestYawControl(句柄, 0) → 自拉剪辑开始后 fLockUntil 秒（默认 2.0 = 前冲结束）释放；
//     提前释放：钩爪跳起跳 NWS_HookJumpGo、派生攻击 Bfco_AttackStartFX / preHitFrame / weaponSwing（同 NWSHookWindow）、读档；
//     兜底：施放后 fLockMax 秒必释放。没装 TDM / 接口拿不到时只记日志（Payload 的 TDM_LockRotation 仍保留）。
namespace HookFacing
{
    void OnPostLoad();       // 取 TDM 接口
    void YieldToPile();      // 桩柱成功起手后结束本发
    void OnDataLoaded();     // 注册效果施加事件
    void OnGameLoaded();     // 释放残留控制、挂动画事件
    void Update();           // 主循环每帧：到时释放（HookPuppet 的帧钩子里调用）
    void FaceYaw(float a_yaw);   // 4.2.0：出膛帧把角色转向锚点（TDM SetPlayerYaw，持有偏航控制权时有效）
}
