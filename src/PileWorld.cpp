#include "PileWorld.h"

namespace PileSurface
{
    World::World(RE::Actor* actor)
    {
        auto* cell = actor ? actor->GetParentCell() : nullptr;
        world = cell ? cell->GetbhkWorld() : nullptr;
        if (!world) return;
        RE::CFilter info{};
        actor->GetCollisionFilterInfo(info);
        filter = (info.filter & 0xffff0000u) | static_cast<std::uint32_t>(RE::COL_LAYER::kLOS);
        scale = RE::bhkWorld::GetWorldScale();
    }

    bool World::Pick(Point from, Point to, Hit& out) const
    {
        const auto delta = to - from;
        const float length = delta.Length();
        if (!Ready() || !std::isfinite(length) || length < .01f) return false;
        RE::BSReadLockGuard guard(world->worldLock);
        for (int pass = 0; pass < 8; ++pass) {
            RE::bhkPickData pick;
            pick.rayInput.from = RE::hkVector4(from.x * scale, from.y * scale, from.z * scale, 0.f);
            pick.rayInput.to = RE::hkVector4(to.x * scale, to.y * scale, to.z * scale, 0.f);
            pick.rayInput.filterInfo.filter = filter;
            world->PickObject(pick);
            const auto& r = pick.rayOutput;
            if (!r.HasHit() || !r.rootCollidable || !(r.hitFraction >= 0.f && r.hitFraction <= 1.f)) return false;
            const Point pos = from + (to - from) * r.hitFraction;
            using Layer = RE::COL_LAYER;
            switch (r.rootCollidable->GetCollisionLayer()) {
            case Layer::kStatic:
            case Layer::kAnimStatic:
            case Layer::kTerrain:
            case Layer::kGround:
            case Layer::kStairHelper:
            case Layer::kTrees:
                break;
            default:
                // 拾取到人物或临时物体时，继续检查其后的场景，绝不把火附在人身上。
                if ((to - pos).Length() < 2.f) return false;
                from = pos + delta * (1.5f / length);
                continue;
            }
            float values[4];
            _mm_storeu_ps(values, r.normal.quad);
            Point n{ values[0], values[1], values[2] };
            const float mag = n.Length();
            if (!std::isfinite(mag) || mag < .5f) return false;
            out = { pos, n / (n.Dot(delta) > 0 ? -mag : mag) };
            return true;
        }
        return false;
    }
}
