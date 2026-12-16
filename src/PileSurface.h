#pragma once
#include <array>
#include <cstdint>

// 只在击发时取世界坐标。后撤、转身和下一招均不能带走先前的火。
namespace PileSurface
{
    using Point = RE::NiPoint3;
    struct Hit
    {
        Point pos{};
        Point normal{};  // 单位向量，指向可活动空间
    };

    struct Scene
    {
        virtual bool Pick(Point from, Point to, Hit& out) const = 0;
    protected:
        ~Scene() = default;
    };

    struct Plan
    {
        std::array<Hit, 12> points{};
        std::size_t count = 0;
        bool wall = false;
        void Add(const Hit& hit);
    };

    enum class Mode { Ground, Charged, Air };

    constexpr float Delay(Mode mode)
    {
        return mode == Mode::Air ? .200f : (mode == Mode::Charged ? .36667f : .16667f);
    }

    constexpr float lifetime = 10.f;
    constexpr float interval = .10f;  // 接触检测。伤害按角色单独间隔一秒。
    constexpr float reach = 149.33333f;  // 7 英尺。分片以后仍限制总范围
    constexpr float patchRadius = 64.f;   // 原版单片火墙半径 3 英尺

    Point Origin(const Scene& scene, Point foot, Point start);
    bool Reachable(const Scene& scene, Point foot, Point contact, Point target, float height);
    Plan Sample(const Scene& scene, Point foot, Point muzzle, Point forward, Mode mode);
    RE::NiMatrix3 Axes(Point normal);
    bool Touches(const Scene& scene, const Plan& plan, Point foot, float height);
}
