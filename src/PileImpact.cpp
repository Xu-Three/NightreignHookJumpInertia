#include "PileImpact.h"
#include "Settings.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>
#include <vector>

namespace PileImpact
{
    namespace
    {
        // SE 1.5.97 的法术爆炸参数。直接交给游戏创建临时爆炸，不创建投射物或延时符文。
        // 不附加范围魔法。由同一轮原生爆炸找到实际目标，避免两个圆心或二次距离衰减。
        struct Blast
        {
            RE::BGSExplosion* base{};
            RE::TESObjectCELL* cell{};
            RE::Actor* owner{};
            RE::TESObjectREFR* target{};
            RE::Projectile* projectile{};
            RE::MagicItem* magic{};
            RE::Effect* effect{};
            RE::MagicCaster* caster{};
            RE::NiPoint3 pos{};
            RE::NiMatrix3 axes{};
            float scale{ 1.f };
        };
        static_assert(offsetof(Blast, pos) == 0x40 && offsetof(Blast, scale) == 0x70 && sizeof(Blast) == 0x78);

        struct Bound
        {
            RE::ObjectRefHandle handle;
            Shot shot;
            std::vector<RE::ActorHandle> victims;
        };
        struct Pending
        {
            Shot shot;
            RE::ActorHandle victim;
            float amount{};
        };
        struct PerkFrame
        {
            RE::Actor* owner;
            RE::Actor* target;
            RE::TESObjectWEAP* weapon;
            float* value;
            std::uint32_t serial;
        };
        struct SpellFrame
        {
            RE::Actor* owner;
            RE::Actor* target;
            RE::MagicItem* spell;
            const RE::Effect* effect;
            float amount;
            bool used{};
            float seen{}, supplied{}, boosted{};
        };

        std::mutex gate;
        std::vector<Bound> bound;
        std::vector<Pending> pending;
        std::atomic<RE::BGSExplosion*> prototype{};
        // 仅缓存本插件的三条静态表单。环战技共享的粉尘、冲击以及其它招式不受影响。
        std::array<const RE::BGSExplosion*, 3> companions{};
        thread_local PerkFrame* perkFrame{};
        thread_local SpellFrame* spellFrame{};

        template <class T>
        struct Scope
        {
            T*& slot;
            T* previous;
            Scope(T*& s, T* value) : slot(s), previous(s) { s = value; }
            ~Scope() { slot = previous; }
            Scope(const Scope&) = delete;
            Scope& operator=(const Scope&) = delete;
        };

        bool Ours(RE::Explosion* blast)
        {
            auto* base = prototype.load(std::memory_order_relaxed);
            return base && blast && blast->GetBaseObject() == base;
        }

        // 同一个 8C5 实例、同一个受击者才能进入两段伤害。沿用原生墙体和距离检测。
        struct Visible
        {
            static bool thunk(RE::Explosion* blast, RE::NiPoint3* point, RE::Actor* target)
            {
                const auto* base = blast ? blast->GetBaseObject() : nullptr;
                const bool primary = base && base == prototype.load(std::memory_order_relaxed);
                const bool companion = base && std::find(companions.begin(), companions.end(), base) != companions.end();
                if (primary || companion) {
                    auto* player = RE::PlayerCharacter::GetSingleton();
                    const bool hostile = target && player && target != player && !target->IsDead() &&
                        !target->IsDisabled() && target->IsHostileToActor(player);
                    // 零基础伤害的附带爆炸也会走原生命中流程。只筛选受击者，不改力道和增益。
                    if (companion) {
                        if (Settings::pileLog && target) logger::info("[附带] {:08X} 目标={:08X} 敌对={}",
                            base->GetFormID(), target->GetFormID(), hostile);
                        return hostile && original(blast, point, target);
                    }
                    if (!hostile || !original(blast, point, target)) return false;
                    const auto id = blast->GetHandle();
                    const auto actor = target->GetHandle();
                    std::lock_guard lock(gate);
                    for (auto& entry : bound) {
                        if (entry.handle != id) continue;
                        auto& hits = entry.victims;
                        if (std::find(hits.begin(), hits.end(), actor) != hits.end()) return false;
                        hits.push_back(actor);
                        return true;
                    }
                    return false;
                }
                return original(blast, point, target);
            }
            static inline REL::Relocation<decltype(thunk)> original;
        };

        // 只在本次原生 HitData 构造栈的 EP35 里补武器条件。不会写入爆炸或 HitData.weapon。
        struct WeaponPerk
        {
            using Entry = RE::BGSEntryPoint::ENTRY_POINT;
            static void thunk(Entry type, RE::Actor* attacker, RE::TESObjectWEAP* weapon, RE::Actor* victim, float* value)
            {
                auto* scope = perkFrame;
                if (scope && type == Entry::kModAttackDamage && !weapon && value == scope->value &&
                    scope->target == victim && scope->owner == attacker) {
                    const float before = *value;
                    if (Settings::pileLog) logger::info("[条件 #{}] {:08X} 重击={} 失衡={}",
                        scope->serial, victim->GetFormID(), attacker->IsPowerAttacking(), victim->IsStaggering());
                    original(type, attacker, scope->weapon, victim, value);
                    if (Settings::pileLog) logger::info("[物理 #{}] {:08X} EP35 {:.4f} → {:.4f}",
                        scope->serial, victim->GetFormID(), before, *value);
                    return;
                }
                original(type, attacker, weapon, victim, value);
            }
            static inline REL::Relocation<decltype(thunk)> original;
        };

        struct Damage
        {
            static RE::HitData* thunk(RE::HitData* hit, RE::Actor* owner, RE::Actor* target,
                RE::Explosion* blast, float amount)
            {
                if (!hit || !owner || !target || !Ours(blast) || owner != RE::PlayerCharacter::GetSingleton())
                    return original(hit, owner, target, blast, amount);
                const auto id = blast->GetHandle();
                const auto actor = target->GetHandle();
                Shot shot{};
                {
                    std::lock_guard lock(gate);
                    for (auto& entry : bound) {
                        if (entry.handle != id) continue;
                        shot = entry.shot;
                        if (amount > 0 && std::isfinite(amount)) pending.push_back({ shot, actor, amount });
                        break;
                    }
                }
                // 游戏已在调用点乘过一次距离系数。物理段继续走护甲与目标减伤。
                auto* weapon = shot.weapon ? RE::TESForm::LookupByID<RE::TESObjectWEAP>(shot.weapon) : nullptr;
                PerkFrame frame{ owner, target, weapon, &hit->totalDamage, shot.serial };
                Scope<PerkFrame> guard(perkFrame, &frame);
                auto* result = original(hit, owner, target, blast, amount);
                if (Settings::pileLog) logger::info("[物理 #{}] {:08X} 距离后={:.4f} 结算={:.4f} 武器={:08X} 命中武器={}",
                    shot.serial, target->GetFormID(), amount, hit->totalDamage, shot.weapon, hit->weapon != nullptr);
                return result;
            }
            static inline REL::Relocation<decltype(thunk)> original;
        };

        // SE 1.5.97 ActiveEffect::AdjustForPerks 在 EP29 传入的正是本实例的 magnitude。
        // 以记录值为基准换算，保留已有符号与系数。火球的恐惧效果、其他法术与共享记录均不变。
        struct Magnitude
        {
            using Entry = RE::BGSEntryPoint::ENTRY_POINT;
            static void thunk(Entry type, RE::Actor* owner, RE::MagicItem* spell, RE::Actor* target, float* value)
            {
                auto* f = spellFrame;
                if (f && !f->used && value && type == Entry::kModSpellMagnitude &&
                    owner == f->owner && target == f->target && spell == f->spell) {
                    static_assert(offsetof(RE::ActiveEffect, magnitude) == 0x78);
                    const auto* active = reinterpret_cast<const RE::ActiveEffect*>(
                        reinterpret_cast<std::uintptr_t>(value) - offsetof(RE::ActiveEffect, magnitude));
                    const float base = f->effect->effectItem.magnitude;
                    if (active->effect == f->effect && base > 0.f && std::isfinite(base)) {
                        f->used = true;
                        f->seen = *value;
                        *value *= f->amount / base;
                        f->supplied = *value;
                        original(type, owner, spell, target, value);
                        f->boosted = *value;
                        return;
                    }
                }
                original(type, owner, spell, target, value);
            }
            static inline REL::Relocation<decltype(thunk)> original;
        };

        bool Calls(std::uintptr_t where, std::uint64_t expected)
        {
            if (*reinterpret_cast<const std::uint8_t*>(where) != 0xE8) return false;
            std::int32_t offset;
            std::memcpy(&offset, reinterpret_cast<const void*>(where + 1), sizeof(offset));
            return where + 5 + offset == REL::ID(expected).address();
        }
    }

    void OnDataLoaded()
    {
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data) return;
        constexpr char plugin[] = "NightreignWylderSkills.esp";
        companions = { data->LookupForm<RE::BGSExplosion>(0x900, plugin),
                       data->LookupForm<RE::BGSExplosion>(0x901, plugin),
                       data->LookupForm<RE::BGSExplosion>(0x902, plugin) };
        if (data->LookupForm<RE::BGSExplosion>(0x8C5, plugin) &&
            std::find(companions.begin(), companions.end(), nullptr) != companions.end())
            logger::warn("[桩柱] 缺少配套粉尘或冲击记录，请核对主插件与 ESP 版本");
    }

    bool Install()
    {
        if (REL::Module::get().version() != SKSE::RUNTIME_SSE_1_5_97) return false;
        const auto visible = REL::ID(42677).address() + 0x38C;
        const auto damage = REL::ID(42677).address() + 0x3D0;
        const auto perk = REL::ID(42844).address() + 0xA1;
        const auto magnitude = REL::ID(33278).address() + 0x60;
        if (!Calls(visible, 42680) || !Calls(damage, 42835) || !Calls(perk, 23073) ||
            !Calls(magnitude, 23073) || !Calls(REL::ID(33635).address() + 0x186, 42657)) return false;
        auto& trampoline = SKSE::GetTrampoline();
        Visible::original = trampoline.write_call<5>(visible, Visible::thunk);
        Damage::original = trampoline.write_call<5>(damage, Damage::thunk);
        WeaponPerk::original = trampoline.write_call<5>(perk, WeaponPerk::thunk);
        Magnitude::original = trampoline.write_call<5>(magnitude, Magnitude::thunk);
        return true;
    }

    RE::FormID Create(RE::Actor* actor, RE::BGSExplosion* base, RE::NiPoint3 pos, const Shot& shot)
    {
        using Spawn = RE::Explosion* (*)(Blast*);
        static REL::Relocation<Spawn> spawn{ REL::ID(42657) };
        Blast data;
        data.base = base;
        data.cell = actor->GetParentCell();
        data.owner = actor;
        data.pos = pos;
        prototype.store(base, std::memory_order_relaxed);
        auto* result = spawn(&data);
        if (!result || !Ours(result)) return 0;
        auto& runtime = result->GetExplosionRuntimeData();
        // 仅改这一次初爆的搜索半径。共享 EXPL、火场采样、命中伤害与遮挡判定均沿用原值。
        if (shot.charged) runtime.radius *= 1.2f;
        runtime.damage = shot.power.half;
        const auto ref = result->GetHandle();
        if (!ref) return 0;
        {
            std::lock_guard lock(gate);
            bound.push_back({ ref, shot, {} });
        }
        if (Settings::pileLog) logger::info("[初爆 #{}] {:08X} 半径={:.2f} 基础={:.3f} 各段={:.3f} 地火={:.3f}",
            shot.serial, result->GetFormID(), runtime.radius, shot.power.basic, runtime.damage, shot.power.perSecond);
        return result->GetFormID();
    }

    void Apply(RE::Actor* player, RE::Actor* target, RE::SpellItem* magic, float amount, std::uint32_t serial)
    {
        if (!player || !target || !magic || magic->effects.empty() || !magic->effects[0] ||
            !std::isfinite(amount) || amount <= 0.f) return;
        auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant);
        if (!caster) return;
        SpellFrame frame{ player, target, magic, magic->effects[0], amount };
        Scope<SpellFrame> guard(spellFrame, &frame);
        caster->CastSpellImmediate(magic, false, target, 1.f, false, 0.f, player);
        if (Settings::pileLog) logger::info("[火焰 #{}] {:08X} 法术={:03X} 基础={:.4f} 已取值={} EP29 {:.4f} → {:.4f} → {:.4f}",
            serial, target->GetFormID(), magic->GetFormID() & 0xFFF, amount, frame.used,
            frame.seen, frame.supplied, frame.boosted);
    }

    void Dispatch()
    {
        std::vector<Pending> events;
        {
            std::lock_guard lock(gate);
            events.swap(pending);
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return;
        // 退出引擎爆炸目标遍历后再施法，避免递归进入同一物理遍历。
        for (auto& event : events) {
            auto actor = event.victim.get();
            if (!actor || actor->IsDead() || actor->IsDisabled()) continue;
            auto* magic = RE::TESForm::LookupByID<RE::SpellItem>(event.shot.spell);
            Apply(player, actor.get(), magic, event.amount, event.shot.serial);
        }
    }

    void Reset()
    {
        std::lock_guard lock(gate);
        pending.clear();
        bound.clear();
    }

    void Release(std::uint32_t serial)
    {
        std::lock_guard lock(gate);
        std::erase_if(bound, [=](const Bound& b) { return b.shot.serial == serial; });
    }
}
