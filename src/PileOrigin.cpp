#include "PileOrigin.h"
#include "Settings.h"

// 爆心沿用动作中的左手魔法节点。只在临墙、跨斜板或扎入地面时调整这一次施法的取点。
namespace PileOrigin
{
    namespace
    {
        using Point = RE::NiPoint3;
        constexpr float chestHeight = 83.f;

        bool Valid(const Point& p)
        {
            return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
        }

        struct Surface
        {
            RE::bhkWorld* world;
            std::uint32_t filter;
            float scale;

            bool Probe(const Point& from, const Point& to, Point& hit, Point& normal) const
            {
                if ((to - from).Length() < .01f) return false;
                RE::bhkPickData pick;
                pick.rayInput.from = RE::hkVector4(from.x * scale, from.y * scale, from.z * scale, 0.f);
                pick.rayInput.to = RE::hkVector4(to.x * scale, to.y * scale, to.z * scale, 0.f);
                pick.rayInput.filterInfo.filter = filter;
                RE::BSReadLockGuard guard(world->worldLock);
                world->PickObject(pick);
                const auto& result = pick.rayOutput;
                if (!result.HasHit() || !(result.hitFraction >= 0 && result.hitFraction < 1)) return false;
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
                normal = { n[0], n[1], n[2] };
                return Valid(normal);
            }
        };

        // 近墙向下击发时，沿斜射线退回会把桩口抬到腰间。只横移仍可能留下延迟触发的符文。
        // 从原动作的高度和水平伸距选点，确认到墙面、墙角及地面都有空间。只施法一次。
        Point BesideWall(const Surface& scene, Point chest, Point start, Point end, Point wall)
        {
            Point outward{ wall.x, wall.y, 0.f };
            const float len = outward.Length();
            if (len < .01f) return end;
            outward = outward * (1.f / len);
            const Point base{ chest.x, chest.y, start.z };
            const auto arm = start - base;
            const float reach = std::clamp(arm.Length(), 32.f, 60.f);
            Point side{ outward.y, -outward.x, 0.f };
            if (arm.x * side.x + arm.y * side.y < 0.f) side = side * -1.f;
            // 优先沿墙。正对斜面时，向外转过一个角度让开墙体。两侧都被挡住才退到身后。
            for (const auto& direction : { side, side * -1.f, side * .8f + outward * .6f,
                                           side * -.8f + outward * .6f, outward }) {
                auto candidate = base + direction * reach;
                Point hit, normal;
                const Point above{ candidate.x, candidate.y, start.z + 84.f };
                const Point below{ candidate.x, candidate.y, start.z - 26.f };
                if (scene.Probe(above, below, hit, normal)) {
                    if (normal.z <= .52f || hit.z > chest.z - chestHeight + 18.f) continue;
                    candidate.z = (std::max)(candidate.z, hit.z + 16.f);
                }
                const auto ray = candidate - chest;
                if (scene.Probe(chest, candidate + ray * (10.f / ray.Length()), hit, normal)) continue;
                if (scene.Probe(candidate, candidate - outward * 36.f, hit, normal)) continue;
                return candidate;
            }
            return chest;
        }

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
            const Point chest = foot + Point(0, 0, chestHeight);
            auto end = start;
            Point hit, normal, wall;
            const bool blocked = scene.Probe(chest, start, hit, wall) && wall.z < .52f;
            if (blocked) {
                const auto retreat = chest - hit;
                end = hit + retreat * (std::min)(1.f, 26.f / (std::max)(1.f, retreat.Length()));
            }
            // 斜木构可能只挡住桩口下方。给会下落的地火留出通向地板的空间。
            if (end.z > foot.z + 42.f && scene.Probe(end, { end.x, end.y, foot.z - 24.f }, hit, normal) &&
                hit.z > foot.z + 18.f && hit.z < end.z - 2.f && normal.z < .78f) {
                const Point retreat{ foot.x - end.x, foot.y - end.y, 0.f };
                end += retreat * (std::min)(.85f, 18.f / (std::max)(1.f, retreat.Length()));
            }
            if (scene.Probe({ end.x, end.y, start.z + 84.f }, { end.x, end.y, start.z - 26.f }, hit, normal) &&
                normal.z > .52f && end.z < hit.z + 16.f && hit.z < foot.z + 64.f) {
                end.z = hit.z + 16.f;
            }
            if (blocked && start.z < foot.z + 16.f && end.z <= chest.z &&
                Point{ end.x - foot.x, end.y - foot.y, 0.f }.Length() < 28.f) {
                return BesideWall(scene, chest, start, end, wall);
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
