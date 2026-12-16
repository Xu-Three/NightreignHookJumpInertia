#include "PileFire.h"
#include "PileWorld.h"
#include "Settings.h"
#include <deque>

namespace PileFire
{
    namespace
    {
        using namespace PileSurface;
        constexpr char plugin[] = "NightreignWylderSkills.esp";
        constexpr char flame[] = "Magic\\FireWallFX01.nif";
        struct Field
        {
            std::uint32_t serial{};
            RE::FormID cell{}, space{};
            Mode mode{};
            Plan plan{};
            RE::ProjectileHandle blast{};
            float age{}, next{};
            bool ignited{}, checked{};
            std::array<RE::NiPointer<RE::BSTempEffectParticle>, 12> effects{};
        };

        bool enabled{};
        std::uint32_t sequence{};
        std::deque<Field> active;

        RE::FormID Space(RE::Actor* actor)
        {
            auto* world = actor->GetWorldspace();
            return world ? world->GetFormID() : 0;
        }

        bool Here(RE::Actor* actor, const Field& field)
        {
            auto* cell = actor->GetParentCell();
            return cell && (field.space ? Space(actor) == field.space : cell->GetFormID() == field.cell);
        }

        void Ignite(Field& field, RE::TESObjectCELL* cell)
        {
            field.ignited = true;
            for (std::size_t i = 0; i < field.plan.count; ++i) {
                const auto& h = field.plan.points[i];
                const auto pos = h.pos + h.normal * 2.5f;
                auto* effect = RE::BSTempEffectParticle::Spawn(cell, lifetime, flame, Axes(h.normal), pos, 1.f, 0, nullptr);
                field.effects[i].reset(effect);
                if (Settings::pileLog) {
                    logger::info("[铺火 #{}] {} p={:.1f},{:.1f},{:.1f} n={:.2f},{:.2f},{:.2f} 特效={}", field.serial, i,
                        pos.x, pos.y, pos.z, h.normal.x, h.normal.y, h.normal.z, effect != nullptr);
                }
            }
            if (Settings::hookLog) {
                logger::info("[火场 #{}] {:.3f}s {} {}片", field.serial, field.age,
                    field.plan.wall ? "墙面" : "地面", field.plan.count);
            }
        }

        void CheckEffects(Field& field)
        {
            field.checked = true;
            if (!Settings::pileLog) return;
            int loaded = 0;
            for (const auto& e : field.effects) {
                if (e && e->particleObject) ++loaded;
            }
            logger::info("[火场 #{}] .5s 模型载入 {}/{}", field.serial, loaded, field.plan.count);
            spdlog::default_logger()->flush();
        }

        // 先收集句柄，离开角色列表迭代后再投送。单次脉冲只按角色结算一次。
        void Pulse(const Field& field, RE::Actor* player)
        {
            auto* lists = RE::ProcessLists::GetSingleton();
            auto* data = RE::TESDataHandler::GetSingleton();
            auto* spell = data ? data->LookupForm<RE::SpellItem>(0x8B6, plugin) : nullptr;
            auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant);
            if (!lists || !caster || !spell || !field.plan.count) return;
            const World scene(player);
            if (!scene.Ready()) return;
            std::vector<RE::ActorHandle> targets;
            lists->ForEachHighActor([&](RE::Actor* actor) {
                using Result = RE::BSContainer::ForEachResult;
                if (actor == player || !Here(actor, field)) return Result::kContinue;
                const auto pos = actor->GetPosition();
                if ((pos - field.plan.points[0].pos).SqrLength() > 420.f * 420.f ||
                    actor->IsDead() || actor->IsDisabled() || !actor->Is3DLoaded() || !actor->IsHostileToActor(player))
                    return Result::kContinue;
                if (Touches(scene, field.plan, pos, actor->GetHeight())) {
                    const auto id = actor->GetHandle();
                    if (std::find(targets.begin(), targets.end(), id) == targets.end()) targets.push_back(id);
                }
                return Result::kContinue;
            });
            for (auto& handle : targets) {
                auto actor = handle.get();
                if (!actor || actor->IsDead() || !Here(actor.get(), field)) continue;
                // 沿用原有地火接触法术、敌对条件和成长关键字。经验与减伤交给引擎。
                caster->CastSpellImmediate(spell, false, actor.get(), 1.f, false, 0.f, player);
                if (Settings::pileLog) {
                    logger::info("[火场 #{}] {:.3f}s 接触 {:08X}", field.serial, field.age, actor->GetFormID());
                }
            }
        }

        void CheckBlast(Field& field)
        {
            if (!field.blast) return;
            auto p = field.blast.get();
            if (!p || p->GetProjectileRuntimeData().flags.any(RE::Projectile::Flags::kDestroyed)) {
                field.blast.reset();
                return;
            }
            if (field.age >= .25f) {
                // 只处理本次 Launch 返回的句柄，不能让它在下一次靠近时再触发。
                p->Kill();
                logger::warn("[桩柱 #{}] 超时回收未消失的击发载体", field.serial);
                field.blast.reset();
            } else if (p->IsGrenadeProjectile()) {
                p->OnTriggerEnter();
            }
        }
    }

    void Enable() { enabled = true; }

    void Reset()
    {
        active.clear();
    }

    bool Start(RE::Actor* actor, RE::SpellItem* spell, RE::NiPoint3 origin, bool charged)
    {
        if (!enabled || !actor || !spell || !actor->GetParentCell()) return false;
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data) return false;
        auto* carrier = data->LookupForm<RE::BGSProjectile>(0x8C4, plugin);
        auto* explosion = data->LookupForm<RE::BGSExplosion>(0x8C5, plugin);
        auto* fire = data->LookupForm<RE::SpellItem>(0x8B6, plugin);
        if (!carrier || !carrier->IsGrenade() || !explosion || !fire ||
            carrier->data.explosionType != explosion || explosion->data.impactPlacedObject) return false;
        const World scene(actor);
        if (!scene.Ready()) return false;
        auto* mark = data->LookupForm<RE::EffectSetting>(0x817, plugin);
        auto* target = actor->AsMagicTarget();
        const bool air = mark && target && target->HasMagicEffect(mark);
        const auto mode = charged ? Mode::Charged : air ? Mode::Air : Mode::Ground;
        const auto yaw = actor->GetAngleZ();
        const auto foot = actor->GetPosition();
        auto plan = Sample(scene, foot, origin, { std::sin(yaw), std::cos(yaw), 0.f }, mode);
        // 新载体只负责初爆。保留原法术、施法者与桩口坐标，地火不再等待符文碰撞。
        RE::Projectile::LaunchData shot(carrier, actor, origin, { 0.f, yaw });
        shot.spell = spell;
        shot.castingSource = RE::MagicSystem::CastingSource::kLeftHand;
        shot.useOrigin = true;
        shot.autoAim = false;
        if (const auto* effect = spell->GetCostliestEffectItem()) shot.area = effect->GetArea();
        Field field;
        field.serial = ++sequence;
        field.cell = actor->GetParentCell()->GetFormID();
        field.space = Space(actor);
        field.mode = mode;
        field.plan = plan;
        field.next = Delay(mode);
        RE::Projectile::Launch(&field.blast, shot);
        auto p = field.blast.get();
        if (p && p->IsGrenadeProjectile()) p->OnTriggerEnter();
        if (Settings::hookLog) {
            logger::info("[桩柱 #{}] {} 初爆={:08X} 脚点={:.1f},{:.1f},{:.1f} 桩口={:.1f},{:.1f},{:.1f} 取点={}",
                field.serial, charged ? "蓄力" : air ? "空中" : "普通", p ? p->GetFormID() : 0,
                foot.x, foot.y, foot.z, origin.x, origin.y, origin.z, plan.count);
        }
        active.push_back(std::move(field));
        return true;
    }

    void Tick()
    {
        if (active.empty()) return;
        auto* ui = RE::UI::GetSingleton();
        if (!ui || ui->GameIsPaused()) return;
        auto* player = RE::PlayerCharacter::GetSingleton();
        const float dt = RE::GetSecondsSinceLastFrame();
        if (!player || !player->GetParentCell() || !std::isfinite(dt) || dt <= 0) return;
        for (auto it = active.begin(); it != active.end();) {
            auto& f = *it;
            f.age += dt;
            CheckBlast(f);
            if (!Here(player, f) || f.age >= Delay(f.mode) + lifetime) {
                if (Settings::pileLog) logger::info("[火场 #{}] 撤出 {:.3f}s", f.serial, f.age);
                it = active.erase(it);
                continue;
            }
            if (f.age >= f.next) {
                if (!f.ignited) Ignite(f, player->GetParentCell());
                if (!f.checked && f.age >= Delay(f.mode) + .5f) CheckEffects(f);
                // 慢帧不累积伤害，暂停也不补结算。
                do { f.next += interval; } while (f.next <= f.age);
                Pulse(f, player);
            }
            ++it;
        }
    }
}
