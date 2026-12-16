#include "PileSurface.h"
#include <algorithm>
#include <cmath>

namespace PileSurface
{
    namespace
    {
        const Point up{ 0, 0, 1 };
        constexpr float tau = 6.28318530718f;

        bool Valid(const Point& p)
        {
            return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
        }

        Point Unit(Point p)
        {
            const float len = p.Length();
            return len > .0001f ? p / len : Point{ 1, 0, 0 };
        }

        Point Tangent(Point n)
        {
            return std::abs(n.z) > .999f ? Unit(Point{ 1, 0, -n.x / n.z }) : Unit(up.Cross(n));
        }

        bool Floor(const Scene& scene, Point from, float depth, Hit& hit)
        {
            return scene.Pick(from, from - up * depth, hit) && hit.normal.z > .35f;
        }

        bool Visible(const Scene& scene, Point a, Point b)
        {
            Hit block;
            return (a - b).SqrLength() < 1.f || !scene.Pick(a, b, block) || (block.pos - b).SqrLength() < 1.f;
        }

        // 先走到本侧的采样起点，遇到凸起或墙就截住，禁止在墙背后继续向下铺。
        void Stamp(const Scene& scene, const Hit& center, Point offset, Plan& out)
        {
            const Point lift = center.normal * 42.f;
            const Point start = center.pos + lift;
            const Point end = start + offset;
            Hit hit;
            if (!scene.Pick(start, end, hit) && !scene.Pick(end, end - center.normal * 105.f, hit)) return;
            if (hit.normal.z < -.2f || (hit.pos - center.pos).SqrLength() > 115.f * 115.f) return;
            if (!Visible(scene, start, hit.pos + hit.normal * 4.f)) return;
            out.Add(hit);
        }
    }

    RE::NiMatrix3 Axes(Point n)
    {
        const auto x = Tangent(n);
        const auto y = n.Cross(x);
        RE::NiMatrix3 result;
        for (int i = 0; i < 3; ++i) {
            result.entry[i][0] = x[i];
            result.entry[i][1] = y[i];
            result.entry[i][2] = n[i];
        }
        return result;
    }

    void Plan::Add(const Hit& hit)
    {
        if (count >= points.size() || !Valid(hit.pos) || !Valid(hit.normal) ||
            std::abs(hit.normal.SqrLength() - 1.f) > .01f) return;
        for (std::size_t i = 0; i < count; ++i) {
            if ((points[i].pos - hit.pos).SqrLength() < 34.f * 34.f) return;
        }
        points[count++] = hit;
    }

    Point Origin(const Scene& scene, Point foot, Point start)
    {
        const Point chest = foot + Point(0, 0, 83);
        auto end = start;
        Hit hit;
        if (scene.Pick(chest, start, hit) && hit.normal.z < .52f) {
            const auto retreat = chest - hit.pos;
            end = hit.pos + retreat * (std::min)(1.f, 26.f / (std::max)(1.f, retreat.Length()));
        }
        // 斜木构可能只挡住桩口下方。给会下落的地火留出通向地板的空间。
        if (end.z > foot.z + 42.f && scene.Pick(end, { end.x, end.y, foot.z - 24.f }, hit) &&
            hit.pos.z > foot.z + 18.f && hit.pos.z < end.z - 2.f && hit.normal.z < .78f) {
            const Point retreat{ foot.x - end.x, foot.y - end.y, 0.f };
            end = end + retreat * (std::min)(.85f, 18.f / (std::max)(1.f, retreat.Length()));
        }
        if (scene.Pick({ end.x, end.y, start.z + 84.f }, { end.x, end.y, start.z - 26.f }, hit) &&
            hit.normal.z > .52f && end.z < hit.pos.z + 16.f && hit.pos.z < foot.z + 64.f) {
            end.z = hit.pos.z + 16.f;
        }
        return end;
    }

    bool Reachable(const Scene& scene, Point foot, Point contact, Point target, float height)
    {
        if (!Valid(foot) || !Valid(contact) || !Valid(target) || !std::isfinite(height)) return false;
        const auto chest = foot + up * 83.f;
        // 既查接触位置，也查受击者同一高度的躯干。贴墙穿模不能绕过遮挡。
        target.z += std::clamp(contact.z - target.z, 8.f, std::clamp(height, 16.f, 260.f));
        return Visible(scene, chest, contact) && Visible(scene, chest, target);
    }

    Plan Sample(const Scene& scene, Point foot, Point muzzle, Point forward, Mode mode)
    {
        Plan out;
        if (!Valid(foot) || !Valid(muzzle) || !Valid(forward)) return out;
        const bool air = mode == Mode::Air;
        const Point chest = foot + up * 82.f;
        Hit face, ground;
        // 只让桩口附近实际挡住出招的表面决定墙面。远处瞄到墙不改变地火。
        const bool wall = scene.Pick(chest, muzzle + forward * 56.f, face) &&
            std::abs(face.normal.z) < .52f && face.normal.Dot(forward) < -.25f &&
            (face.pos - muzzle).SqrLength() < 80.f * 80.f;
        const auto from = Point{ muzzle.x, muzzle.y, (std::max)(muzzle.z, foot.z + 42.f) };
        const bool atFoot = air || !Visible(scene, chest, from) || !Floor(scene, from, 260.f, ground);
        const bool floor = !atFoot || Floor(scene, foot + up * 42.f, air ? 1800.f : 260.f, ground);
        if (!wall && !floor) return out;
        out.wall = wall && (!air || !floor);
        const auto& center = out.wall ? face : ground;
        out.Add(center);
        if (!out.count) return out;
        const auto x = Tangent(center.normal);
        const auto y = center.normal.Cross(x);
        // 一片中心和一圈分片。每片沿自己的命中面旋转，落空时没有浮空火。
        constexpr float radius = reach - patchRadius;
        constexpr int ring = 10;
        for (int i = 0; i < ring; ++i) {
            const float angle = tau * static_cast<float>(i) / ring;
            Stamp(scene, center, x * (radius * std::cos(angle)) + y * (radius * std::sin(angle)), out);
        }
        if (!out.wall && wall && (face.pos - ground.pos).Length() <= reach &&
            Visible(scene, ground.pos + ground.normal * 24.f, face.pos + face.normal * 4.f)) out.Add(face);
        return out;
    }

    bool Touches(const Scene& scene, const Plan& plan, Point foot, float height)
    {
        if (!plan.count || !Valid(foot) || !std::isfinite(height)) return false;
        // 脚到躯干的竖线与各片的距离，墙面火可以烧到躯干。单个目标只给调用者一个结果。
        const float top = std::clamp(height, 16.f, 260.f);
        auto body = [&](Point p) { return foot + up * std::clamp(p.z - foot.z, 0.f, top); };
        auto center = plan.points[0].pos;
        if ((center - body(center)).SqrLength() > reach * reach) return false;
        for (std::size_t i = 0; i < plan.count; ++i) {
            const auto& hit = plan.points[i];
            auto p = body(hit.pos);
            if ((p - hit.pos).SqrLength() > patchRadius * patchRadius) continue;
            p.z = (std::max)(p.z, foot.z + (std::min)(top, 18.f));
            if ((p - hit.pos).Dot(hit.normal) < -2.f) continue;
            if (Visible(scene, hit.pos + hit.normal * 3.f, p)) return true;
        }
        return false;
    }
}
