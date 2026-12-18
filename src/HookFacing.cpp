#include "HookFacing.h"
#include "HookAim.h"
#include "Settings.h"
#include "TrueDirectionalMovementAPI.h"

namespace HookFacing
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        TDM_API::IVTDM2*   g_tdm = nullptr;
        bool               g_held = false;          // 只在主线程读写
        Clock::time_point  g_since{};
        std::uint32_t      g_serial = 0;
        float              g_yaw = 0.0f;

        const char* ResultName(TDM_API::APIResult a_r)
        {
            switch (a_r) {
            case TDM_API::APIResult::OK:           return "OK";
            case TDM_API::APIResult::NotOwner:     return "NotOwner";
            case TDM_API::APIResult::MustKeep:     return "MustKeep";
            case TDM_API::APIResult::AlreadyGiven: return "AlreadyGiven";
            case TDM_API::APIResult::AlreadyTaken: return "AlreadyTaken";
            case TDM_API::APIResult::BadThread:    return "BadThread";
            default:                               return "?";
            }
        }

        void Release(const char* a_why)
        {
            if (!g_held || !g_tdm) {
                return;
            }
            g_held = false;
            const auto r = g_tdm->ReleaseYawControl(SKSE::GetPluginHandle());
            if (Settings::hookLog) {
                auto* p = RE::PlayerCharacter::GetSingleton();
                logger::info("[锁朝向 #{}] 释放（{}，{}）：持有 {:.2f} s，期间朝向变化 {:.1f}°", g_serial, a_why, ResultName(r),
                    std::chrono::duration<float>(Clock::now() - g_since).count(), p ? (p->GetAngleZ() - g_yaw) * 57.29578f : 0.0f);
            }
        }
    }

    void Acquire(std::uint32_t serial)
    {
        auto* p = RE::PlayerCharacter::GetSingleton();
        if (!g_tdm || !p || !Settings::lockFacing || !HookAim::IsPending(serial)) {
            return;
        }
        const bool already = g_held;   // 连发时 TDM 控制权只有一份，后发接管但不重置第一发的计时
        const auto r = g_tdm->RequestYawControl(SKSE::GetPluginHandle(), 0.0f);
        g_serial = serial;
        if (!already) {
            g_since = Clock::now();
            g_yaw = p->GetAngleZ();
        }
        g_held = r == TDM_API::APIResult::OK || r == TDM_API::APIResult::AlreadyGiven;
        if (Settings::hookLog) {
            logger::info("[锁朝向 #{}] 请求 TDM 偏航控制：{}，朝向 {:.1f}°{}", g_serial, ResultName(r),
                g_yaw * 57.29578f, already ? "（沿用上一发计时，后发接管）" : "");
        }
    }

    void FaceYaw(float a_yaw)
    {
        if (!g_held || !g_tdm) {
            return;
        }
        const auto r = g_tdm->SetPlayerYaw(SKSE::GetPluginHandle(), a_yaw);
        if (Settings::hookLog) {
            logger::info("[锁朝向 #{}] 转向锚点 {:.1f}°：{}", g_serial, a_yaw * 57.29578f, ResultName(r));
        }
    }

    void OnGraphEvent(std::string_view tag)
    {
        if (!g_tdm || !Settings::lockFacing) return;
        const auto& events = Settings::unlockEvents;
        if (std::find(events.begin(), events.end(), tag) == events.end()) return;
        const auto serial = HookAim::CurrentSerial();
        auto* tasks = SKSE::GetTaskInterface();
        if (!serial || !tasks) return;
        tasks->AddTask([serial, why = std::string(tag)]() {
            if (g_serial == serial && HookAim::CurrentSerial() == serial) Release(why.c_str());
        });
    }

    void OnPostLoad()
    {
        g_tdm = reinterpret_cast<TDM_API::IVTDM2*>(TDM_API::RequestPluginAPI(TDM_API::InterfaceVersion::V2));
        logger::info("[锁朝向] TDM 接口 V2：{}", g_tdm ? "已取得" : "取不到（未装 True Directional Movement？），钩爪射击不锁朝向");
    }

    void YieldToAttack()
    {
        Release("冲刺派生接管");
    }

    void YieldToPile()
    {
        Release("桩柱接管");
    }

    void OnGameLoaded()
    {
        Release("读档");
    }

    void Update()
    {
        if (!g_held) {
            return;
        }
        if (!HookAim::CurrentSerial()) return Release("施放已撤销");
        const float held = std::chrono::duration<float>(Clock::now() - g_since).count();
        if (held > Settings::lockMax) {
            Release("超时");
            return;
        }
        HookAim::Shot s;
        if (HookAim::Get(s) && s.serial == g_serial &&
            std::chrono::duration<float>(Clock::now() - s.start).count() >= Settings::lockUntil) {
            Release("前冲结束");
        }
    }
}
