// 4.11.4：跨来源互斥 / 去重（诊断版结论与历史依据见 README 4.11.4 节）。
//   只认「本发施放之前」的 BfcoJumpStop：B57 自己在施放后发的同名事件不算，避免自我触发守卫。
#include "HookAttackGuard.h"
#include "Settings.h"

#include <atomic>
#include <chrono>

namespace HookAttackGuard
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        std::atomic<std::int64_t> g_jumpTick{ 0 };   // 最近一次 BfcoJumpStop
        std::atomic<std::int64_t> g_landTick{ 0 };   // 最近一次物理落地

        std::int64_t Tick(Clock::time_point a_t)
        {
            return a_t.time_since_epoch().count();
        }

        float Since(std::int64_t a_tick)
        {
            if (!a_tick) {
                return 99.0f;
            }
            return std::chrono::duration<float>(Clock::now().time_since_epoch() - Clock::duration(a_tick)).count();
        }
    }

    void Reset()
    {
        g_jumpTick = 0;
        g_landTick = 0;
    }

    void OnGraphEvent(std::string_view a_tag)
    {
        if (a_tag == "BfcoJumpStop") {
            g_jumpTick.store(Tick(Clock::now()), std::memory_order_relaxed);
        }
    }

    void OnLanding()
    {
        g_landTick.store(Tick(Clock::now()), std::memory_order_relaxed);
    }

    bool Resolve(bool a_airborne, RE::PlayerCharacter* a_player, HookAim::Clock::time_point a_cast)
    {
        const auto jumpTick = g_jumpTick.load(std::memory_order_relaxed);
        const auto landTick = g_landTick.load(std::memory_order_relaxed);
        const float sinceJump = Since(jumpTick);
        const float sinceLand = Since(landTick);
        const bool  beforeCast = jumpTick && jumpTick < Tick(a_cast);
        const bool  guard = Settings::attackGuard && beforeCast && sinceJump < Settings::attackGuardTime;
        // 刚落地不仲裁：避免把地面发误挂 B55（4.9.1 修过的残留误伤）
        const bool  arbitrate = guard && !a_airborne && !(landTick && sinceLand < Settings::attackGuardLanding);
        if (guard && a_player) {
            a_player->NotifyAnimationGraph(RE::BSFixedString(Settings::attackGuardStop.c_str()));
        }
        if (Settings::airDiag && Settings::hookLog) {
            logger::info("[攻击守卫] 距跳跃攻击 {:.2f} s / 距落地 {:.2f} s，施放前事件 {}，守卫 {}（同帧停止 {}），仲裁 {}，原判据 {}",
                sinceJump, sinceLand, beforeCast ? "是" : "否", guard ? "开" : "关",
                guard ? Settings::attackGuardStop.c_str() : "无", arbitrate ? "是" : "否",
                a_airborne ? "空中" : "地面");
        }
        return a_airborne || arbitrate;
    }
}
