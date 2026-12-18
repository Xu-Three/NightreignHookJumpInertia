#include "HookTarget.h"
#include "HookAttackGuard.h"
#include "HookDrag.h"
#include "HookPuppet.h"
#include "HookTrajectory.h"
#include "HookPull.h"
#include "Settings.h"
#include "TrueDirectionalMovementAPI.h"

namespace HookTarget
{
    namespace
    {
        TDM_API::IVTDM2*        g_tdm = nullptr;
        RE::SpellItem*          g_markSpell = nullptr;   // 本插件：拉目标动作标记
        RE::SpellItem*          g_lockMarkSpell = nullptr;   // 锁定但不拉拽自拉标记
        RE::SpellItem*          g_airCastSpell = nullptr;     // 本插件 B56 空中施放标记
        RE::EffectSetting*      g_airCastMark = nullptr;      // B55（地面分支驱散上一发残留）
        RE::EffectSetting*      g_cooldown1 = nullptr;        // B58 共享冷却，B59 免费追加机会
        RE::EffectSetting*      g_cooldown2 = nullptr;
        bool                    g_tokenWarned = false;        // 旧令牌绕过冷却只警告一次（主循环访问）

        RE::NiPoint3 Estimate(RE::PlayerCharacter* player)
        {
            const auto p = player->GetPosition();
            const float yaw = player->GetAngleZ();
            const float sn = std::sin(yaw), cs = std::cos(yaw);
            return { p.x + cs * Settings::mouthRight + sn * Settings::mouthAhead,
                p.y - sn * Settings::mouthRight + cs * Settings::mouthAhead, p.z + Settings::mouthUp };
        }

        // 发停止事件之前，先清理上次空中施放残留的 B55，避免本发跳过地面起手。
        void GroundStart(RE::PlayerCharacter* a_player, std::uint32_t a_serial)
        {
            int dispelled = 0;
            if (g_airCastMark) {
                if (auto* mt = a_player->AsMagicTarget()) {
                    std::vector<RE::ActiveEffect*> stale;
                    if (auto* list = mt->GetActiveEffectList()) {
                        for (auto* ae : *list) {
                            if (ae && ae->GetBaseObject() == g_airCastMark) {
                                stale.push_back(ae);
                            }
                        }
                    }
                    for (auto* ae : stale) {   // 先收集再驱散：驱散会改动效果列表
                        ae->Dispel(true);
                        ++dispelled;
                    }
                }
            }
            for (const auto& e : Settings::startStopEvents) {
                if (!HookAim::IsPending(a_serial)) return;
                a_player->NotifyAnimationGraph(RE::BSFixedString(e.c_str()));
            }
            if (Settings::hookLog) {
                logger::info("[钩爪 #{}] 地面起手：停止事件 {} 个已同帧发出{}", a_serial, Settings::startStopEvents.size(),
                    dispelled ? "，驱散上一发空中标记残留" : "");
            }
        }
    }

    void OnDataLoaded(RE::TESDataHandler* dh)
    {
        g_tdm = reinterpret_cast<TDM_API::IVTDM2*>(TDM_API::RequestPluginAPI(TDM_API::InterfaceVersion::V2));
        g_markSpell = dh ? dh->LookupForm<RE::SpellItem>(Settings::pullMarkSpell, Settings::plugin) : nullptr;
        g_lockMarkSpell = dh ? dh->LookupForm<RE::SpellItem>(Settings::lockMarkSpell, Settings::plugin) : nullptr;
        g_airCastSpell = dh ? dh->LookupForm<RE::SpellItem>(Settings::airCastSpell, Settings::plugin) : nullptr;
        g_airCastMark = dh ? dh->LookupForm<RE::EffectSetting>(Settings::airCastMarkID, Settings::plugin) : nullptr;
        g_cooldown1 = dh ? dh->LookupForm<RE::EffectSetting>(Settings::cooldown1ID, Settings::plugin) : nullptr;
        g_cooldown2 = dh ? dh->LookupForm<RE::EffectSetting>(Settings::cooldown2ID, Settings::plugin) : nullptr;
        logger::info("[钩爪] 空中标记效果 {}，共享冷却 {}，追加标记 {}", g_airCastMark ? "OK" : "无",
            g_cooldown1 ? "OK" : "无", g_cooldown2 ? "OK" : "无");
        logger::info("[钩爪] TDM {}，拉目标标记 {}，锁定自拉标记 {}，空中标记 {}",
            g_tdm ? "OK" : "无", g_markSpell ? "OK" : "无",
            g_lockMarkSpell ? "OK" : "无", g_airCastSpell ? "OK" : "无");
    }

    // 预览只读取锁定、质量、格挡和视线。序号为零时不写标记、停招或记录每帧日志。
    State Select(RE::PlayerCharacter* player, State st)
    {
        const auto a_serial = st.serial;
        auto skip = [&](const char* reason) {
            if (a_serial && Settings::hookLog) logger::info("[钩爪 #{}] 目标解析跳过：{}", a_serial, reason);
            return st;
        };
        if (!Settings::targetPull) return skip("bTargetPull=0");
        if (!g_tdm) return skip("TDM 接口不可用");
        if (!g_tdm->GetTargetLockState()) return skip("未锁定目标");
        auto ptr = g_tdm->GetCurrentTarget().get();
        RE::Actor* target = ptr.get();
        if (!target || target == player || target->IsDead(true)) return skip("目标无效 / 已死");

        const auto pp = player->GetPosition(), tp = target->GetPosition();
        const RE::NiPoint3 flat{ tp.x - pp.x, tp.y - pp.y, 0.0f };
        const float distance = flat.Length();
        if (distance > Settings::targetMaxRange) return skip("超出 fTargetMaxRange");
        bool los = false;
        if (!player->HasLineOfSight(target, los) || !los) return skip("无视线 LOS");
        float mass = 999.0f;
        if (auto* av = target->AsActorValueOwner()) {
            mass = av->GetActorValue(RE::ActorValue::kMass);
        }
        st.target = ptr;
        st.pull = mass <= Settings::targetMassLimit;
        // 定稿：空中不设计拉人分支，一律统一自拉（不分质量 / 格挡）。
        if (st.airborne && st.pull) {
            st.pull = false;
            if (a_serial && Settings::hookLog) {
                logger::info("[钩爪 #{}] 空中施放：不拉人，统一按钩点水平自拉", a_serial);
            }
        }
        // 格挡中的目标不会被拉近，按重目标自拉处理（原版：破坏防御力量可观，但拉不动）
        if (st.pull && target->IsBlocking()) {
            st.pull = false;
            if (a_serial && Settings::hookLog) {
                logger::info("[钩爪 #{}] 目标格挡中，不拉拽，按锁定自拉处理", a_serial);
            }
        }
        if (a_serial && Settings::hookLog) {
            logger::info("[钩爪 #{}] 锁定目标：质量 {:.1f}，距离 {:.0f}，{}", a_serial, mass, distance,
                st.pull ? "拉目标（原地动作）" : "锁定自拉（按钩点驱动）");
        }
        return st;
    }

    bool SampleOrigin(RE::PlayerCharacter* player, const State& target, HookAim::Shot& shot)
    {
        const bool ground = Settings::hookPuppet && !shot.fallback && target.serial == shot.serial && !target.airborne;
        if (HookPuppet::ReadLaunchPoint(player, shot.serial, shot.origin, ground)) return true;
        shot.origin = Estimate(player);
        return !ground;
    }

    bool Plan(RE::PlayerCharacter* player, const State& ts, HookAim::Shot& traj)
    {
        const auto origin = traj.serial ? traj.origin : Estimate(player);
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

    State Resolve(std::uint32_t a_serial, HookAim::Clock::time_point cast)
    {
        State st;
        st.serial = a_serial;
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !HookAim::IsPending(a_serial)) return st;

        // 空中标记要在 OAR 选动作之前送出，未锁定目标时也一样。
        auto* mt = player->AsMagicTarget();
        st.cooldownAtCast = mt && g_cooldown1 && mt->HasMagicEffect(g_cooldown1);
        st.airborne = HookAttackGuard::Resolve(HookPull::IsInAir(), player, cast);
        const bool markBefore = mt && g_airCastMark && mt->HasMagicEffect(g_airCastMark);
        bool castTried = false;
        if (st.airborne && g_airCastSpell && HookAim::IsPending(a_serial)) {
            if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
                caster->CastSpellImmediate(g_airCastSpell, false, player, 1.0f, false, 0.0f, player);
                castTried = true;
            }
        }
        const bool markAfter = mt && g_airCastMark && mt->HasMagicEffect(g_airCastMark);
        if (Settings::airDiag && Settings::hookLog) {
            logger::info("[施放诊断 #{}] 物理离地 {}，B56 已发 {}，记录/施法器 {}/{}，B55 前 {} → 后 {}，分支 {}",
                a_serial, st.airborne ? "是" : "否", castTried ? "是" : "否", g_airCastSpell ? "有" : "无",
                player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant) ? "有" : "无", markBefore ? "有" : "无", markAfter ? "有" : "无", st.airborne ? "空中" : "地面");
        }
        if (!st.airborne && HookAim::IsPending(a_serial)) {
            GroundStart(player, a_serial);
        }
        if (!HookAim::IsPending(a_serial)) return st;

        st = Select(player, st);
        // 只有仍是最新一发才施放标记：旧发的延迟任务不会给新发挂上标记
        if (HookAim::IsPending(a_serial)) {
            auto* marker = st.pull ? g_markSpell : g_lockMarkSpell;
            auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant);
            if (marker && caster) caster->CastSpellImmediate(marker, false, player, 1.f, false, 0.f, player);
        }
        return st;
    }

    void CheckToken(RE::PlayerCharacter* player, std::uint32_t serial, bool cooldownAtCast)
    {
        // 追加不重启计时。施放与出膛均无共享冷却时，才提示检查旧令牌。
        if (!g_tokenWarned && g_cooldown1 && g_cooldown2) {
            auto* mt = player->AsMagicTarget();
            if (mt && !mt->HasMagicEffect(g_cooldown1) && !mt->HasMagicEffect(g_cooldown2) &&
                !cooldownAtCast) {
                g_tokenWarned = true;
                logger::warn("[钩爪 #{}] 本发没有挂上冷却：收藏栏令牌可能仍是旧存档里绑定 CostBBSpell 的实例，"
                             "请 player.removeitem / additem 重新获取钩爪射击令牌并重新加入收藏栏",
                    serial);
            }
        }
    }
}
