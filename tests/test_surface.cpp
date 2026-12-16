// 独立模拟平面与遮挡，直接编译插件实际用的取样代码。
#include "geometry_stub.h"
#include "PileSurface.cpp"
#include <limits>

#ifdef NDEBUG
#error 必须启用测试断言
#endif

using namespace PileSurface;
struct Planes final : Scene
{
    float wallY = 9999;
    float slope = 0;
    bool floor = true;
    bool stairs = false;
    bool Pick(Point a, Point b, Hit& out) const override
    {
        Point d = b - a;
        float nearest = 2.f;
        auto plane = [&](float limit, Point n, int step = 0) {
            const float dot = d.Dot(n);
            if (std::abs(dot) < .0001f) return;
            const float t = (limit - a.Dot(n)) / dot;
            if (t < 0 || t > 1 || t >= nearest) return;
            const auto pos = a + d * t;
            if (step && (step == 1 ? pos.x >= 30.f : pos.x < 30.f)) return;
            nearest = t;
            out = { pos, n / (dot < 0 ? n.Length() : -n.Length()) };
        };
        plane(-wallY, { 0, -1, 0 });
        if (floor) {
            if (stairs) {
                plane(0, { 0, 0, 1 }, 1);
                plane(22, { 0, 0, 1 }, 2);
            } else {
                plane(0, { -slope, 0, 1 });
            }
        }
        return nearest <= 1.f;
    }
};

int main()
{
    Planes map;
    const Point forward{ 0, 1, 0 };
    auto flat = Sample(map, {}, { 0, 50, 75 }, forward, Mode::Ground);
    assert(flat.count == 11 && !flat.wall && flat.points[0].pos.y == 50);
    assert(Touches(map, flat, { 0, 50, 0 }, 120));
    assert(Touches(map, flat, { 145, 50, 0 }, 120));
    assert(!Touches(map, flat, { 150, 50, 0 }, 120));
    assert(!Touches(map, flat, { 0, 50, 90 }, 120));
    auto air = Sample(map, { 0, 0, 850 }, { 0, 60, 885 }, forward, Mode::Air);
    assert(air.count == 11 && air.points[0].pos.Length() < .001f);
    assert(Delay(Mode::Air) == .2f && Delay(Mode::Charged) > Delay(Mode::Ground));
    const Point origin{ 0, 100, 83 };
    assert(Origin(map, {}, origin).y == 100.f);
    assert(std::abs(Origin(map, {}, { 0, 50, -10 }).z - 16.f) < .0001f);
    map.wallY = 70;
    assert(std::abs(Origin(map, {}, origin).y - 44.f) < .0001f);
    assert(Reachable(map, {}, { 0, 62, 83 }, { 0, 60, 0 }, 140));
    assert(!Reachable(map, {}, { 0, 78, 83 }, { 0, 60, 0 }, 140));
    assert(!Reachable(map, {}, { 0, 62, 83 }, { 0, 81, 0 }, 140));
    assert(!Reachable(map, {}, { 0, 62, -4 }, { 0, 62, 0 }, 140));
    auto wall = Sample(map, {}, { 0, 42, 91 }, forward, Mode::Charged);
    assert(wall.wall && wall.count >= 6 && wall.points[0].normal.y < -.99f);
    for (std::size_t i = 0; i < wall.count; ++i) {
        assert(wall.points[i].pos.y <= 70.01f && wall.points[i].pos.z >= -.01f);
    }
    assert(Touches(map, wall, { 0, 50, 0 }, 150));
    assert(!Touches(map, wall, { 0, 74, 0 }, 150));
    auto edge = Sample(map, { 0, 0, 350 }, { 0, 51, 420 }, forward, Mode::Air);
    assert(!edge.wall && edge.points[0].pos.Length() < .001f);
    for (std::size_t i = 0; i < edge.count; ++i) assert(edge.points[i].pos.y <= 70.01f);
    map.wallY = 9999;
    map.stairs = true;
    auto stairs = Sample(map, {}, { 0, 50, 75 }, forward, Mode::Ground);
    assert(stairs.count >= 6);
    int high = 0;
    for (std::size_t i = 0; i < stairs.count; ++i) {
        auto p = stairs.points[i].pos;
        assert(std::abs(p.z - (p.x >= 30 ? 22.f : 0.f)) < .001f);
        if (p.z > 10.f) ++high;
    }
    assert(high > 0);
    map.stairs = false;
    int cases = 0;
    for (int i = -8; i <= 8; ++i) {
        map.slope = i * .1f;
        for (float z : { 0.f, 12.f, 70.f, 1200.f }) {
            const auto p = Sample(map, { 0, 0, z }, { 0, 50, z + 30 }, forward, Mode::Air);
            assert(p.count == 11);
            for (std::size_t j = 0; j < p.count; ++j) {
                const auto& h = p.points[j];
                assert(std::abs(h.pos.z - h.pos.x * map.slope) < .002f);
                const auto m = Axes(h.normal);
                auto normal = m * Point{ 0, 0, 1 };
                assert((normal - h.normal).Length() < .001f);
                assert(std::abs((m * forward).Dot(normal)) < .001f);
            }
            ++cases;
        }
    }
    map.floor = false;
    assert(!Sample(map, {}, { 0, 50, 70 }, forward, Mode::Ground).count);
    assert(!Sample(map, {}, { 0, std::numeric_limits<float>::infinity(), 0 }, forward, Mode::Air).count);
    std::printf("surface: %d slopes, ground/air/wall/stairs, reach, occlusion and void OK\n", cases);
}
