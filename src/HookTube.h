#pragma once
#include "HookRope.h"
#include "HookPose.h"

// 每个环的 +Y 顺着中心线，X/Z 决定截面。在首环跨帧、其余环沿绳传递滚转。
namespace HookTube
{
    struct Pose
    {
        std::array<HookRope::Matrix, HookRope::samples> rings{};
        HookRope::Point center{};
        float radius = 0;
    };

    inline bool Solve(const HookRope::Output& curve, float scale, HookRope::Matrix seed, Pose& pose)
    {
        if (!(scale > 0 && scale <= 10 && curve.arc >= 1 && curve.arc < 100000)) return false;
        const auto& p = curve.points;
        pose.center = (p.front() + p.back()) * 0.5f;
        float extent = 0;
        HookRope::Point direction = HookPose::Col(seed, 1);
        for (int i = 0; i < HookRope::samples; ++i) {
            const float distance = (p[i] - pose.center).Length();
            if (!std::isfinite(distance) || distance > 100000) return false;
            extent = (std::max)(extent, distance);
            auto left = i ? p[i] - p[i-1] : HookRope::Point{};
            auto right = i+1 < HookRope::samples ? p[i+1] - p[i] : HookRope::Point{};
            const bool a = left.Length() > 0.0001f, b = right.Length() > 0.0001f;
            if (a) left = HookPose::Normalize(left);
            if (b) right = HookPose::Normalize(right);
            if (a || b) {
                auto d = left + right;
                direction = d.Length() > 0.001f ? HookPose::Normalize(d) : (b ? right : left);
            }
            const auto turned = HookPose::TurnTo(seed, direction);
            // 对极近反向和重复点也强制正交，避免多帧后截面变扁。
            auto ortho = direction.Cross(HookPose::Col(turned, 2));
            if (!(ortho.Length() > 0.0001f)) return false;
            const auto x = HookPose::Normalize(ortho);
            seed = HookPose::FromCols(x, direction, x.Cross(direction));
            pose.rings[i] = seed;
        }
        pose.radius = extent + 2.0f * scale;
        return true;
    }
}
