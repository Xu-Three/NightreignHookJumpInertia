#pragma once
#include "HookInertia.h"

// 只解算视觉。所有时间相对剪辑起点，源收纳位姿相对当前出绳口和出膛轴。
namespace HookRope
{
    using Point = RE::NiPoint3;
    using Matrix = RE::NiMatrix3;
    constexpr int samples = 65;
    constexpr int longCount = 56;
    constexpr int shortCount = 70;
    using Curve = std::array<Point, samples>;

    struct Input
    {
        Point mouth{}, rest{}, origin{}, anchor{}, tangent{};
        Matrix launcher{};
        float scale = 1, tau = 0, travel = 0, release = 0, span = 0;
        float inertia = 1.0f;
        bool contact = false;
        bool recall = false;
    };

    struct State
    {
        HookInertia::History dynamics{};
        Point lockPos{}, previous{}, velocity{}, initialOffset{};
        Matrix launch{}, last{}, lockRotation{}, transport{};
        float lastTime = 0, reach = 0;
        bool valid = false, released = false;
    };

    struct Output
    {
        Point head{};
        Matrix rotation{};
        Curve points{};
        float arc = 0, deflection = 0;
    };

    struct Layout
    {
        std::array<RE::NiTransform, shortCount> pieces{};
        bool usesShortSegments = false;
        int used = 0;
    };

    bool Load(const char* path);
    void Evaluate(const Input& input, State& state, Output& out);
    void Arrange(const Output& out, bool hasShort, float scale, Layout& layout);
}
