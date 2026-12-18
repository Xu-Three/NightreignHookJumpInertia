#pragma once
#include <algorithm>

// 每次施放独立编号。事件只记时，主线程解析目标，出膛时一次性发布爪头和牵引共用的轨迹。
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
        std::vector<Sample> path;             // 出膛后 τ 秒的位置（世界坐标，实发按本帧爪口计算）
        float               tEnd = 0.0f;      // 钩住 / 停住的 τ
        float               launch = 0.2f, release = 1.18f, back = 1.25f;
        bool                fired = false;    // 4.6.0：出膛回调已触发（Tick 幂等）
        bool                jumpVisual = false; // 派生专用序列还有 0.15 秒收纳
        bool                fallback = false;  // 未收到真实开播，按 fStartFallback 对齐
        bool                freeGround = false;
        bool                ground = false;
        float               cursorY = .36f;
        bool                sight = false;    // 仅长按地面自由瞄准使用上移的准心
    };

    // 仰拍时角色在屏幕中抬高，瞄点连续跟随，平视、俯视维持原高度。
    inline float SightHeight(float z)
    {
        const float u = std::clamp((z - .35f) / .40f, 0.f, 1.f);
        return .36f - .18f * u * u * (3.f - 2.f * u);
    }
    void SightNext(Shot preview);
    void ResolveHotkey(std::uint32_t serial, bool direct);  // 施法返回后交接编号。换招与追加由主循环发起
    void YieldToPile();      // 桩柱成功起手后结束本发
    void OnDataLoaded();     // 查找标记，注册效果施加事件
    void Reset();            // 切换存档前撤销本发，不重用旧序号
    void OnGameLoaded();     // 给玩家挂动画事件监听（剪辑开始事件）
    bool Get(Shot& a_out);   // 已对齐起手的施放。BFCO 快捷交接必须收到开播事件，旧入口保留 fStartFallback
    bool IsPending(std::uint32_t serial); // 延迟任务只能操作尚未出膛的当前一发
    // 4.6.0：主循环每帧（HookPuppet 的帧钩子）驱动平滑牵引与出膛回调，独立于 ARTO 木偶实例
    void Tick();
    bool GetTrajectory(std::uint32_t a_serial, Shot& a_out);              // 取 Tick 算好的轨迹（HookPuppet 摆木偶用）
    bool GetDragAnchor(std::uint32_t a_serial, RE::NiPoint3& a_out);      // 牵引中钩索锚点跟随目标当前位置
    std::uint32_t CurrentSerial();   // 最近一次施放序号（HookFacing 对照用）
}
