#include "PileOrigin.h"
#include "PileFire.h"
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

        struct Surface
        {
            RE::bhkWorld* world;
            std::uint32_t filter;
            float scale;

            bool Probe(const Point& from, const Point& to, Point& hit, float& normalZ) const
            {
                if ((to - from).Length() < .01f) return false;
                RE::bhkPickData pick;
                pick.rayInput.from = RE::hkVector4(from.x * scale, from.y * scale, from.z * scale, 0.f);
                pick.rayInput.to = RE::hkVector4(to.x * scale, to.y * scale, to.z * scale, 0.f);
                pick.rayInput.filterInfo.filter = filter;
                RE::BSReadLockGuard guard(world->worldLock);
                world->PickObject(pick);
                const auto& result = pick.rayOutput;
                if (!result.HasHit() || !result.rootCollidable || !(result.hitFraction >= 0 && result.hitFraction < 1)) return false;
                // 避免把人物、临时物件的高度当作地面。
                using L = RE::COL_LAYER;
                switch (result.rootCollidable->GetCollisionLayer()) {
                case L::kStatic:
                case L::kAnimStatic:
                case L::kTrees:
                case L::kTerrain:
                case L::kGround:
                case L::kStairHelper:
                    break;
                default:
                    return false;
                }
                hit = from + (to - from) * result.hitFraction;
                float n[4];
                _mm_storeu_ps(n, result.normal.quad);
                normalZ = n[2];
                return std::isfinite(normalZ);
            }
        };

        Point Resolve(RE::Actor* actor, Point start)
        {
            const Point foot = actor->GetPosition();
            if (!Valid(foot) || !Valid(start) || (start - foot).Length() > 300.f) return start;
            auto* cell = actor->GetParentCell();
            auto* world = cell ? cell->GetbhkWorld() : nullptr;
            if (!world) return start;
            RE::CFilter filter{};
            actor->GetCollisionFilterInfo(filter);
            const Surface scene{ world, (filter.filter & 0xffff0000u) | static_cast<std::uint32_t>(RE::COL_LAYER::kLOS),
                RE::bhkWorld::GetWorldScale() };
            const Point chest = foot + Point(0, 0, 83);
            auto end = start;
            Point hit;
            float normalZ;
            if (scene.Probe(chest, start, hit, normalZ) && normalZ < .52f) {
                const auto retreat = chest - hit;
                end = hit + retreat * (std::min)(1.f, 26.f / (std::max)(1.f, retreat.Length()));
            }
            // 斜木构可能只挡住桩口下方。给会下落的地火留出通向地板的空间。
            if (end.z > foot.z + 42.f && scene.Probe(end, { end.x, end.y, foot.z - 24.f }, hit, normalZ) &&
                hit.z > foot.z + 18.f && hit.z < end.z - 2.f && normalZ < .78f) {
                const Point retreat{ foot.x - end.x, foot.y - end.y, 0.f };
                end += retreat * (std::min)(.85f, 18.f / (std::max)(1.f, retreat.Length()));
            }
            if (scene.Probe({ end.x, end.y, start.z + 84.f }, { end.x, end.y, start.z - 26.f }, hit, normalZ) &&
                normalZ > .52f && end.z < hit.z + 16.f && hit.z < foot.z + 64.f) {
                end.z = hit.z + 16.f;
            }
            return end;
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

        // 兼容旧 ESP 或缺少主循环回调的安装。新载体投送后不得再补发原法术。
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
