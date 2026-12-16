#include "PileOrigin.h"
#include "PileFire.h"
#include "PileWorld.h"
#include "Settings.h"

// 爆心沿用动作中的左手魔法节点。只在临墙、跨斜板或扎入地面时调整这一次施法的取点。
namespace PileOrigin
{
    namespace
    {
        using Point = RE::NiPoint3;
        bool Valid(const Point& p)
        {
            return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
        }

        Point Resolve(RE::Actor* actor, Point start)
        {
            const auto foot = actor->GetPosition();
            if (!Valid(foot) || !Valid(start) || (start - foot).SqrLength() > 300.f * 300.f) return start;
            const PileSurface::World scene(actor);
            return scene.Ready() ? PileSurface::Origin(scene, foot, start) : start;
        }
    }

    bool Cast(RE::StaticFunctionTag*, RE::Actor* actor, RE::SpellItem* spell)
    {
        if (!actor || actor != RE::PlayerCharacter::GetSingleton() || !spell) return false;
        auto* dh = RE::TESDataHandler::GetSingleton();
        if (!dh || (spell != dh->LookupForm<RE::SpellItem>(0x8B2, "NightreignWylderSkills.esp") &&
                    spell != dh->LookupForm<RE::SpellItem>(0x8B3, "NightreignWylderSkills.esp"))) return false;
        auto* caster = actor->GetMagicCaster(RE::MagicSystem::CastingSource::kLeftHand);
        RE::NiPointer<RE::NiNode> node{ caster ? caster->GetMagicNode() : nullptr };
        if (!node || node->name != "NPC L MagicNode [LMag]"sv) return false;
        const Point old = node->world.translate;
        const Point pos = Resolve(actor, old);
        if (!Valid(pos)) return false;
        if (PileFire::Start(actor, spell, pos,
                spell == dh->LookupForm<RE::SpellItem>(0x8B3, "NightreignWylderSkills.esp"))) return true;

        // 仅为旧 ESP 保留左手施放。新版本已处理的击发不再二次投送。
        const bool moved = (pos - old).Length() >= .01f;
        if (Settings::hookLog) {
            logger::info("[桩柱] {:08X} 桩口 ({:.1f}, {:.1f}, {:.1f}) → ({:.1f}, {:.1f}, {:.1f})，角色高 {:.1f}",
                spell->GetFormID(), old.x, old.y, old.z, pos.x, pos.y, pos.z, actor->GetPosition().z);
        }
        // 非 tasklet 的同步原生函数。与 CastEx 相同的施法器、归属与空目标，不额外补一发。
        if (moved) node->world.translate = pos;
        caster->CastSpellImmediate(spell, false, nullptr, 1.f, false, 0.f, actor);
        if (moved && node->world.translate == pos) node->world.translate = old;
        return true;
    }
}
