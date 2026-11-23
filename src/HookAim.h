#pragma once

// 3.7.0 钩爪射击命中判定（用户：钩爪明显没命中地形或敌人时不拉自己位移，只有动画表现）。
//   施放热键 → 触发法术给玩家施加动作标记 MGEF B08 → 本模块收到 TESMagicEffectApplyEvent（原生、同帧，早于起手 Papyrus 脚本
//   NWSHookStart 的 PlayIdle 与 OAR 选动作）→ 从胸前沿“指向设计钩点（前 1475、右 12.5、高 9.5）”的方向打一条射线，
//   长度 = 起点到钩点距离 × fRayOvershoot。打到碰撞（地形 / 静态物 / 角色，LOS 层，忽略玩家自己）= 命中，否则 = 未命中；
//   结果写进 GLOB NWS_HookAim（1 命中 / 2 未命中），OAR 目录 001NightreignHookShot-Miss 以“== 2”为条件换成原地发射-收回动作。
//   没有本插件时 GLOB 保持 0，自拉照常（与 3.6.x 相同）。
// 做法参考：射线 bhkWorld::PickObject + 玩家碰撞组 + LOS 层（同 Precision / TrueHUD 等常见写法），读写锁 worldLock。
namespace HookAim
{
    void OnDataLoaded();                 // 查找标记 / 全局变量，注册效果施加事件
    float SinceCast();                   // 最近一次施放到现在的秒数（< 0 = 没有）
    std::uint32_t Serial();              // 施放序号（日志对照用）
}
