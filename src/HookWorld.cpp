#include "HookTrajectory.h"
#include "Settings.h"

namespace HookTrajectory
{
    // 镜头位置与前方：镜头根节点的 X / Y 列哪个更朝向角色（三人称镜头在角色身后），哪个就是前方。
    bool Camera(RE::PlayerCharacter* a_player, RE::NiPoint3& a_pos, RE::NiPoint3& a_fwd)
    {
        auto* cam = RE::PlayerCamera::GetSingleton();
        if (!cam || !cam->cameraRoot) {
            return false;
        }
        const auto& w = cam->cameraRoot->world;
        a_pos = w.translate;
        const RE::NiPoint3 col[2] = { { w.rotate.entry[0][0], w.rotate.entry[1][0], w.rotate.entry[2][0] },
            { w.rotate.entry[0][1], w.rotate.entry[1][1], w.rotate.entry[2][1] } };
        auto to = a_player->GetPosition() + RE::NiPoint3(0.0f, 0.0f, 100.0f) - a_pos;
        int axis = 1;
        if (to.Length() > 60.0f) {
            to = Normalize(to);
            axis = col[0].Dot(to) > col[1].Dot(to) ? 0 : 1;
        }
        static int previousAxis = -1;
        if (axis != previousAxis && Settings::hookLog) {
            previousAxis = axis;
            logger::info("[钩爪] 镜头前方 = 镜头根节点局部 {} 轴", axis == 0 ? "X" : "Y");
        }
        a_fwd = Normalize(col[axis]);
        return true;
    }

    // 按当前镜头投影反推从画面中心到瞄点的射线偏角。只在地面自由预瞄时避开后脑，
    // 不改镜头、视野角、短按方向或锁定目标。预览和出膛共用这条射线。
    void SightRay(const RE::NiPoint3& pos, RE::NiPoint3& fwd)
    {
        auto* cam = RE::PlayerCamera::GetSingleton();
        if (!cam || !cam->cameraRoot) return;
        const auto& rot = cam->cameraRoot->world.rotate;
        const RE::NiPoint3 up{ rot.entry[0][2], rot.entry[1][2], rot.entry[2][2] };
        for (const auto& child : cam->cameraRoot->GetChildren()) {
            auto* lens = netimmerse_cast<RE::NiCamera*>(child.get());
            if (!lens) continue;
            float x{}, y{}, z{};
            const auto pt = pos + (fwd + up * .1f) * 500.f;
            if (lens->WorldPtToScreenPt3(pt, x, y, z, .0001f) && y > .52f && y < 1.f)
                fwd = Normalize(fwd + up * (.1f * (.5f - HookAim::SightHeight(fwd.z)) / (y - .5f)));
            break;
        }
    }

    Hit Raycast(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_from, const RE::NiPoint3& a_to)
    {
        Hit out;
        auto* cell = a_player->GetParentCell();
        auto* world = cell ? cell->GetbhkWorld() : nullptr;
        if (!world) {
            return out;
        }
        const float k = RE::bhkWorld::GetWorldScale();
        RE::bhkPickData pick;
        pick.rayInput.from = RE::hkVector4(a_from.x * k, a_from.y * k, a_from.z * k, 0.0f);
        pick.rayInput.to = RE::hkVector4(a_to.x * k, a_to.y * k, a_to.z * k, 0.0f);
        RE::CFilter filter{};
        a_player->GetCollisionFilterInfo(filter);
        // 高 16 位 = 玩家的碰撞组（同组不相撞 → 射线忽略玩家自己），低 7 位 = LOS 层
        pick.rayInput.filterInfo.filter = (filter.filter & 0xFFFF0000u) | static_cast<std::uint32_t>(RE::COL_LAYER::kLOS);
        // 碰撞对象的层信息也必须在世界读锁内取出。
        RE::BSReadLockGuard lock(world->worldLock);
        world->PickObject(pick);
        auto& hit = pick.rayOutput;
        if (!hit.HasHit() || !hit.rootCollidable || !(hit.hitFraction >= 0.f && hit.hitFraction <= 1.f)) {
            return out;
        }
        out.hit = true;
        out.fraction = hit.hitFraction;
        out.point = a_from + (a_to - a_from) * out.fraction;
        out.layer = static_cast<int>(hit.rootCollidable->GetCollisionLayer());
        return out;
    }
}
