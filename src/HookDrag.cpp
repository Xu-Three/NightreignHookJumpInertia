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
        struct State
        {
            std::uint32_t serial{};
            RE::NiPointer<RE::Actor> target;
            RE::SpellItem* spell{};
            HookAim::Shot shot;
            bool pullTarget{}, airborne{};
            float height{};
            RE::NiPoint3 from{}, to{}, lastPlaced{};
            Clock::time_point arrival{}, started{};
        };
        State current;

        bool Begin(RE::PlayerCharacter* player, RE::Actor* target, Clock::time_point now)
        {
            const auto pp = player->GetPosition(), tp = target->GetPosition();
            const RE::NiPoint3 flat{ tp.x - pp.x, tp.y - pp.y, 0.0f };
            const float distance = flat.Length();
            const float stop = Settings::pullStopGap;
            const auto currentAnchor = tp + RE::NiPoint3(0, 0, current.height);
            // 目标已经离开锚点或切换地块，不能从新位置把它抓回来。
            const float drift = (currentAnchor - current.shot.anchor).Length();
            if (!std::isfinite(drift) || drift > maxDrift || !std::isfinite(distance) ||
                distance > Settings::targetMaxRange + 40.f || target->IsBlocking()) return false;
            if (current.spell) {
                if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
                    caster->CastSpellImmediate(current.spell, false, target, 1.0f, false, 0.0f, player);
                }
            }
            if (distance <= stop + 1.f) return false;
            current.from = current.lastPlaced = tp;
            current.to = { pp.x + flat.x * stop / distance, pp.y + flat.y * stop / distance, tp.z };
            current.started = now;
            if (Settings::hookLog) {
                logger::info("[牵引 #{}] 抵达后 {} ms 开始，距离 {:.0f} → {:.0f}，时长 {:.2f}",
                    current.serial, std::chrono::duration_cast<std::chrono::milliseconds>(now - current.arrival).count(),
                    distance, stop, Settings::dragDuration);
            }
            return true;
        }
    }

    void Reset() { current = {}; }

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

    void Schedule(const HookAim::Shot& shot, RE::Actor* target, RE::SpellItem* spell, bool pullTarget, bool airborne)
    {
        if (!target || !shot.hit || !shot.serial) return;
        current = {};
        current.serial = shot.serial;
        current.target.reset(target);
        current.spell = spell;
        current.shot = shot;
        current.pullTarget = pullTarget;
        current.airborne = airborne;
        current.height = shot.anchor.z - target->GetPosition().z;
        current.arrival = shot.start + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(shot.launch + shot.tEnd));
        HookContact::Expect(shot.serial, target->GetFormID());
    }

    void Tick()
    {
        if (!current.serial) return;
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* target = current.target.get();
        const auto now = Clock::now();
        if (!HookContact::Active(current.serial) || !player || !target || player->IsDead(true) ||
            target->IsDead(true) || target->IsDisabled() || !target->Get3D() ||
            (player->GetParentCell() != target->GetParentCell() &&
             (!player->GetWorldspace() || player->GetWorldspace() != target->GetWorldspace()))) {
            Reset();
            return;
        }
        if (current.started == Clock::time_point{}) {
            if (now < current.arrival) return;
            if (now - current.arrival > 240ms) {
                if (Settings::hookLog) logger::info("[牵引 #{}] 无有效回执，取消牵引", current.serial);
                Reset();
                return;
            }
            if (!HookContact::Confirmed(current.serial, current.pullTarget)) return;
            // 自拉沿用出膛时的时钟、距离和速度。空中仍然只拉自己，保留原有跳跃和转向。
            if (!current.pullTarget) {
                HookPull::Begin(player, current.shot, current.airborne);
                Reset();
                return;
            }
            if (!Begin(player, target, now)) {
                Reset();
                return;
            }
        }
        // 远距离牵引一帧也能移动上百单位。只检查上次写入后目标自身的偏移。
        const float drift = (target->GetPosition() - current.lastPlaced).Length();
        if (!std::isfinite(drift) || drift > maxDrift) {
            if (Settings::hookLog) logger::info("[牵引 #{}] 目标已离开上次落点 {:.1f}，停止牵引", current.serial, drift);
            Reset();
            return;
        }
        const float elapsed = std::chrono::duration<float>(now - current.started).count();
        const float u = Settings::dragDuration > 0 ? std::clamp(elapsed / Settings::dragDuration, 0.f, 1.f) : 1.f;
        const float blend = u * u * (3.f - 2.f * u);
        current.lastPlaced = current.from + (current.to - current.from) * blend;
        target->SetPosition(current.lastPlaced, true);
        if (u >= 1.f) Reset();
    }

    bool Anchor(std::uint32_t serial, RE::NiPoint3& out)
    {
        if (serial != current.serial || !current.target || current.started == Clock::time_point{}) return false;
        out = current.target->GetPosition() + RE::NiPoint3(0, 0, current.height);
        return true;
    }
}
