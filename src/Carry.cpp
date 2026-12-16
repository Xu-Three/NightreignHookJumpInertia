#include "Blast.h"
#include "Carry.h"
#include "CastSwitch.h"
#include "Settings.h"

namespace Carry
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        constexpr float kHavokToUnits = 69.99125f;

        RE::EffectSetting* g_airMark = nullptr;

        struct State
        {
            std::atomic<bool> active{ false };
            std::mutex        lock;
            float             vx = 0.0f, vy = 0.0f, maxUp = 0.0f;   // Havok m/s
            Clock::time_point start{};
            int               logged = 0;
            std::uint32_t     serial = 0;
        };
        State g_state;
        // 动作事件可能与物理步并发。冲量与钩爪跳共享诊断序号，不共享运动状态。
        std::atomic<std::uint32_t> g_sequence{};

        float Seconds(Clock::time_point a_from) { return std::chrono::duration<float>(Clock::now() - a_from).count(); }

        void Get(const RE::hkVector4& a_v, float (&a_out)[4]) { _mm_storeu_ps(a_out, a_v.quad); }

        void EndLocked(const char* a_why)
        {
            if (g_state.active.exchange(false) && Settings::debugLog) {
                logger::info("#{} 结束：{}（出招后 {:.2f} s）", g_state.serial, a_why, Seconds(g_state.start));
            }
        }

        void End(const char* reason)
        {
            if (!g_state.active.load(std::memory_order_relaxed)) return;
            std::lock_guard l(g_state.lock);
            EndLocked(reason);
        }

        void Begin(RE::PlayerCharacter* a_player)
        {
            auto* cc = a_player ? a_player->GetCharController() : nullptr;
            auto* effects = a_player ? a_player->AsMagicTarget() : nullptr;
            if (!cc || !effects || !g_airMark || !effects->HasMagicEffect(g_airMark)) {
                return;
            }
            RE::hkVector4 v;
            cc->GetLinearVelocityImpl(v);
            float f[4];
            Get(v, f);
            const float h = std::sqrt(f[0] * f[0] + f[1] * f[1]) * kHavokToUnits;
            std::lock_guard l(g_state.lock);
            const auto serial = ++g_sequence;
            if (h < Settings::minSpeed) {
                if (Settings::debugLog) {
                    logger::info("#{} 出招时水平速度 {:.0f} < {:.0f}，不处理", serial, h, Settings::minSpeed);
                }
                return;
            }
            g_state.serial = serial;
            g_state.vx = f[0];
            g_state.vy = f[1];
            g_state.maxUp = (std::max)(f[2], 0.0f);
            g_state.start = Clock::now();
            g_state.logged = 0;
            g_state.active = true;
            if (Settings::debugLog) {
                logger::info("#{} 出招：水平 {:.0f} 单位/s，竖直 {:.0f}，空中状态 {}", g_state.serial, h, f[2] * kHavokToUnits,
                    static_cast<int>(cc->context.currentState));
            }
        }

        // 原版空中状态算完本步速度之后调用（物理线程）
        void Apply(RE::bhkCharacterController* a_cc)
        {
            // 调用者已经核对玩家控制器。状态读取、速度写回与本次结束判定不能跨发。
            if (!a_cc || !g_state.active.load(std::memory_order_relaxed)) return;
            std::lock_guard l(g_state.lock);
            if (!g_state.active) return;
            const float vx = g_state.vx, vy = g_state.vy, maxUp = g_state.maxUp;
            const float t = Seconds(g_state.start);
            if (t >= Settings::carryTime) {
                EndLocked("交接完成");
                return;
            }
            float w = 0.0f;
            if (t > Settings::holdTime) {
                const float u = (t - Settings::holdTime) / (Settings::carryTime - Settings::holdTime);
                w = u * u * (3.0f - 2.0f * u);
            }
            float o[4];
            Get(a_cc->outVelocity, o);
            const float ox = o[0], oy = o[1];
            o[0] = vx * (1.0f - w) + ox * w;
            o[1] = vy * (1.0f - w) + oy * w;
            if (Settings::clampRise && o[2] > maxUp) {
                o[2] = maxUp;
            }
            a_cc->outVelocity.quad = _mm_setr_ps(o[0], o[1], o[2], o[3]);
            static constexpr float kMarks[] = { 0.1f, 0.3f, 0.6f };
            const int logged = g_state.logged;
            if (Settings::debugLog && logged < 3 && t >= kMarks[logged]) {
                ++g_state.logged;
                logger::info("#{} {:.2f} s：原版水平 {:.0f} → 写入 {:.0f} 单位/s（混合 {:.2f}），竖直 {:.0f}", g_state.serial, t,
                    std::sqrt(ox * ox + oy * oy) * kHavokToUnits, std::sqrt(o[0] * o[0] + o[1] * o[1]) * kHavokToUnits, w,
                    o[2] * kHavokToUnits);
            }
        }

        template <int N>
        struct SimulateHook
        {
            static void thunk(RE::bhkCharacterState* a_this, RE::bhkCharacterController* a_cc)
            {
                func(a_this, a_cc);
                auto* player = RE::PlayerCharacter::GetSingleton();
                if (!a_cc || !player || player->GetCharController() != a_cc) {
                    return;
                }
                if (Blast::Apply(a_cc)) {   // 0.2.0：空中打桩爆炸冲量优先，期间不做钩爪跳惯性
                    End("空中打桩爆炸接管");
                    return;
                }
                Apply(a_cc);
            }
            static inline REL::Relocation<decltype(thunk)> func;
        };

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
                if (!a_event || !Settings::enabled) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                auto* player = RE::PlayerCharacter::GetSingleton();
                if (!player || a_event->holder != player) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                const std::string_view tag = a_event->tag.c_str() ? a_event->tag.c_str() : "";
                if (!Settings::blastEvent.empty() && tag == Settings::blastEvent) {
                    CastSwitch::ConfirmAirBlast();
                    if (Settings::pileBlast) Blast::Begin(player, ++g_sequence, 0.0f);   // 0.2.1：剪辑 0.667 s 的 NWS_PileBlast（爆炸上冲开始）
                } else if (tag == "PIE"sv && Settings::pileBlast) {
                    const std::string_view pay = a_event->payload.c_str() ? a_event->payload.c_str() : "";
                    if (pay == Settings::blastPayload && !Blast::Active()) {   // 0.2.0 的触发方式（实测收不到），保留作兜底
                        Blast::Begin(player, ++g_sequence, Settings::blastLead);
                    }
                } else if (tag == "BfcoJumpStop"sv && !Blast::Active()) {
                    Begin(player);
                } else if (Blast::Active() && (tag == "JumpLand"sv || tag == "JumpLandDirectional"sv)) {
                    Blast::End(a_event->tag.c_str());
                }
                if (tag != "PIE"sv && tag != "BfcoJumpStop"sv && tag != Settings::blastEvent && g_state.active) {
                    for (const auto& e : Settings::endEvents) {
                        if (tag == e) {
                            End(e.c_str());
                            break;
                        }
                    }
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };
    }

    void Install()
    {
        REL::Relocation<std::uintptr_t> inAir{ RE::VTABLE_bhkCharacterStateInAir[0] };
        SimulateHook<0>::func = inAir.write_vfunc(0x8, SimulateHook<0>::thunk);
        REL::Relocation<std::uintptr_t> jumping{ RE::VTABLE_bhkCharacterStateJumping[0] };
        SimulateHook<1>::func = jumping.write_vfunc(0x8, SimulateHook<1>::thunk);
        logger::info("已挂接空中 / 起跳状态的物理模拟");
    }

    void OnDataLoaded()
    {
        auto* dh = RE::TESDataHandler::GetSingleton();
        g_airMark = dh ? dh->LookupForm<RE::EffectSetting>(Settings::airMarkID, Settings::plugin) : nullptr;
        if (g_airMark) {
            logger::info("钩爪跳空中标记：{} {:X} → {:08X}", Settings::plugin, Settings::airMarkID, g_airMark->GetFormID());
        } else {
            logger::warn("找不到钩爪跳空中标记 {} {:X}（未启用追踪者技艺？），本插件不工作", Settings::plugin, Settings::airMarkID);
        }
    }

    void Cancel(const char* a_why)
    {
        End(a_why);
    }

    void OnGameLoaded()
    {
        End("读档");
        Blast::End("读档");
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            player->AddAnimationGraphEventSink(GraphSink::Get());
            logger::info("已给玩家挂接动画事件监听");
        }
    }
}
