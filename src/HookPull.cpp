#include "HookPull.h"
#include "Settings.h"

#include <xmmintrin.h>

namespace HookPull
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        // 游戏单位 / Havok 米（同 Carry / Blast 的 69.99125）
        constexpr float kUnitsPerHavok = 69.99125f;
        // SetLinearVelocityImpl 的 vtable 槽（CommonLib 头文件注释与实际一致）
        constexpr std::size_t kSetLinearVelocitySlot = 0x07;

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
        };

        State              g_state;
        std::mutex         g_lock;
        std::atomic<bool>  g_active{ false };

        using SetLinearVelocityFn = void (*)(RE::bhkCharacterController*, const RE::hkVector4&);
        using SimulateFn = void (*)(RE::bhkCharacterState*, RE::bhkCharacterController*);
        SetLinearVelocityFn g_origProxy = nullptr;
        SetLinearVelocityFn g_origRigid = nullptr;
        SimulateFn          g_origGround = nullptr;

        float Seconds(Clock::time_point a_from)
        {
            return std::chrono::duration<float>(Clock::now() - a_from).count();
        }

        void EndLocked(const char* a_why)
        {
            if (!g_state.active) {
                return;
            }
            const auto serial = g_state.serial;
            const auto elapsed = Seconds(g_state.start);
            g_state.active = false;
            g_active.store(false, std::memory_order_relaxed);
            if (Settings::hookLog) {
                logger::info("[拉拽 #{}] 结束：{}（剪辑开始后 {:.2f} s）", serial, a_why, elapsed);
            }
        }
    }

    void Begin(RE::PlayerCharacter* a_player, const HookAim::Shot& a_shot)
    {
        if (!Settings::pullEnabled || !a_player || !a_shot.serial) {
            return;
        }
        auto* cc = a_player->GetCharController();
        if (!cc) {
            return;
        }

        const auto pos = a_player->GetPosition();
        const auto anchor = a_shot.anchor;
        float dx = anchor.x - pos.x;
        float dy = anchor.y - pos.y;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len < 1.0f) {
            if (Settings::hookLog) {
                logger::info("[拉拽 #{}] 钩点水平距离 {:.0f}，不拉", a_shot.serial, len);
            }
            return;
        }
        const float ux = dx / len, uy = dy / len;
        RE::NiPoint3 target{ anchor.x - ux * Settings::pullStopBefore, anchor.y - uy * Settings::pullStopBefore, pos.z };
        const float tx = target.x - pos.x, ty = target.y - pos.y;
        const float travel = std::sqrt(tx * tx + ty * ty);
        // 钩爪飞到锚点后再开始拉（近处墙 0.45 s，远处地面约 0.6 s），不早于 fPullStart；
        // 未命中 / 飞得太久时按 0.90 s 封顶，避免钩爪还在飞、人已经该被拉走
        const float hitAt = a_shot.hit ? a_shot.launch + a_shot.tEnd + 0.02f : Settings::pullStart;
        const float startAt = (std::max)(Settings::pullStart, (std::min)(hitAt, 0.90f));
        // 用时按行程估算（短距离快拉、长距离不超过动作的前冲段），再由 fPullEnd 封顶
        const float travelTime = std::clamp(travel / Settings::pullSpeedNominal, Settings::pullMinTime, Settings::pullMaxTime);
        const float endAt = (std::max)(startAt + 0.1f, (std::min)(Settings::pullEnd, startAt + travelTime));

        {
            std::lock_guard l(g_lock);
            if (g_state.active && g_state.serial == a_shot.serial) {
                return;
            }
            g_state = State{};
            g_state.active = true;
            g_state.serial = a_shot.serial;
            g_state.start = a_shot.start;
            g_state.target = target;
            g_state.controller = cc;
            g_state.startAt = startAt;
            g_state.endAt = endAt;
            g_state.speedMax = Settings::pullSpeedMax;
            g_state.arrive = Settings::pullArrive;
            g_state.lastLog = Clock::now();
        }
        g_active.store(true, std::memory_order_relaxed);
        if (Settings::hookLog) {
            logger::info("[拉拽 #{}] 开始：钩点 ({:.0f}, {:.0f}, {:.0f})，{}；目标 ({:.0f}, {:.0f}, {:.0f})，水平行程 {:.0f}，"
                         "剪辑 {:.2f}~{:.2f} s，最大 {:.0f} 单位/s",
                a_shot.serial, anchor.x, anchor.y, anchor.z, a_shot.hit ? "命中" : "未命中（空中钩点）",
                target.x, target.y, target.z, travel, startAt, endAt, Settings::pullSpeedMax);
        }
    }

    void End(const char* a_why)
    {
        std::lock_guard l(g_lock);
        EndLocked(a_why);
    }

    void Apply(RE::bhkCharacterController* a_cc, RE::hkVector4& a_io)
    {
        if (!g_active.load(std::memory_order_relaxed)) {
            return;
        }

        std::uint32_t serial = 0;
        Clock::time_point start{};
        RE::NiPoint3 target{};
        float startAt = 0.0f, endAt = 0.0f, speedMax = 0.0f, arrive = 0.0f;
        Clock::time_point lastLog{};
        {
            std::lock_guard l(g_lock);
            if (!g_state.active || g_state.controller != a_cc) {
                return;
            }
            serial = g_state.serial;
            start = g_state.start;
            target = g_state.target;
            startAt = g_state.startAt;
            endAt = g_state.endAt;
            speedMax = g_state.speedMax;
            arrive = g_state.arrive;
            lastLog = g_state.lastLog;
        }

        const auto now = Clock::now();
        const float t = std::chrono::duration<float>(now - start).count();
        if (t >= endAt) {
            End("到达时间");
            return;
        }

        float* q = a_io.quad.m128_f32;
        if (t < startAt) {   // 钩爪还在飞 / 未命中判定前：清掉动作根位移残留（动作 HKX 已清零，双保险）
            q[0] = 0.0f;
            q[1] = 0.0f;
            return;
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            End("玩家不存在");
            return;
        }
        const auto pos = player->GetPosition();
        const float dx = target.x - pos.x;
        const float dy = target.y - pos.y;
        const float dist = std::sqrt(dx * dx + dy * dy);
        if (dist <= arrive) {
            End("到达目标");
            return;
        }

        const float remaining = (std::max)(endAt - t, 0.02f);
        const float speed = (std::min)(speedMax, dist / remaining);
        if (speed < 1.0f) {
            End("速度过低");
            return;
        }
        const float ux = dx / dist, uy = dy / dist;
        q[0] = ux * speed / kUnitsPerHavok;
        q[1] = uy * speed / kUnitsPerHavok;

        if (Settings::hookLog && std::chrono::duration<float>(now - lastLog).count() >= 0.25f) {
            std::lock_guard l(g_lock);
            if (g_state.active && g_state.serial == serial) {
                g_state.lastLog = now;
            }
            logger::info("[拉拽 #{}] {:.2f} s：距目标 {:.0f}，写入 {:.0f} 单位/s（引擎竖直 {:.0f}）", serial, t, dist, speed,
                q[2] * kUnitsPerHavok);
        }
    }

    namespace
    {
        class GraphSink : public RE::BSTEventSink<RE::BSAnimationGraphEvent>
        {
        public:
            static GraphSink* Get()
            {
                static GraphSink s;
                return &s;
            }

            RE::BSEventNotifyControl ProcessEvent(const RE::BSAnimationGraphEvent* a_event,
                RE::BSTEventSource<RE::BSAnimationGraphEvent>*) override
            {
                if (!a_event || !a_event->tag.c_str() || !g_active.load(std::memory_order_relaxed)) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                auto* player = RE::PlayerCharacter::GetSingleton();
                if (!player || a_event->holder != player) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                const std::string_view tag = a_event->tag.c_str();
                if (tag == "NWS_HookPullStart"sv) {
                    return RE::BSEventNotifyControl::kContinue;   // 剪辑开始
                }
                for (const auto& e : Settings::pullEndEvents) {
                    if (tag == e) {
                        End(e.c_str());
                        break;
                    }
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };

        void ProxyHook(RE::bhkCharacterController* a_this, const RE::hkVector4& a_vel)
        {
            RE::hkVector4 v;
            v.quad = a_vel.quad;
            Apply(a_this, v);
            g_origProxy(a_this, v);
        }

        void RigidHook(RE::bhkCharacterController* a_this, const RE::hkVector4& a_vel)
        {
            RE::hkVector4 v;
            v.quad = a_vel.quad;
            Apply(a_this, v);
            g_origRigid(a_this, v);
        }

        // 兜底：地面状态算完本步速度后再写一次（同 Carry 挂空中 / 起跳状态的位置）。
        // 若 SetLinearVelocityImpl 被别的系统随后覆盖，这一写能保证本步仍按拉拽速度移动。
        void GroundHook(RE::bhkCharacterState* a_this, RE::bhkCharacterController* a_cc)
        {
            g_origGround(a_this, a_cc);
            if (!g_active.load(std::memory_order_relaxed)) {
                return;
            }
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player || player->GetCharController() != a_cc) {
                return;
            }
            RE::hkVector4 v;
            v.quad = a_cc->outVelocity.quad;
            Apply(a_cc, v);
            a_cc->outVelocity.quad = v.quad;
        }
    }

    void Install()
    {
        if (!Settings::pullEnabled) {
            logger::info("[拉拽] 未启用（[Hook] bPull=0）");
            return;
        }
        // 同 Knockback-SKSE：bhkCharProxyController 的 bhkCharacterController 是第二个 vtable；
        // bhkCharRigidBodyController（玩家）的 bhkCharacterController 是第一个。
        REL::Relocation<std::uintptr_t> proxyVtbl{ RE::VTABLE_bhkCharProxyController[1] };
        REL::Relocation<std::uintptr_t> rigidVtbl{ RE::VTABLE_bhkCharRigidBodyController[0] };
        g_origProxy = reinterpret_cast<SetLinearVelocityFn>(proxyVtbl.write_vfunc(kSetLinearVelocitySlot, ProxyHook));
        g_origRigid = reinterpret_cast<SetLinearVelocityFn>(rigidVtbl.write_vfunc(kSetLinearVelocitySlot, RigidHook));
        REL::Relocation<std::uintptr_t> groundVtbl{ RE::VTABLE_bhkCharacterStateOnGround[0] };
        g_origGround = reinterpret_cast<SimulateFn>(groundVtbl.write_vfunc(0x8, GroundHook));
        logger::info("[拉拽] 已挂接 SetLinearVelocityImpl（proxy / rigidbody，槽 {:X}）与地面状态物理模拟（槽 8）", kSetLinearVelocitySlot);
    }

    void OnGameLoaded()
    {
        End("读档");
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            player->AddAnimationGraphEventSink(GraphSink::Get());
        }
    }
}
