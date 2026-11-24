#pragma once

// 钩爪射击：施放判定（3.7.0 射线 → 3.8.0 准心 + 抛射物模拟）。
//   用户（2026-11-25）：钩爪要朝镜头准心发射；钩爪应是抛射物——飞到最大距离前不受重力，之后急速下落；平地上也要能自拉。
//   动作标记 MGEF B08 施加的同帧（TESMagicEffectApplyEvent，早于起手 Papyrus 的 PlayIdle 与 OAR 选动作）：
//     ① 准心：镜头位置沿镜头前方打射线（从角色附近起算，fAimRange），打到的点 = 瞄准点（没打到取最远点）；
//     ② 出膛点估计 = 角色位置 + 朝瞄准点的右 / 前 / 上偏移；方向 = 出膛点 → 瞄准点；
//     ③ 模拟（240 Hz，逐段 bhkWorld::PickObject，LOS 层 + 玩家碰撞组）：直线飞 fRange → 水平速度 fDropDecay 内降到 fDropKeep、
//        按 fDropGravity 急速下落；碰到东西 = 钩点；下落超过 fMaxDropDepth 或 fMaxDropTime 还没碰到 = 落空；
//     ④ 写 GLOB NWS_HookAim（1 自拉 / 2 原地收回）、NWS_HookTier（前冲 = 钩点水平距离 − fAnchorAhead，取最近档）；
//        转身朝钩点（Actor::SetHeading）并设 TDM_LockRotation（剪辑 0.15 s 的锁定 / 定时解锁照旧）。
//   时间对齐：动作剪辑 0 s 注解（自拉 NWS_HookPullStart / 未命中 NWS_HookMissStart）= 动作时间 0；HookPuppet 按它逐帧摆木偶。
namespace HookAim
{
    using Clock = std::chrono::steady_clock;

    struct Sample
    {
        float        t;
        RE::NiPoint3 p;
    };

    struct Shot
    {
        std::uint32_t       serial = 0;
        Clock::time_point   cast{}, start{};
        bool                started = false;
        bool                pull = false;     // true = 自拉动作，false = 未命中动作
        bool                hit = false;      // 抛射物碰到了东西（太近时也是 true，但播未命中动作）
        RE::NiPoint3        origin{}, anchor{};
        std::vector<Sample> path;             // 出膛后 τ 秒的位置（世界坐标，从估计出膛点算）
        float               tEnd = 0.0f;      // 钩住 / 落空停止的 τ
        float               launch = 0.2f, release = 1.18f, back = 1.25f;
    };

    void OnDataLoaded();     // 查找标记 / 全局变量，注册效果施加事件
    void OnGameLoaded();     // 给玩家挂动画事件监听（剪辑开始事件）
    bool Get(Shot& a_out);   // 最近一次施放（已对齐开始时间；没收到事件时按 fStartFallback）；没有返回 false
}
