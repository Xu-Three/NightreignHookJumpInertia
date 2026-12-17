#include "HookAim.h"
#include "PileContact.h"
#include "HookCast.h"
#include "HookRange.h"
#include "HookControls.h"
#include "HookTarget.h"
#include "HookTrajectory.h"
#include "HookPuppet.h"
#include "HookContact.h"
#include "HookDrag.h"
#include "HookAttackGuard.h"
#include "HookFacing.h"
#include "HookPull.h"
#include "Settings.h"

#include <utility>

namespace HookAim
{
    namespace
    {
        RE::EffectSetting* g_marker = nullptr;
        std::mutex         g_lock;
        Cast               g_cast;
        Clock::time_point  g_sightUntil{};
        Shot               g_sight;  // 只有坐标与时刻，不跨帧持有场景节点
        HookTarget::State  g_target;  // 主线程写入和消费，按序号交接
        RE::SpellItem*          g_dragSpell = nullptr;   // EldenSkyrim.esp:00B907 RimImpact_Drag
        RE::SpellItem*          g_breakAttackSpell = nullptr; // 000D71（Self，给玩家）
        RE::SpellItem*          g_blockBrokenSpell = nullptr; // 00B910（Touch，给目标）
        RE::SpellItem*          g_artJumpSpell = nullptr;     // B70 派生钩爪跳专用机械特效
        RE::SpellItem*          g_artOffSpell = nullptr;      // B3E 收起机械特效（驱散常规）
        RE::SpellItem* g_retract{};
        std::uint32_t g_sounded{};
        Shot               g_published;                  // Tick 算好的轨迹，HookPuppet 取用
        std::atomic<bool>  g_dragCancel{ false };         // OnCast（事件线程）通知取消上一发牵引


        // 去程回执到达后才允许破防。
        struct BreakState
        {
            std::uint32_t serial = 0;
            float at = 0.0f;                 // 相对剪辑开始的时间 = launch + tEnd + 0.02
            RE::NiPointer<RE::Actor> target;
        };
        BreakState g_break;
        struct AutoJump
        {
            std::uint32_t serial{};
            float arrival{};
            bool locked{};
        };
        AutoJump g_autoJump;  // 只由主循环读写，重播、读档、中断均不得触发迟到的派生。

        void ResolveTarget(std::uint32_t serial)
        {
            Clock::time_point cast;
            {
                std::lock_guard l(g_lock);
                if (!g_cast.Pending(serial)) return;
                cast = g_cast.shot.cast;
            }
            // 这些调用可能同步触发新事件，不能持有施放锁。
            HookControls::ClearWindow();
            HookContact::PrepareNext(serial);
            auto target = HookTarget::Resolve(serial, cast);
            if (!IsPending(serial)) return;
            g_target = std::move(target);
            HookFacing::Acquire(serial);
        }

        std::uint32_t OnCast(Clock::time_point eventTime)
        {
            std::lock_guard l(g_lock);
            const auto serial = g_cast.Begin(eventTime, Settings::pullLaunch, Settings::pullRelease, Settings::pullBack);
            g_cast.shot.sight = g_sight.sight && eventTime < g_sightUntil;
            g_sight.serial = g_cast.shot.sight ? serial : 0;
            g_sightUntil = {};
            g_published = {};
            g_dragCancel = true;
            HookPull::OnCast();
            return serial;
        }

        class ApplySink : public RE::BSTEventSink<RE::TESMagicEffectApplyEvent>
        {
        public:
            static ApplySink* Get()
            {
                static ApplySink s;
                return &s;
            }

            RE::BSEventNotifyControl ProcessEvent(const RE::TESMagicEffectApplyEvent* a_event,
                RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override
            {
                if (!a_event || !g_marker || a_event->magicEffect != g_marker->GetFormID()) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                auto* player = RE::PlayerCharacter::GetSingleton();
                if (!player || a_event->target.get() != player) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                // 编号与施放时间在同一次加锁内取得。后来的施放不能替换排队任务的身份。
                const auto serial = OnCast(Clock::now());
                if (auto* tasks = SKSE::GetTaskInterface()) {
                    tasks->AddTask([serial]() { ResolveTarget(serial); });
                }
                return RE::BSEventNotifyControl::kContinue;
            }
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
                if (!a_event || !a_event->tag.c_str()) return RE::BSEventNotifyControl::kContinue;
                auto* player = RE::PlayerCharacter::GetSingleton();
                if (!player || a_event->holder != player) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                const std::string_view tag = a_event->tag.c_str();
                if (tag != Settings::pullStartEvent) {
                    HookControls::Event(tag);
                    HookAttackGuard::OnGraphEvent(tag);
                    HookContact::Event(tag);
                    PileContact::Event(tag);
                    HookFacing::OnGraphEvent(tag);
                    HookPull::OnGraphEvent(tag);
                    return RE::BSEventNotifyControl::kContinue;
                }
                std::lock_guard l(g_lock);
                if (g_cast.yielded) return RE::BSEventNotifyControl::kContinue;
                const auto now = Clock::now();
                const float since = std::chrono::duration<float>(now - g_cast.shot.cast).count();
                if (g_cast.shot.serial && !g_cast.shot.started && since < 1.5f) {
                    g_cast.shot.started = true;
                    g_cast.shot.start = now;
                    HookContact::Begin(g_cast.shot.serial);
                    if (Settings::hookLog) {
                        logger::info("[钩爪 #{}] 剪辑开始（施放后 {:.3f} s，[施放诊断] 此刻物理离地 {}）",
                            g_cast.shot.serial, since, HookPull::IsInAir() ? "是" : "否");
                    }
                } else if (g_cast.shot.serial && g_cast.shot.fallback && since < 1.5f) {
                    // 兜底之后真实事件才到。出膛回调还没触发就按真实时刻重新对齐（出膛 / 转向 / 拉拽 / 木偶都随之后移）；
                    //   已出膛则只记一行，不再挪时间轴（避免已发布的轨迹与拉拽时刻前后不一）。
                    g_cast.shot.fallback = false;
                    if (!g_cast.shot.fired) {
                        g_cast.shot.start = now;
                        HookContact::Begin(g_cast.shot.serial);
                    }
                    if (Settings::hookLog) {
                        logger::info("[钩爪 #{}] 剪辑开始晚于兜底（施放后 {:.3f} s）：{}", g_cast.shot.serial, since,
                            g_cast.shot.fired ? "已出膛，时间轴不再调整" : "已按真实时刻重新对齐");
                    }
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };
    }

    void OnDataLoaded()
    {
        auto* dh = RE::TESDataHandler::GetSingleton();
        g_marker = dh ? dh->LookupForm<RE::EffectSetting>(Settings::markerID, Settings::plugin) : nullptr;
        logger::info("[钩爪] 动作标记 {:08X}", g_marker ? g_marker->GetFormID() : 0);
        HookTarget::OnDataLoaded(dh);
        g_retract = dh->LookupForm<RE::SpellItem>(0xB6D, Settings::plugin);
        HookControls::Install(dh);
        g_dragSpell = dh ? dh->LookupForm<RE::SpellItem>(Settings::dragSpell, "EldenSkyrim.esp") : nullptr;
        g_breakAttackSpell = dh ? dh->LookupForm<RE::SpellItem>(Settings::breakAttackSpell, "EldenSkyrim.esp") : nullptr;
        g_blockBrokenSpell = dh ? dh->LookupForm<RE::SpellItem>(Settings::blockBrokenSpell, "EldenSkyrim.esp") : nullptr;
        g_artJumpSpell = dh ? dh->LookupForm<RE::SpellItem>(Settings::artJumpSpell, Settings::plugin) : nullptr;
        g_artOffSpell = dh ? dh->LookupForm<RE::SpellItem>(Settings::artOffSpell, Settings::plugin) : nullptr;
        logger::info("[钩爪] 牵引硬直 {}，破防 {}/{}", g_dragSpell ? "OK" : "无",
            g_breakAttackSpell ? "OK" : "无", g_blockBrokenSpell ? "OK" : "无");
        if (!g_marker) {
            logger::warn("[钩爪] 找不到动作标记（未启用追踪者技艺？），钩爪模块不工作");
            return;
        }
        if (auto* holder = RE::ScriptEventSourceHolder::GetSingleton()) {
            holder->AddEventSink<RE::TESMagicEffectApplyEvent>(ApplySink::Get());
        }
    }

    bool IsPending(std::uint32_t serial)
    {
        std::lock_guard l(g_lock);
        return g_cast.Pending(serial);
    }

    void Reset()
    {
        {
            std::lock_guard l(g_lock);
            g_cast.Reset();
            g_sight = {};
            g_sightUntil = {};
            g_published = {};
            g_dragCancel = false;
        }
        g_target = {};
        HookControls::Reset();
        HookAttackGuard::Reset();
        HookContact::Reset();
        HookDrag::Reset();
        g_autoJump = {};
        g_break = BreakState{};    // 只由主循环 Tick 访问：待命中的破防立即作废
    }

    void OnGameLoaded()
    {
        Reset();
        HookControls::Listen();
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            player->AddAnimationGraphEventSink(GraphSink::Get());
        }
    }

    namespace
    {
        // 第 1 次判定：钩爪到达锚点时只施放破防，不造成伤害。
        //   000D71 AttackBlockBroken 是 Self 投送（给玩家「本次攻击无视格挡」），
        //   00B910 RimImpact_BlockBroken 是 Touch（让目标格挡失效 2 s）。
        void TickBreak()
        {
            if (!g_break.serial) {
                return;
            }
            Shot s;
            if (!Get(s) || s.serial != g_break.serial) {
                g_break = BreakState{};   // 新一发接管，旧的待命中作废
                return;
            }
            const float t = std::chrono::duration<float>(Clock::now() - s.start).count();
            if (t < g_break.at) {
                return;
            }
            if (!HookContact::Confirmed(g_break.serial)) {
                if (t > g_break.at + 0.22f) g_break = {};
                return;
            }
            // 先取走本发，所有返回路径都在本次调用结束时释放目标。
            auto pending = std::exchange(g_break, BreakState{});
            if (!HookContact::Active(pending.serial)) return;
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* target = pending.target.get();
            if (!player || !target || target->IsDead(true)) {
                return;
            }
            if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
                if (g_breakAttackSpell) {
                    caster->CastSpellImmediate(g_breakAttackSpell, false, player, 1.0f, false, 0.0f, player);
                }
                if (g_blockBrokenSpell) {
                    caster->CastSpellImmediate(g_blockBrokenSpell, false, target, 1.0f, false, 0.0f, player);
                }
            }
            if (Settings::hookLog) {
                logger::info("[钩爪 #{}] 命中破防：无视格挡 → 玩家，格挡失效 → 目标（无伤害判定）", pending.serial);
            }
        }

        void TickAutoJump()
        {
            if (!g_autoJump.serial) return;
            Shot s;
            if (!Get(s) || s.serial != g_autoJump.serial || !HookContact::Active(s.serial)) {
                g_autoJump = {};
                return;
            }
            const float t = std::chrono::duration<float>(Clock::now() - s.start).count();
            const float after = t - g_autoJump.arrival;
            if (after < 0.f || (after < 0.18f && !HookContact::OutboundFinished(s.serial))) return;
            if (g_autoJump.locked && !HookContact::Confirmed(s.serial)) {
                if (after > .24f) g_autoJump = {};
                return;
            }
            g_autoJump = {};
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player || player->IsDead(true) || after > .35f) return;
            player->NotifyAnimationGraph(RE::BSFixedString("NWS_HookAirJumpGo"));
            // 派生帧施放提前时刻机械序列（B70 → ARTO B88/B89，mBegin 从这一帧起播），
            //   并把 Shot::release/back 按同一基准（相对 s.start）设为 t + JUMP_RELEASE/JUMP_BACK，
            //   让 HookPuppet 的 Hermite 收回与机械 NIF 的收纳段同步；4.12.1 的反向拉扯即因两者不同步。
            // 常规机械特效（B14 → ARTO B80/B81）其实在令牌通过校验后已施放，它的 mBegin
            //   在 1.18~1.40 还会播一次收纳（实机「两次回收」）。故派生帧先施放 B3E（Dispel with
            //   Keywords = kw_art）驱散 B09/B0A，再施放 B70；顺序不能反（新特效也带 kw_art）。
            if (Settings::jumpDeriveArt && g_artJumpSpell) {
                if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
                    if (g_artOffSpell) {
                        caster->CastSpellImmediate(g_artOffSpell, false, player, 1.0f, false, 0.0f, player);
                    }
                    caster->CastSpellImmediate(g_artJumpSpell, false, player, 1.0f, false, 0.0f, player);
                }
                std::lock_guard l(g_lock);
                if (g_cast.Current(s.serial)) {
                    g_cast.shot.jumpVisual = true;
                    g_cast.shot.release = t + Settings::jumpArtRelease;
                    g_cast.shot.back = t + Settings::jumpArtBack;
                }
            }
            if (Settings::hookLog) {
                logger::info("[钩爪 #{}] 空中命中实体：自动派生钩爪跳（NWS_HookAirJumpGo）{}", s.serial,
                    Settings::jumpDeriveArt ? "，驱散常规机械特效 + 专用序列与提前松钩同帧" : "");
            }
        }

        RE::NiPoint3 Origin(RE::PlayerCharacter* player, std::uint32_t serial)
        {
            RE::NiPoint3 origin;
            if (HookPuppet::ReadLaunchPoint(player, serial, origin)) return origin;
            const auto p = player->GetPosition();
            const float yaw = player->GetAngleZ();
            const float sn = std::sin(yaw), cs = std::cos(yaw);
            return { p.x + cs * Settings::mouthRight + sn * Settings::mouthAhead,
                p.y - sn * Settings::mouthRight + cs * Settings::mouthAhead, p.z + Settings::mouthUp };
        }
        bool Plan(RE::PlayerCharacter* player, const HookTarget::State& ts, Shot& traj)
        {
            const auto origin = Origin(player, traj.serial);
            const bool locked = ts.target && (ts.pull || Settings::heavySnap || ts.airborne);
            RE::NiPoint3 anchor{};
            if (locked) {
                anchor = ts.target->GetPosition();
                anchor.z += HookDrag::Height(ts.target.get());
            }
            HookTrajectory::Trace(player, origin, traj, ts.airborne, locked ? &anchor : nullptr);
            traj.ground = !ts.airborne;
            traj.freeGround = traj.ground && !locked;
            return locked;
        }

        void Retract(const Shot& s, float time)
        {
            if (!s.ground || g_sounded == s.serial || time < s.release) return;
            g_sounded = s.serial;
            if (!g_retract || time > s.back || !HookContact::Active(s.serial)) return;
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* caster = player ? player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant) : nullptr;
            if (caster) caster->CastSpellImmediate(g_retract, false, player, 1.f, false, 0.f, player);
            if (Settings::hookLog) logger::info("[收钩 #{}] 回收音 {:.3f} s", s.serial, time);
        }
    }

    void SightNext(Shot preview)
    {
        if (Settings::castTiming && preview.freeGround) {
            logger::info("[预瞄] 松手{} 世界 {:.0f},{:.0f},{:.0f}", preview.hit ? "蓝" : "红",
                         preview.anchor.x, preview.anchor.y, preview.anchor.z);
        }
        std::lock_guard lock(g_lock);
        g_sight = std::move(preview);
        g_sightUntil = Clock::now() + std::chrono::milliseconds(200);
    }

    Shot Preview(RE::PlayerCharacter* player)
    {
        Shot s{};
        s.sight = true;
        Plan(player, HookTarget::Select(player, {}), s);
        return s;
    }

    void Tick()
    {
        if (g_dragCancel.exchange(false)) {
            HookDrag::Reset();
            if (g_target.serial && !IsPending(g_target.serial)) g_target = {};
        }
        HookDrag::Tick();
        TickBreak();
        TickAutoJump();
        Shot s;
        if (!Get(s)) {
            return;
        }
        const float t = std::chrono::duration<float>(Clock::now() - s.start).count();
        if (s.fired) return Retract(s, t);
        if (t < s.launch) return;
        {
            std::lock_guard l(g_lock);
            if (!g_cast.Pending(s.serial) || g_cast.shot.start != s.start) return;
            if (!HookContact::AlignLaunch(s.serial, t, s.launch)) return;
            g_cast.shot.launch = s.launch;
            g_cast.shot.fired = true;
            if (g_sight.serial == s.serial && g_sight.freeGround) {
                s.freeGround = true;
                s.hit = g_sight.hit;
                s.path = std::move(g_sight.path);
                g_sight = {};
            }
        }
        auto ts = std::exchange(g_target, HookTarget::State{});
        if (ts.serial != s.serial) ts = {};
        if (HookContact::Interrupted(s.serial)) return;
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return;
        }
        HookTarget::CheckToken(player, s.serial, ts.cooldownAtCast);

        auto& traj = s;
        const auto serial = s.serial;
        const bool groundBranch = !ts.airborne && !s.fallback;
        const bool locked = Plan(player, ts, traj);
        const auto anchor = traj.anchor;
        if (traj.ground) {
            const auto delta = anchor - player->GetPosition();
            const float distance = std::sqrt(delta.x * delta.x + delta.y * delta.y);
            const auto schedule = HookRange::Schedule(ts.pull, traj.hit, distance, Settings::range,
                traj.launch + traj.tEnd, s.release, s.back);
            traj.release = schedule.release;
            traj.back = schedule.back;
            if (Settings::hookLog) logger::info("[收钩 #{}] {} 松钩 {:.3f} s，收纳 {:.3f} s",
                s.serial, ts.pull ? "拉敌" : locked ? "锁定自拉" : "自由", traj.release, traj.back);
        }
        {
            std::lock_guard l(g_lock);
            if (!g_cast.Current(s.serial)) return;
        }
        if (locked && Settings::hookLog) {
            logger::info("[钩爪 #{}] 锁定目标钩点：飞行 {:.3f} s，{}，钩点 ({:.0f}, {:.0f}, {:.0f})",
                s.serial, traj.tEnd, ts.pull ? "拉目标" : (ts.airborne ? "空中自拉" : "自拉"), anchor.x, anchor.y, anchor.z);
        }
        if (Settings::aimTurn) {
            const auto p = player->GetPosition();
            const float fx = traj.anchor.x - p.x, fy = traj.anchor.y - p.y;
            if (fx * fx + fy * fy > 100.0f) {
                HookFacing::FaceYaw(std::atan2(fx, fy));
            }
        }
        // 只在出膛时预约。等去程物理步已确认、仍是同一发再交接，避免提前替换正在飞的爪头。
        if (Settings::airJumpDerive && ts.airborne && traj.hit && !ts.pull) {
            g_autoJump = { s.serial, traj.launch + traj.tEnd, locked };
        }
        // 直接钩角色要等本发的命中回执。按场景射线驱动的自拉仍看真实的场景碰撞，不要求角色回执。
        if (locked) {
            HookDrag::Schedule(traj, ts.target.get(), g_dragSpell, ts.pull, ts.airborne);
        } else if (!ts.pull && !s.fallback) {
            HookPull::Begin(player, traj, ts.airborne);
        }
        // 破防自身不造成伤害。目标已闪开时不得远程施加破防。
        if (Settings::breakOnHit && locked) {
            g_break = { s.serial, traj.launch + traj.tEnd + 0.02f, ts.target };
        }
        {
            std::lock_guard l(g_lock);
            if (!g_cast.Current(s.serial)) return;
            auto& shot = g_cast.shot;
            shot.freeGround = traj.freeGround;
            shot.ground = traj.ground;
            shot.hit = traj.hit;
            shot.release = traj.release;
            shot.back = traj.back;
            g_published = std::move(traj);
        }
        if (groundBranch) HookControls::Ground(serial, locked, ts.pull);
    }

    bool GetTrajectory(std::uint32_t a_serial, Shot& a_out)
    {
        std::lock_guard l(g_lock);
        if (!g_cast.Current(a_serial) || g_published.serial != a_serial) {
            return false;
        }
        a_out = g_published;
        return true;
    }

    bool GetDragAnchor(std::uint32_t a_serial, RE::NiPoint3& a_out)
    {
        return HookDrag::Anchor(a_serial, a_out);
    }

    void YieldToPile()
    {
        // 分发结束事件可能回到动画监听器。不能持有瞄准锁，也不能提前清掉本发的序号。
        HookControls::ClearWindow();
        HookContact::CloseSweep();
        g_target = {};
        g_break = {};
        g_autoJump = {};
        std::lock_guard l(g_lock);
        g_cast.yielded = true;
        g_dragCancel = true;
        HookContact::Reset();
    }

    std::uint32_t CurrentSerial()
    {
        std::lock_guard l(g_lock);
        return g_cast.yielded ? 0 : g_cast.shot.serial;
    }

    bool Get(Shot& a_out)
    {
        std::lock_guard l(g_lock);
        if (!g_cast.shot.serial || g_cast.yielded) {
            return false;
        }
        if (!g_cast.shot.started) {
            const float since = std::chrono::duration<float>(Clock::now() - g_cast.shot.cast).count();
            if (since < Settings::startFallback) {
                return false;
            }
            g_cast.shot.started = true;
            g_cast.shot.fallback = true;
            g_cast.shot.start = g_cast.shot.cast + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(Settings::startFallback));
            if (Settings::hookLog) {
                logger::warn("[钩爪 #{}] 没收到剪辑开始事件，按施放后 {:.2f} s 对齐（[施放诊断] 此刻物理离地 {}，本发无钩爪动作开播）",
                    g_cast.shot.serial, Settings::startFallback, HookPull::IsInAir() ? "是" : "否");
            }
        }
        a_out = g_cast.shot;
        return true;
    }
}
