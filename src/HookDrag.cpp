#include "HookDrag.h"
#include "HookContact.h"
#include "HookPull.h"
#include "Settings.h"

namespace HookDrag
{
    namespace
    {
        using Clock = HookAim::Clock;
        constexpr float maxDrift = 90.f;
        // 只由主循环更新。未收到本发爪头的命中回执前，不施加牵引硬直，不碰目标位置。
        struct Motion
        {
            RE::NiPointer<RE::Actor> target;
            RE::NiPoint3 from{}, to{}, lastPlaced{};
            Clock::time_point started{};
        };
        struct State : Motion
        {
            std::uint32_t serial{};
            RE::SpellItem* spell{};
            HookAim::Shot shot;
            bool pullTarget{}, airborne{};
            float height{};
            Clock::time_point arrival{};
        };
        State current;
        // 去程锁定可在回收之前结束或落空。回程独立接收沿途目标，不改写绳头锚点。
        struct Recall
        {
            std::uint32_t serial{};
            RE::SpellItem* spell{};
            Clock::time_point close{};
            std::vector<Motion> moving;
        };
        Recall recall;

        bool Valid(RE::PlayerCharacter* player, RE::Actor* target)
        {
            return target && target != player && !target->IsDead(true) && !target->IsDisabled() && target->Get3D() &&
                (player->GetParentCell() == target->GetParentCell() ||
                 (player->GetWorldspace() && player->GetWorldspace() == target->GetWorldspace()));
        }

        bool Begin(Motion& motion, RE::PlayerCharacter* player, RE::SpellItem* spell, Clock::time_point now,
                   const RE::NiPoint3& contact, bool back)
        {
            auto* target = motion.target.get();
            const auto pp = player->GetPosition(), tp = target->GetPosition();
            const RE::NiPoint3 flat{ tp.x - pp.x, tp.y - pp.y, 0.0f };
            const float distance = flat.Length();
            const float stop = Settings::pullStopGap;
            const float drift = (tp - contact).Length();
            if (!std::isfinite(drift) || drift > maxDrift || !std::isfinite(distance) ||
                distance > Settings::targetMaxRange + 40.f || target->IsBlocking()) return false;
            if (!back && !HookContact::Reserve(current.serial, target->GetFormID())) return false;
            if (spell) {
                if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
                    caster->CastSpellImmediate(spell, false, target, 1.0f, false, 0.0f, player);
                }
            }
            if (distance <= stop + 1.f) return false;
            motion.from = motion.lastPlaced = tp;
            motion.to = { pp.x + flat.x * stop / distance, pp.y + flat.y * stop / distance, tp.z };
            motion.started = now;
            if (Settings::hookLog && back) {
                logger::info("[牵引 #{}] 回程拉近 {:08X}，距离 {:.0f} → {:.0f}，时长 {:.2f}",
                    recall.serial, target->GetFormID(), distance, stop, Settings::dragDuration);
            } else if (Settings::hookLog) {
                logger::info("[牵引 #{}] 抵达后 {} ms 开始，距离 {:.0f} → {:.0f}，时长 {:.2f}",
                    current.serial, std::chrono::duration_cast<std::chrono::milliseconds>(now - current.arrival).count(),
                    distance, stop, Settings::dragDuration);
            }
            return true;
        }

        bool Advance(Motion& motion, std::uint32_t serial, Clock::time_point now)
        {
            // 远距离牵引一帧也能移动上百单位。只检查上次写入后目标自身的偏移。
            const float drift = (motion.target->GetPosition() - motion.lastPlaced).Length();
            if (!std::isfinite(drift) || drift > maxDrift) {
                if (Settings::hookLog) logger::info("[牵引 #{}] 目标已离开上次落点 {:.1f}，停止牵引", serial, drift);
                return false;
            }
            const float elapsed = std::chrono::duration<float>(now - motion.started).count();
            const float u = Settings::dragDuration > 0 ? std::clamp(elapsed / Settings::dragDuration, 0.f, 1.f) : 1.f;
            const float blend = u * u * (3.f - 2.f * u);
            motion.lastPlaced = motion.from + (motion.to - motion.from) * blend;
            motion.target->SetPosition(motion.lastPlaced, true);
            return u < 1.f;
        }

        bool LightEnemy(RE::PlayerCharacter* player, RE::Actor* actor)
        {
            if (!Valid(player, actor) || actor->IsPlayerTeammate() || !actor->IsHostileToActor(player)) return false;
            auto* av = actor->AsActorValueOwner();
            bool los = false;
            return av && av->GetActorValue(RE::ActorValue::kMass) <= Settings::targetMassLimit &&
                player->HasLineOfSight(actor, los) && los;
        }

        void TickRecall(RE::PlayerCharacter* player, Clock::time_point now)
        {
            if (!recall.serial) return;
            if (HookContact::Interrupted(recall.serial)) {
                recall = {};
                return;
            }
            if (now <= recall.close) {
                for (const auto& hit : HookContact::TakeReturns(recall.serial)) {
                    Motion m;
                    m.target = hit.actor.get();
                    if (LightEnemy(player, m.target.get()) && Begin(m, player, recall.spell, now, hit.position, true))
                        recall.moving.push_back(std::move(m));
                }
            }
            // 已碰到的目标可以在爪头收纳后完成位移。一名目标脱离不影响其他人。
            for (auto& m : recall.moving) {
                if (!Valid(player, m.target.get()) || !Advance(m, recall.serial, now)) m.target.reset();
            }
            std::erase_if(recall.moving, [](const Motion& m) { return !m.target; });
            if (now > recall.close && recall.moving.empty()) recall = {};
        }
    }

    void Reset() { current = {}; recall = {}; }

    float Height(RE::Actor* target)
    {
        // 原本固定在脚底上方 40，直立目标经常从两腿间穿过。只对默认值取躯干高度。
        const float base = Settings::targetZOffset;
        if (!target || base != 40.f) return base;
        auto* root = target->Get3D();
        if (!root) return base;
        const auto foot = target->GetPosition();
        for (const char* name : { "NPC Spine [Spn0]", "NPC COM [COM ]", "Canine_Pelvis" }) {
            const auto* node = root->GetObjectByName(RE::BSFixedString(name));
            if (!node) continue;
            const auto delta = node->world.translate - foot;
            if (delta.z >= base && delta.z <= 165.f && delta.x * delta.x + delta.y * delta.y <= 75.f * 75.f) return delta.z;
        }
        return base;
    }

    void Schedule(HookAim::Shot& shot, RE::Actor* target, RE::SpellItem* spell, bool pullTarget, bool airborne)
    {
        if (!shot.serial) return;
        Reset();
        shot.recall = Settings::targetPull && !airborne;
        HookContact::Expect(shot.serial, target ? target->GetFormID() : 0, shot.recall);
        if (shot.recall) {
            recall.serial = shot.serial;
            recall.spell = spell;
            recall.close = shot.start + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(shot.back)) + 240ms;
            // 初始锁定为重敌或格挡自拉的对象，不能在破防后被同一发重新判为轻敌。
            if (target && !pullTarget) HookContact::Reserve(shot.serial, target->GetFormID());
        }
        if (!target || !shot.hit) return;
        current.serial = shot.serial;
        current.target.reset(target);
        current.spell = spell;
        current.shot = shot;
        current.pullTarget = pullTarget;
        current.airborne = airborne;
        current.height = shot.anchor.z - target->GetPosition().z;
        current.arrival = shot.start + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(shot.launch + shot.tEnd));
    }

    void Tick()
    {
        if (!current.serial && !recall.serial) return;
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || player->IsDead(true)) {
            Reset();
            return;
        }
        const auto now = Clock::now();
        TickRecall(player, now);
        if (!current.serial) return;
        auto* target = current.target.get();
        if (!HookContact::Active(current.serial) || !Valid(player, target)) {
            current = {};
            return;
        }
        if (current.started == Clock::time_point{}) {
            if (now < current.arrival) return;
            if (now - current.arrival > 240ms) {
                if (Settings::hookLog) logger::info("[牵引 #{}] 无有效回执，取消牵引", current.serial);
                current = {};
                return;
            }
            if (!HookContact::Confirmed(current.serial)) return;
            // 自拉沿用出膛时的时钟、距离和速度。空中仍然只拉自己，保留原有跳跃和转向。
            if (!current.pullTarget) {
                HookPull::Begin(player, current.shot, current.airborne);
                current = {};
                return;
            }
            const auto contact = current.shot.anchor - RE::NiPoint3(0, 0, current.height);
            if (!Begin(current, player, current.spell, now, contact, false)) {
                current = {};
                return;
            }
        }
        if (!Advance(current, current.serial, now)) current = {};
    }

    bool Anchor(std::uint32_t serial, RE::NiPoint3& out)
    {
        if (serial != current.serial || !current.target || current.started == Clock::time_point{}) return false;
        out = current.target->GetPosition() + RE::NiPoint3(0, 0, current.height);
        return true;
    }
}
