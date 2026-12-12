#pragma once

// 钩爪射击：施放时算钩爪轨迹（只给木偶钩爪用，不影响动作 / 位移）。
//   3.9.0（用户：恢复钩爪直接朝前发射、飞到最远后下落、角色总是自拉的模式；不要准心、转身、未命中分支）：
//     动作标记 MGEF B08 施加 → 排一个主线程任务（3.8.1 教训：事件可能在 Papyrus 线程，不在里面改游戏状态）→
//     出膛点估计 = 角色位置 + 右 / 前 / 上偏移，方向指向 3.6.x 的设计钩点（前 1475、右 12.5、高 9.5）；
//     240 Hz 逐段射线（bhkWorld::PickObject，LOS 层 + 玩家碰撞组）模拟：直线 fRange → 水平速度衰减、按 fDropGravity 急速下落；
//     碰到地面 / 物体就停在那里（钩点），fMaxDropTime 内没碰到就停在空中。动作照常是自拉（OAR 001NightreignHookShot）。
//   时间对齐：自拉剪辑 0 s 注解 NWS_HookPullStart = 动作时间 0；HookPuppet 按它逐帧摆木偶。
//   3.9.1（用户：钩爪发射后角色稍微转向，钩爪方向与位移方向偏差）：施放时只记时间；轨迹在出膛帧（剪辑 0.2 s）算。
//   3.7.0 / 3.8.0 的命中判定、准心、转身、分档、未命中撤下（结论见追踪者技艺 README「撤回准心与未命中（3.9.0）」）。
//   4.2.0（用户：钩爪朝镜头准心打，但不要 3.8.0 那种按热键后出动作卡顿）：镜头前方 1 次射线取瞄点
//     （fAimRange，未命中取 fRange）→ 发射器到瞄点 1 次射线取锚点；不再跑 240 Hz 逐段射线。
//   4.6.0：出膛回调（Trace / 转向 / 拉拽 / 拉目标）从 HookPuppet 的木偶分支移到 HookAim::Tick()，
//     由主循环按剪辑时间轴独立触发，不再依赖钩爪 ARTO 木偶实例；目标状态按施放序号缓存，连发不串台。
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
        bool                hit = false;      // 轨迹碰到了东西（否则停在空中）
        RE::NiPoint3        origin{}, anchor{};
        std::vector<Sample> path;             // 出膛后 τ 秒的位置（世界坐标，从估计出膛点算）
        float               tEnd = 0.0f;      // 钩住 / 停住的 τ
        float               launch = 0.2f, release = 1.18f, back = 1.25f;
        bool                fired = false;    // 4.6.0：出膛回调已触发（Tick 幂等）
        bool                jumpVisual = false; // 派生专用序列还有 0.15 秒收纳
        bool                fallback = false; // 4.9.1：开始时间来自 fStartFallback 兜底（真实事件晚到时可重新对齐）
    };

    void OnDataLoaded();     // 查找标记，注册效果施加事件
    void OnGameLoaded();     // 给玩家挂动画事件监听（剪辑开始事件）
    bool Get(Shot& a_out);   // 最近一次施放（已对齐开始时间；没收到事件时按 fStartFallback）；没有返回 false
    // 4.2.0：镜头 1 次 + 发射器到瞄点 1 次射线，填 a_io 的 origin / path / tEnd / hit / anchor（主线程调用）
    void Trace(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_origin, Shot& a_io);
    // 4.6.0：主循环每帧（HookPuppet 的帧钩子）驱动平滑牵引与出膛回调，独立于 ARTO 木偶实例
    void Tick();
    bool GetTrajectory(std::uint32_t a_serial, Shot& a_out);              // 取 Tick 算好的轨迹（HookPuppet 摆木偶用）
    void SetLaunchPoint(std::uint32_t a_serial, const RE::NiPoint3& a_pos); // HookPuppet 收集到真实出膛点时写入
    bool GetDragAnchor(std::uint32_t a_serial, RE::NiPoint3& a_out);      // 牵引中钩索锚点跟随目标当前位置
    // 4.5.0 / 4.6.0：出膛帧命中锁定目标时施放环战技牵引硬直，并按 fDragDuration 平滑把目标拉到身前
    void OnTargetHit(const Shot& a_shot);
    std::uint32_t CurrentSerial();   // 最近一次施放序号（HookFacing 对照用）
}
