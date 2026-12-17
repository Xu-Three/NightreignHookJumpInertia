#include "CastTiming.h"
#include "CastSwitch.h"
#include "PileOrigin.h"
#include "HookAim.h"
#include "Settings.h"

namespace CastTiming
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        using Time = Clock::time_point;
        using Result = RE::BSEventNotifyControl;
        constexpr auto nextEvent = Result::kContinue;

        int Ms(Time start, Time end)
        {
            if (start == Time{} || end < start || end - start > 5s) return -1;
            return static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count());
        }

        struct Record
        {
            Time equip{}, effect{}, stops{}, clip{}, art{};
            int mode = -1;
        };

        std::mutex guard;
        Record pile;
        Time hookEquip{}, pileEquip{};
        std::uint32_t reported = 0;
        std::array<RE::FormID, 6> ids{};

        // 两枚令牌在扣点前共用。只在主线程读取当前视角，不依赖外部 Camera 脚本。
        bool IsFirstPerson(RE::StaticFunctionTag*)
        {
            auto* camera = RE::PlayerCamera::GetSingleton();
            return camera && camera->IsInFirstPerson();
        }

        // BFCO 交回下落时，动作图的跳跃变量可能短暂清零。只在钩爪跳标记
        // 和角色控制器都确认离地时使用空中入口。落地后立刻恢复原来的选招条件。
        RE::SpellItem* SelectPileTrigger(RE::StaticFunctionTag* tag, RE::SpellItem* standard)
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!standard || !player || IsFirstPerson(tag)) return nullptr;
            auto* cc = player->GetCharController();
            using State = RE::hkpCharacterStateType;
            if (!cc || (cc->context.currentState != State::kJumping && cc->context.currentState != State::kInAir)) return standard;
            auto* data = RE::TESDataHandler::GetSingleton();
            auto* effects = player->AsMagicTarget();
            auto* jump = data ? data->LookupForm<RE::EffectSetting>(Settings::airMarkID, Settings::plugin) : nullptr;
            if (!jump || !effects || !effects->HasMagicEffect(jump)) return standard;
            auto* air = data->LookupForm<RE::SpellItem>(0x818, Settings::plugin);
            if (!air) {
                logger::warn("[换招] 缺少钩爪跳空中入口 818，沿用原有分支");
                return standard;
            }
            if (Settings::pileLog) logger::info("[换招] 钩爪跳选用空中入口 818，物理状态 {}", static_cast<int>(cc->context.currentState));
            return air;
        }

        float TakeoffDelay(RE::StaticFunctionTag*) { return CastSwitch::TakeoffDelay(); }
        float OpeningDelay(RE::StaticFunctionTag*) { return CastSwitch::OpeningDelay(); }

        // 默认注册为非 tasklet 原生函数，同一调用中完成八个事件，返回后才允许 PlayIdle。
        bool SendStops(RE::StaticFunctionTag*, RE::Actor* actor)
        {
            if (!actor || actor != RE::PlayerCharacter::GetSingleton() || !Settings::fastPile) return false;
            // 已经开播的钩爪在最初几帧还不接受同帧取消。只在这一小段内沿用脚本原有的
            // 短等待与八个事件，避免 BFCO 把桩柱排到约一秒以后才开播，而机械臂已提前展开。
            if (CastSwitch::OpeningDelay() > 0.f) return false;
            static const char* const events[] = {
                "TkDodgeStop", "MCO_DodgeStop", "attackstop", "idlestop",
                "blockStop", "blockHitStop", "idlestop", "BfcoJumpStop"
            };
            for (const auto* name : events) actor->NotifyAnimationGraph(RE::BSFixedString(name));
            if (Settings::castTiming) {
                std::lock_guard lock(guard);
                if (pile.effect != Time{} && pile.stops == Time{}) pile.stops = Clock::now();
            }
            return true;
        }

        struct Monitor final :
            RE::BSTEventSink<RE::TESEquipEvent>,
            RE::BSTEventSink<RE::TESMagicEffectApplyEvent>,
            RE::BSTEventSink<RE::BSAnimationGraphEvent>
        {
            Result ProcessEvent(const RE::TESEquipEvent* e, RE::BSTEventSource<RE::TESEquipEvent>*) override
            {
                if (!e || !e->equipped || !e->baseObject || (e->baseObject != ids[4] && e->baseObject != ids[5]) ||
                    e->actor.get() != RE::PlayerCharacter::GetSingleton()) return nextEvent;
                std::lock_guard lock(guard);
                (e->baseObject == ids[4] ? pileEquip : hookEquip) = Clock::now();
                return nextEvent;
            }

            Result ProcessEvent(const RE::TESMagicEffectApplyEvent* e, RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override
            {
                if (!e || !e->magicEffect) return nextEvent;
                for (int k = 0; k < 4; ++k) {
                    if (e->magicEffect != ids[k]) continue;
                    if (e->target.get() != RE::PlayerCharacter::GetSingleton()) break;
                    std::lock_guard lock(guard);
                    // 810 的三个条件分支都可能通知监听器。810 和 818 共用 807，
                    // 按此记一次起点，只用实际展开的机械臂区分普通、蓄力和空中。
                    if (k == 0 && pileEquip != Time{}) {
                        pile = {};
                        pile.effect = Clock::now();
                        pile.equip = pileEquip;
                        pileEquip = {};
                    } else if (k > 0 && pile.effect != Time{} && pile.art == Time{}) {
                        pile.mode = k - 1;
                        pile.art = Clock::now();
                    }
                    break;
                }
                return nextEvent;
            }

            Result ProcessEvent(const RE::BSAnimationGraphEvent* e, RE::BSTEventSource<RE::BSAnimationGraphEvent>*) override
            {
                if (!e || !e->tag.c_str() || std::string_view(e->tag.c_str()) != "Collision_AttackStart") return nextEvent;
                std::lock_guard lock(guard);
                if (pile.effect != Time{} && pile.clip == Time{}) pile.clip = Clock::now();
                return nextEvent;
            }
        };
        Monitor monitor;
    }

    bool Register(RE::BSScript::IVirtualMachine* vm)
    {
        if (!vm) return false;
        vm->RegisterFunction("IsFirstPerson", "NWSPileNative", IsFirstPerson, false);
        vm->RegisterFunction("SelectPileTrigger", "NWSPileNative", SelectPileTrigger, false);
        vm->RegisterFunction("SendStops", "NWSPileNative", SendStops, false);
        // 只读互斥保护的时钟。普通桩柱不必为这条检查等待下一次主线程调度。
        vm->RegisterFunction("TakeoffDelay", "NWSPileNative", TakeoffDelay, true);
        vm->RegisterFunction("OpeningDelay", "NWSPileNative", OpeningDelay, false);
        vm->RegisterFunction("CastBlast", "NWSPileNative", PileOrigin::Cast, false);
        return true;
    }

    void Install()
    {
        logger::info("[施放] 桩柱同帧停止 {}，计时 {}", Settings::fastPile, Settings::castTiming);
        if (!Settings::castTiming) return;
        auto* dh = RE::TESDataHandler::GetSingleton();
        auto* holder = RE::ScriptEventSourceHolder::GetSingleton();
        if (!dh || !holder) return;
        constexpr RE::FormID local[] = { 0x807, 0x809, 0x80A, 0x80B, 0x800, 0xB00 };
        for (std::size_t i = 0; i < ids.size(); ++i) {
            auto* form = dh->LookupForm(local[i], Settings::plugin);
            if (form) ids[i] = form->GetFormID();
        }
        holder->AddEventSink<RE::TESEquipEvent>(&monitor);
        holder->AddEventSink<RE::TESMagicEffectApplyEvent>(&monitor);
    }

    void OnLoad()
    {
        if (!Settings::castTiming) return;
        {
            std::lock_guard lock(guard);
            pile = {};
            pileEquip = hookEquip = {};
            reported = 0;
        }
        if (auto* player = RE::PlayerCharacter::GetSingleton()) player->AddAnimationGraphEventSink(&monitor);
    }

    void Tick()
    {
        if (!Settings::castTiming) return;
        const auto now = Clock::now();
        HookAim::Shot shot;
        const bool fired = HookAim::Get(shot) && shot.fired && shot.serial != reported;
        Record done;
        Time equip;
        {
            std::lock_guard lock(guard);
            if (pile.effect != Time{} && now - pile.effect >= 1500ms) {
                done = pile;
                pile = {};
            }
            if (fired) {
                reported = shot.serial;
                equip = hookEquip;
                if (equip <= shot.cast) hookEquip = {};
            }
        }
        if (done.mode >= 0) {
            const char* names[] = { "地面", "蓄力", "空中" };
            logger::info("[计时] 桩柱 {}，装备至效果 {} ms，效果至停止完成 {} ms，至攻击注解 {} ms，至机械效果 {} ms",
                names[done.mode], Ms(done.equip, done.effect), Ms(done.effect, done.stops),
                Ms(done.effect, done.clip), Ms(done.effect, done.art));
        }
        if (fired) logger::info("[计时] 钩爪 #{}，装备至效果 {} ms，效果至开播 {} ms，至出绳处理 {} ms，兜底 {}",
            shot.serial, Ms(equip, shot.cast), shot.fallback ? -1 : Ms(shot.cast, shot.start), Ms(shot.cast, now), shot.fallback);
        if (done.mode >= 0 || fired) spdlog::default_logger()->flush();
    }
}
