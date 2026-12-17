#include "PileFire.h"
#include "CastSwitch.h"
#include "PileContact.h"
#include "PileWorld.h"
#include "PileImpact.h"
#include "Settings.h"
#include <deque>
#include <iterator>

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
            float perSecond{};
            struct Contact { RE::ActorHandle target; PilePower::ContactTimer timer; };
            std::vector<Contact> contacts;
            float age{}, next{};
            bool ignited{};
            int checks{};
            std::array<bool, 12> flameStarted{};
            RE::BSSoundHandle loop;
            bool playing{};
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

        // 旧火墙的循环声存在 HAZD 上。整发共用一个固定声源，不能每片各放一份。
        void StartLoop(Field& field)
        {
            if (!field.plan.count) return;
            auto* data = RE::TESDataHandler::GetSingleton();
            auto* hazard = data ? data->LookupForm<RE::BGSHazard>(0x8C1, plugin) : nullptr;
            auto* sound = hazard ? hazard->data.sound : nullptr;
            auto* audio = RE::BSAudioManager::GetSingleton();
            if (!audio || !sound || !audio->GetSoundHandle(field.loop, sound)) return;
            field.playing = field.loop.SetPosition(field.plan.points[0].pos) && field.loop.Play();
            if (!field.playing) field.loop.Stop();
            if (Settings::pileLog) logger::info("[燃烧声 #{}] 描述={:08X} 播放={}",
                field.serial, sound->GetFormID(), field.playing);
        }

        void StopLoop(Field& field)
        {
            if (!field.playing) return;
            field.playing = false;
            const bool stopped = !field.loop.IsValid() || field.loop.FadeOutAndRelease(100) || field.loop.Stop();
            if (Settings::pileLog) logger::info("[燃烧声 #{}] 停止={}", field.serial, stopped);
        }

        void Ignite(Field& field, RE::TESObjectCELL* cell)
        {
            field.ignited = true;
            StartLoop(field);
            for (std::size_t i = 0; i < field.plan.count; ++i) {
                const auto& h = field.plan.points[i];
                const auto pos = h.pos + h.normal * 2.5f;
                // 允许同一模型创建多个独立实例，否则同帧只有一片能取到模型。
                auto* effect = RE::BSTempEffectParticle::Spawn(cell, lifetime, flame, Axes(h.normal), pos, 1.f, 2, nullptr);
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

        RE::NiControllerSequence* FireLoop(RE::NiAVObject* object)
        {
            if (!object) return nullptr;
            auto* manager = object->GetController<RE::NiControllerManager>();
            if (!manager) {
                auto* root = object->GetObjectByName(RE::BSFixedString("FireWallFX01"));
                if (root && root != object) manager = root->GetController<RE::NiControllerManager>();
            }
            auto* loop = manager ? manager->GetSequenceByName("mLoop") : nullptr;
            return loop && loop->owner == manager ? loop : nullptr;
        }

        // 旧版由危害物的 BeginLoopEnd 行为图驱动。独立粒子实例没有该行为图。
        // 克隆完成后只启动一次模型自带的燃烧循环，保留原有材质、亮度和火焰大小。
        void Animate(Field& field)
        {
            for (std::size_t i = 0; i < field.plan.count; ++i) {
                const auto& effect = field.effects[i];
                if (field.flameStarted[i] || !effect || !effect->particleObject) continue;
                auto* loop = FireLoop(effect->particleObject.get());
                if (!loop && effect->age < .5f) continue;
                field.flameStarted[i] = true;
                const bool idle = loop && loop->Inactive();
                const bool started = idle && loop->Activate(0, true, 1.f, 0.f, nullptr, false);
                if (Settings::pileLog && i == 0) logger::info(
                    "[火焰动画 #{}] 找到={} 原待机={} 已启动={}", field.serial, loop != nullptr, idle, started);
            }
        }

        void CheckEffects(Field& field)
        {
            constexpr float times[] = { .5f, 5.f, 9.5f };
            if (!Settings::pileLog || field.checks >= 3 || field.age < Delay(field.mode) + times[field.checks]) return;
            if (field.playing) logger::info("[燃烧声 #{}] {:.1f}s 活跃={}",
                field.serial, times[field.checks], field.loop.IsPlaying());
            int loaded = 0, aligned = 0, animated = 0;
            float farthest = 0;
            for (std::size_t i = 0; i < field.plan.count; ++i) {
                const auto& e = field.effects[i];
                if (!e || !e->particleObject) continue;
                ++loaded;
                auto* loop = FireLoop(e->particleObject.get());
                if (loop && loop->Animating()) ++animated;
                const auto& tr = e->particleObject->world;
                const auto& pt = field.plan.points[i];
                const auto error = (tr.translate - pt.pos - pt.normal * 2.5f).Length();
                farthest = (std::max)(farthest, error);
                const Point axis{ tr.rotate.entry[0][2], tr.rotate.entry[1][2], tr.rotate.entry[2][2] };
                if (axis.Dot(pt.normal) > .99f && error < 3.f) ++aligned;
                if (i == 0) logger::info("[朝向 #{}] 模型轴={:.3f},{:.3f},{:.3f} 存活={:.2f}/{:.2f}",
                    field.serial, axis.x, axis.y, axis.z, e->age, e->lifetime);
            }
            logger::info("[火焰动画 #{}] {:.1f}s 播放 {}/{}", field.serial, times[field.checks], animated, field.plan.count);
            logger::info("[火场 #{}] {:.1f}s 模型载入 {}/{} 对齐={} 最大偏差={:.1f}",
                field.serial, times[field.checks], loaded, field.plan.count, aligned, farthest);
            ++field.checks;
            spdlog::default_logger()->flush();
        }

        // 先收集句柄，离开角色列表迭代后再投送。单次脉冲只按角色结算一次。
        void Pulse(Field& field, RE::Actor* player)
        {
            auto* lists = RE::ProcessLists::GetSingleton();
            auto* data = RE::TESDataHandler::GetSingleton();
            auto* spell = data ? data->LookupForm<RE::SpellItem>(0x8B6, plugin) : nullptr;
            if (!lists || !spell || !field.plan.count) return;
            const World scene(player);
            if (!scene.Ready()) return;
            std::vector<RE::ActorHandle> targets;
            lists->ForEachHighActor([&](RE::Actor* actor) {
                using Result = RE::BSContainer::ForEachResult;
                if (!actor || actor == player || !Here(actor, field)) return Result::kContinue;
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
                // 8F0 每次持续一秒。接触检测可以更密，但同一发对同一个角色最多每秒续一次。
                auto& entries = field.contacts;
                auto it = std::find_if(entries.begin(), entries.end(), [&](const auto& c) { return c.target == handle; });
                if (it == entries.end()) {
                    entries.push_back({ handle, {} });
                    it = std::prev(entries.end());
                }
                if (!it->timer.Ready(field.age, field.next)) continue;
                PileImpact::Apply(player, actor.get(), spell, field.perSecond, field.serial);
                if (Settings::pileLog) logger::info("[火场 #{}] {:.3f}s 接触 {:08X}",
                    field.serial, field.age, actor->GetFormID());
            }
        }
    }

    void Enable()
    {
        enabled = PileImpact::Install();
        if (!enabled) logger::error("[桩柱] 原生爆炸接口被占用或版本不符，未接管伤害");
        else logger::info("[桩柱] 原生爆炸、分系增益和独立铺火已就绪");
    }

    void Reset()
    {
        for (auto& field : active) StopLoop(field);
        active.clear();
        PileImpact::Reset();
        PileContact::Reset();
    }

    bool Start(RE::Actor* actor, RE::SpellItem* spell, RE::NiPoint3 origin, bool charged)
    {
        if (!actor || !spell || !actor->GetParentCell()) return false;
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data) return false;
        auto* explosion = data->LookupForm<RE::BGSExplosion>(0x8C5, plugin);
        auto* fire = data->LookupForm<RE::SpellItem>(0x8B6, plugin);
        if (!explosion) return false;
        if (!enabled || !fire || explosion->data.impactPlacedObject ||
            spell->GetDelivery() != RE::MagicSystem::Delivery::kTouch) {
            logger::error("[桩柱] 新版 ESP 需要同版本主插件及可用原生接口");
            return true;
        }
        const World scene(actor);
        bool air = CastSwitch::TakeAirPile();
        // 不启用动作监听时，改看仍在玩家身上的空中机械效果。817 选片标记只持续一秒。
        if (!air && !charged && (!Settings::enabled || Settings::blastEvent.empty())) {
            auto* art = data->LookupForm<RE::EffectSetting>(0x80B, plugin);
            auto* target = actor->AsMagicTarget();
            air = art && target && target->HasMagicEffect(art);
        }
        const auto mode = charged ? Mode::Charged : air ? Mode::Air : Mode::Ground;
        const auto yaw = actor->GetAngleZ();
        const auto foot = actor->GetPosition();
        auto plan = Sample(scene, foot, origin, { std::sin(yaw), std::cos(yaw), 0.f }, mode);
        auto* hand = actor->GetEquippedObject(false);
        auto* weapon = hand ? hand->As<RE::TESObjectWEAP>() : nullptr;
        const auto level = actor->GetLevel();
        const auto power = PilePower::Compute(level, charged, Settings::pileDamage);
        Field field;
        field.serial = ++sequence;
        field.cell = actor->GetParentCell()->GetFormID();
        field.space = Space(actor);
        field.mode = mode;
        field.plan = plan;
        field.next = Delay(mode);
        field.perSecond = power.perSecond;
        const PileImpact::Shot shot{ field.serial, weapon ? weapon->GetFormID() : 0, spell->GetFormID(), power, charged };
        const auto id = PileImpact::Create(actor, explosion, origin, shot);
        PileContact::Strike(field.serial);
        if (!id) logger::error("[桩柱 #{}] 原生初爆创建失败", field.serial);
        if (Settings::hookLog) {
            logger::info("[桩柱 #{}] {} 初爆={:08X} 脚点={:.1f},{:.1f},{:.1f} 桩口={:.1f},{:.1f},{:.1f} 取点={} 等级={} 武器={:08X}",
                field.serial, charged ? "蓄力" : air ? "空中" : "普通", id,
                foot.x, foot.y, foot.z, origin.x, origin.y, origin.z, plan.count, level, shot.weapon);
        }
        active.push_back(std::move(field));
        return true;
    }

    void Tick()
    {
        PileContact::Tick();
        if (active.empty()) return;
        auto* ui = RE::UI::GetSingleton();
        if (ui && ui->IsMenuOpen(RE::MainMenu::MENU_NAME)) {
            Reset();
            return;
        }
        if (!ui || ui->GameIsPaused()) return;
        auto* player = RE::PlayerCharacter::GetSingleton();
        const float dt = RE::GetSecondsSinceLastFrame();
        if (!player || !player->GetParentCell() || !std::isfinite(dt) || dt <= 0) return;
        PileImpact::Dispatch();
        for (auto it = active.begin(); it != active.end();) {
            auto& f = *it;
            f.age += dt;
            if (!Here(player, f) || f.age >= Delay(f.mode) + lifetime) {
                StopLoop(f);
                if (Settings::pileLog) {
                    logger::info("[火场 #{}] 撤出 {:.3f}s", f.serial, f.age);
                    spdlog::default_logger()->flush();
                }
                PileImpact::Release(f.serial);
                it = active.erase(it);
                continue;
            }
            if (f.age >= f.next) {
                if (!f.ignited) Ignite(f, player->GetParentCell());
                Animate(f);
                CheckEffects(f);
                // 慢帧不累积伤害，暂停也不补结算。
                do { f.next += interval; } while (f.next <= f.age);
                Pulse(f, player);
            }
            ++it;
        }
    }
}
