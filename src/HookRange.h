#pragma once
#include <algorithm>
#include <cmath>

// 所有距离均为游戏水平单位。自由钩不以敌人的停距计算，也不把墙后设为瞬移点。
namespace HookRange
{
    inline float Ratio(float distance, float reach)
    {
        return std::clamp(distance / (std::max)(reach, 1.f), 0.f, 1.f);
    }

    inline float Distance(float distance, float reach)
    {
        // 近处按距离收敛，远端保留 5.2.0 的 1375 行程。中间不分档。
        const float u = Ratio(distance, reach);
        return (std::min)(1375.f, distance * (1.08f + .17f * u));
    }

    // 地形近钩在约 20 帧开始加速。飞行用时包含高度差，远钩渐变回常规时间。
    // 使用实际出膛时刻，挂接迟到和下坠补判都不能先于爪头拉走角色。
    inline float TerrainStart(float nearStart, float normal, float launch, float flight)
    {
        const float u = std::clamp((flight - .07f) / .17f, 0.f, 1.f);
        const float first = (std::min)(nearStart, normal);
        const float pose = first + (normal - first) * u * u * (3.f - 2.f * u);
        return (std::max)(pose, launch + flight + .02f);
    }

    inline float Duration(float distance, float minimum, float maximum, float nominal)
    {
        // 平滑起步需要预留加速段，近处仍有时间做出拉动姿势。
        return (std::min)(maximum, minimum + distance / ((std::max)(nominal, 1.f) * 1.25f));
    }

    inline float Speed(float distance, float remaining, float duration, float travel)
    {
        // 对原动作前冲、匀速、滑停的包络积分，用剩余行程校正物理步误差。
        // 碰墙时不积攒追赶速度，越过终点也不会反向追赶。
        constexpr float ramp = .22f, tail = .45f;
        const float u = std::clamp(remaining / duration, 0.f, 1.f);
        const float k = (std::min)({ 1.f, u / tail, (1.f - u) / ramp });
        const float area = u < tail ? .5f * u * u / tail :
            u <= 1.f - ramp ? u - .5f * tail :
            1.f - .5f * (ramp + tail) - .5f * (1.f - u) * (1.f - u) / ramp;
        const float top = travel / (duration * (1.f - .5f * (ramp + tail)));
        return k * (std::min)(1.12f * top, distance / (std::max)(.001f, duration * area));
    }

    inline float Jump(float speed, float normal)
    {
        // 保留早起跳的基础前冲。仅将运动中的水平余速部分带入，限制贴墙和晚跳的再加速。
        const float carry = std::clamp(speed / (std::max)(1.f, normal), 0.f, 1.8f);
        return normal * (.78f + .25f * carry);
    }

    struct Recall { float release, back; };

    inline Recall Schedule(bool enemy, bool hit, float distance, float reach, float arrival, float release, float back)
    {
        const float u = Ratio(distance, reach);
        const float desired = enemy ? .73f : hit ? .76f + (release - .76f) * u : release;
        const float first = (std::max)(arrival + (enemy ? .35f : .085f), (std::min)(desired, release));
        const float span = enemy ? .27f : (std::max)(.08f, back - release);
        return { first, first + span };
    }
}
