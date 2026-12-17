#pragma once
#include "HookRange.h"

// 物理步只写水平分量。返回结束原因时调用方必须保留引擎原速度。
namespace HookMotion
{
    using Clock = std::chrono::steady_clock;

    // 游戏单位 / Havok 米（同 Carry / Blast 的 69.99125）
    constexpr float kUnitsPerHavok = 69.99125f;

    struct Step
    {
        const char* stop{};
        float x{}, y{};                 // Havok 单位
        float time{}, speed{}, distance{};  // 诊断用游戏单位
    };

    struct State
    {
        bool                           active = false;
        std::uint32_t                  serial = 0;
        Clock::time_point              start{};        // 自拉剪辑 0 s
        RE::NiPoint3                   target{};
        RE::bhkCharacterController*     controller = nullptr;
        float                          startAt = 0.45f; // 相对剪辑 0 s
        float                          endAt = 1.90f;
        float                          speedMax = 1800.0f;
        float                          arrive = 5.0f;
        Clock::time_point              lastLog{};
        // 钩爪跳交接：NWS_HookJumpGo 后按 jumpFrom → jumpSpeed 过渡，保持 jumpUntil 秒
        bool                           ground = false;
        float                          dirX{}, dirY{};
        bool                           jump = false;
        Clock::time_point              jumpStart{};
        float                          jumpFrom = 0.0f;
        float                          jumpSpeed = 888.65f;
        float                          jumpBlend = 0.283f;
        float                          jumpUntil = 0.45f;
        float                          jumpDirX = 0.0f, jumpDirY = 1.0f;
        // 落地滑行：空中钩爪位移途中落地后，把拉拽最后一帧的水平速度接成衰减冲量，
        //   覆盖「拉拽结束 → 空中动作收招」的空档（动作根位移全 0，否则原地卡住）。
        bool                           slide = false;
        bool                           wasAir = false, landed = false;
        Clock::time_point              slideStart{};
        float                          slideVX = 0.0f, slideVY = 0.0f;  // Havok 单位/s（4.11.1：最近 0.2 s 峰值）
        float                          slideFrom = 0.0f;                // 单位/s，日志用
        Clock::time_point              slidePeakAt{};                    // 峰值采样时刻
        float                          slideTime = 0.50f;               // 本发滑行时长（随初速缩放）
        float                          travel = 0.0f;                   // 本发水平行程，补足冲量的判据

        Step Evaluate(Clock::time_point now, const RE::NiPoint3* position)
        {
            if (jump) {
                const float t = std::chrono::duration<float>(now - jumpStart).count();
                if (t >= jumpUntil) return { "钩爪跳交接完成" };
                const float u = std::clamp(t / jumpBlend, 0.f, 1.f);
                const float speed = jumpFrom + (jumpSpeed - jumpFrom) * u * u * (3.f - 2.f * u);
                return { nullptr, jumpDirX * speed / kUnitsPerHavok, jumpDirY * speed / kUnitsPerHavok, t, speed };
            }
            if (slide) {
                const float t = std::chrono::duration<float>(now - slideStart).count();
                if (t >= slideTime) return { "落地滑行结束" };
                const float k = 1.f - t / (std::max)(slideTime, .01f);
                return { nullptr, slideVX * k, slideVY * k, t, slideFrom * k };
            }
            const float t = std::chrono::duration<float>(now - start).count();
            if (t >= endAt) return { "到达时间" };
            if (t < startAt) return { nullptr, 0.f, 0.f, t };
            if (!position) return { "玩家不存在" };

            const float dx = target.x - position->x, dy = target.y - position->y;
            const float dist = std::sqrt(dx * dx + dy * dy);
            if (ground) {
                const float left = dx * dirX + dy * dirY;
                if (left <= arrive) return { "到达自由钩点" };
                const float speed = (std::min)(speedMax, HookRange::Speed(left, endAt - t, endAt - startAt, travel));
                return { nullptr, dirX * speed / kUnitsPerHavok, dirY * speed / kUnitsPerHavok, t, speed, left };
            }
            if (dist <= arrive) return { "到达目标" };
            const float remaining = (std::max)(endAt - t, .02f);
            const float speed = (std::min)(speedMax, dist / remaining);
            if (speed < 1.f) return { "速度过低" };
            const float vx = dx / dist * speed / kUnitsPerHavok;
            const float vy = dy / dist * speed / kUnitsPerHavok;

            // 保留最近 0.2 秒的峰值，避免贴近目标时的减速吃掉滑行。
            if (vx * vx + vy * vy >= slideVX * slideVX + slideVY * slideVY ||
                std::chrono::duration<float>(now - slidePeakAt).count() >= .2f) {
                slideVX = vx;
                slideVY = vy;
                slidePeakAt = now;
            }
            return { nullptr, vx, vy, t, speed, dist };
        }
    };
}
