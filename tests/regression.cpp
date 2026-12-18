#include "HookAirProbe.h"
#include "HookCast.h"
#include "HookMotion.h"
#include "HookTrajectory.h"
#include "Settings.h"

#include <cassert>
#include <iostream>
#include <set>

#ifdef NDEBUG
#error 离线回归测试必须启用断言
#endif

using namespace std::chrono_literals;
using Vec = RE::NiPoint3;

namespace
{
    RE::PlayerCharacter player;
    int cameras{}, rays{}, terrain{}, hitAt{};
    bool probing{};
    Vec cameraPos{}, direction{ 0.f, 1.f, 0.f };

    bool Near(float a, float b) { return std::abs(a - b) < .0001f; }
}

namespace HookTrajectory
{
    bool Camera(RE::PlayerCharacter*, Vec& pos, Vec& forward)
    {
        ++cameras;
        pos = cameraPos;
        forward = direction;
        return true;
    }

    void SightRay(const Vec&, Vec& forward)
    {
        forward = Normalize(forward + Vec{ 0.f, 0.f, .14f });
    }

    Hit Raycast(RE::PlayerCharacter*, const Vec& from, const Vec& to)
    {
        ++rays;
        if (!probing) {
            if (rays == hitAt) return { true, from + (to - from) * .5f, .5f, 1 };
            return {};
        }
        assert(from.y == to.y && from.z > to.z);
        const int i = static_cast<int>(std::lround(from.y * Settings::airProbeSteps / Settings::range));
        assert(i >= 1 && i <= Settings::airProbeSteps);
        if (!(terrain & (1 << (i - 1)))) return {};
        return { true, { from.x, from.y, -210.f }, .5f, i };
    }
}

namespace
{
    void Probe()
    {
        // 逐个枚举每个采样点有地面和无地面的所有组合。基准从近到远全查，再筛选。
        probing = true;
        int cases{}, oldRays{}, newRays{};
        for (int n = 1; n <= 8; ++n) {
            Settings::airProbeSteps = n;
            for (float range : { 1.f, 175.f, 200.f, 400.f, 900.f, 1100.f, 1600.f }) {
                Settings::range = Settings::airDropStart = range;
                std::set<float> distances{ 0.f, 1.f, 10.f, range * .549f, range * .55f, range * .551f, range };
                for (int i = 1; i <= n; ++i) distances.insert(std::max(0.f, range * i / n - 100.f));
                for (terrain = 0; terrain < (1 << n); ++terrain) {
                    for (const float current : distances) {
                        float best{};
                        int layer{}, budget{};
                        if (!current || current < range * .55f) {
                            budget = n;
                            for (int i = 1; i <= n; ++i) {
                                if (terrain & (1 << (i - 1))) {
                                    best = range * i / n;
                                    layer = i;
                                }
                            }
                            if (current > 0.f && best < current + 100.f) best = 0.f;
                        }
                        rays = 0;
                        const auto r = HookAirProbe::Probe(&player, {}, { 0.f, 1.f, 0.f }, current);
                        assert(r.rays == rays && rays <= budget);
                        assert(r.ok == (best > 0.f));
                        if (r.ok) {
                            assert(r.layer == layer && r.dist == best && r.anchor.y == best && r.anchor.z == -210.f);
                            assert(r.path.size() == 3 && r.path[1].p.y == best && r.path[2].p.z == -210.f);
                            assert(Near(r.path[1].t, best / Settings::speed));
                            assert(Near(r.tEnd, best / Settings::speed + .03f));
                        }
                        ++cases;
                        oldRays += budget;
                        newRays += rays;
                    }
                }
            }
        }
        assert(cases > 41000 && newRays < oldRays / 2);
        std::cout << "probe: " << cases << " cases, " << oldRays << " -> " << newRays << " rays\n";
        probing = false;
    }

    void Trajectory()
    {
        Settings::range = Settings::aimRange = 1100.f;
        Settings::speed = 7000.f;
        Settings::aimCamera = true;
        Settings::forceDrop = true;
        Settings::airDownProbe = false;
        const Vec origin{ 0.f, 0.f, 100.f };
        HookAim::Shot shot;
        cameras = rays = 0;
        int snapped{};
        for (bool air : { false, true }) {
            for (float z : { -200.f, 100.f, 300.f }) {
                for (float distance : { 0.f, 1.f, 50.f, 800.f, 1100.f, 6000.f }) {
                    const Vec anchor{ 0.f, distance, z };
                    HookTrajectory::Trace(&player, origin, shot, air, &anchor);
                    assert(shot.hit && !cameras && !rays);
                    const float endZ = air ? std::min(z, origin.z) : z;
                    assert(shot.anchor.y == distance && shot.anchor.z == (air ? origin.z : z));
                    assert(shot.path.back().p.z == endZ && shot.path.back().p.y == distance);
                    const float d = Vec{ 0.f, distance, endZ - origin.z }.Length();
                    const float t = std::clamp(d / 7000.f, .02f, 1.2f);
                    const float depth = std::min(22.f, d * .35f);
                    const bool contact = depth > 1.f && t < .8f;
                    assert(shot.path.size() == (contact ? 3u : 2u));
                    assert(Near(shot.tEnd, contact ? std::max(.012f, t - depth / 7000.f) + .056f : t));
                    ++snapped;
                }
            }
        }
        // 场景瞄准仍须从真实发射器检查遮挡。下落命中用阶梯内部的实际时间。
        hitAt = 2;
        HookTrajectory::Trace(&player, origin, shot, false, nullptr);
        assert(cameras == 1 && rays == 2 && shot.hit && shot.path.size() == 2 && Near(shot.anchor.y, 900.f));
        shot.sight = true;
        rays = 0;
        HookTrajectory::Trace(&player, origin, shot, false, nullptr);
        assert(shot.hit && rays == 2 && shot.anchor.z > origin.z + 5.f);
        // 长按松手后转镜头，出膛仍沿最后一次看到的路径逐段检查。爪口已移位。
        const auto camerasAtRelease = cameras;
        const auto shown = shot;
        shot.freeGround = true;
        hitAt = rays = 0;
        HookTrajectory::Trace(&player, { 3.f, 15.f, 101.f }, shot, false, nullptr);
        assert(!shot.hit && rays == 1 && cameras == camerasAtRelease && Near(shot.anchor.y, shown.anchor.y));
        assert(Near(shot.path.front().p.y, 15.f) && shot.tEnd > 0.f);
        shot = shown;
        shot.freeGround = true;
        hitAt = 1;
        rays = 0;
        HookTrajectory::Trace(&player, origin, shot, false, nullptr);
        assert(shot.hit && rays == 1 && cameras == camerasAtRelease && shot.anchor.y < shown.anchor.y);
        shot = shown;
        shot.freeGround = true;
        shot.hit = false;
        rays = 0;
        HookTrajectory::Trace(&player, origin, shot, false, nullptr);
        assert(!shot.hit && cameras == camerasAtRelease && rays == 1);
        shot = {};
        shot.sight = false;
        Settings::dropSteps = 6;
        Settings::dropStepTime = .06f;
        rays = 0;
        hitAt = 3;
        HookTrajectory::Trace(&player, origin, shot, false, nullptr);
        assert(shot.hit && rays == 3 && shot.path.size() == 3 && Near(shot.tEnd, std::sqrt(1800.f * 1800.f + 100.f * 100.f) / 7000.f + .03f));
        const auto drop = shot;
        shot.freeGround = shot.sight = true;
        hitAt = 2;
        rays = 0;
        HookTrajectory::Trace(&player, origin, shot, false, nullptr);
        assert(shot.hit && shot.path.size() == 3 && rays == 2 && shot.tEnd < drop.tEnd);
        assert(shot.tEnd > shot.path[1].t);
        shot = {};
        hitAt = rays = 0;
        Settings::aimCamera = false;
        Settings::forceDrop = false;
        HookTrajectory::Trace(&player, origin, shot, true, nullptr);
        assert(!shot.hit && rays == 1 && shot.path.size() == 2 && shot.anchor.z == origin.z);
        std::cout << "trajectory: " << snapped << " snapped paths, 0 camera queries, 0 scene rays; obstruction/drop/miss OK\n";
    }

    void Terrain()
    {
        using HookTrajectory::Trace;
        Settings::aimCamera = true;
        Settings::forceDrop = false;
        hitAt = 0;
        const Vec chest{0, 0, Settings::mouthUp};
        cameraPos = chest;
        HookAim::Shot shot;
        for (int i = -90; i <= 90; ++i) {
            const float angle = i * .01745329252f;
            direction = {0.f, std::cos(angle), std::sin(angle)};
            Trace(&player, chest, shot, false, nullptr);
            const Vec v = shot.anchor - chest;
            assert(!shot.hit && v.y <= 1800.01f && std::abs(v.z) <= 1600.01f && v.Length() <= 2200.01f);
            assert(std::abs(v.y - 1800) < .01f || std::abs(std::abs(v.z) - 1600) < .01f ||
                std::abs(v.Length() - 2200) < .01f);
        }
        cameraPos.x = 60.f;
        direction = {0, 1, 0};
        Trace(&player, chest, shot, false, nullptr);
        assert(std::abs((shot.anchor - chest).Length() - 1800.f) < .01f);
        Trace(&player, chest, shot, true, nullptr);
        assert(shot.anchor.y == 1100.f);
        assert(HookRange::Distance(1800.f, Settings::range) == 1375.f);
        cameraPos = {};
        std::cout << "terrain: 181 pitches, camera offset, air and travel limits OK\n";
    }

    void Sequence()
    {
        HookAim::Cast cast;
        const auto begin = [&] { return cast.Begin({}, .12f, 1.18f, 1.40f); };
        assert(!cast.Current(0));
        const auto first = begin();
        const auto second = begin();
        assert(!cast.Current(first) && cast.Pending(second));
        assert(!cast.TakeResolution(first));
        assert(cast.TakeResolution(second) && !cast.TakeResolution(second));
        cast.Reset();
        const auto third = begin();
        assert(!cast.Pending(first) && !cast.Pending(second) && cast.Pending(third));
        assert(!cast.TakeResolution(second) && cast.TakeResolution(third));
        cast.shot.fired = true;
        assert(!cast.Pending(third) && cast.Current(third));
        cast.yielded = true;
        assert(!cast.Current(third));
        const auto fourth = begin();
        cast.yielded = true;
        assert(!cast.TakeResolution(fourth));
        const auto fifth = begin();
        cast.shot.fired = true;
        assert(!cast.TakeResolution(fifth));
        assert(cast.Pending(begin()) && !cast.ExpireUnplayed());
        cast.requireClip = true;
        assert(cast.ExpireUnplayed() && !cast.Current(cast.shot.serial) && !cast.ExpireUnplayed());
        const auto followup = begin();
        assert(!cast.requireClip && !cast.ExpireUnplayed() && cast.Pending(followup));
        cast.requireClip = true;
        cast.shot.started = true;
        assert(!cast.ExpireUnplayed() && cast.Pending(followup));
        std::cout << "cast: repeated shot, load, late task, interruption, missing clip OK\n";
    }

    void TerrainPull()
    {
        using HookRange::TerrainStart;
        assert(Near(TerrainStart(.335f, .45f, .08f, .02f), .335f));
        assert(Near(TerrainStart(.335f, .45f, .08f, .24f), .45f));
        assert(Near(TerrainStart(.335f, .45f, .21f, .29f), .52f));
        assert(Near(TerrainStart(.335f, .45f, .15f, .9f), 1.07f));
        assert(Near(TerrainStart(.45f, .30f, .08f, .03f), .30f));
        for (float launch : { .07f, .095f, .15f, .225f }) {
            float previous = 0.f;
            for (int ms = 0; ms <= 1100; ++ms) {
                const float flight = .001f * ms;
                const float t = TerrainStart(.335f, .45f, launch, flight);
                assert(t >= previous && t >= launch + flight + .01999f);
                assert(!ms || t - previous < .0011f);
                previous = t;
            }
        }
        std::cout << "terrain pull: close, far, delayed launcher and late contact OK\n";
    }

    void Movement()
    {
        HookMotion::State s;
        const auto t = s.start;
        const Vec origin{};
        s.target = { 300, 400, 50 };
        s.startAt = .25f;
        s.endAt = 1.5f;
        auto step = s.Evaluate(t + 150ms, &origin);
        assert(!step.stop && step.x == 0.f && step.y == 0.f);
        step = s.Evaluate(t + 500ms, &origin);
        assert(!step.stop && Near(step.speed, 500.f));
        assert(Near(step.x * HookMotion::kUnitsPerHavok, 300.f));
        assert(Near(step.y * HookMotion::kUnitsPerHavok, 400.f));
        assert(s.Evaluate(t + 1400ms, &origin).speed == s.speedMax);
        assert(s.Evaluate(t + 1400ms, &s.target).stop && s.Evaluate(t + 1500ms, &origin).stop);
        s.jump = true;
        s.jumpFrom = 100.f;
        s.jumpSpeed = 900.f;
        s.jumpBlend = .2f;
        s.jumpUntil = .4f;
        assert(Near(s.Evaluate(t + 100ms, nullptr).speed, 500.f));
        assert(Near(s.Evaluate(t + 300ms, nullptr).speed, 900.f));
        assert(s.Evaluate(t + 410ms, nullptr).stop);
        s.jump = false;
        s.slide = true;
        s.slideTime = .5f;
        assert(Near(s.Evaluate(t + 250ms, nullptr).x, s.slideVX / 2.f));
        assert(s.Evaluate(t + 501ms, nullptr).stop);
        std::cout << "motion: delay, speed cap, arrival, jump, slide OK\n";
    }

    void Configuration()
    {
        using namespace Settings;
        ini = { { "Hook.fRange", "175" }, { "Hook.fSpeed", "nan" }, { "Hook.iDropSteps", "1e30" },
            { "Hook.iAirProbeSteps", "-1e30" }, { "Hook.fPullEnd", "inf" }, { "Hook.fTerrainPullStart", "1.7" }, { "Hook.bAimCamera", "TRUE" },
            { "Hook.bLog", "FALSE" }, { "Hook.sMarkerFormID", "B08oops" }, { "Hook.fAimRange", "870 ; test" },
            { "Hook.fDropKeep", "25bad" }, { "Hook.sPullEndEvents", "alpha, beta" } };
        const float originalKeep = dropKeep;
        markerID = 0xABC;
        Load();
        assert(terrainPullStart == pullStart);
        assert(range == 175.f && airDropStart == range && speed == 7000.f && aimRange == 870.f);
        assert(dropSteps == 8 && airProbeSteps == 1 && std::isfinite(pullEnd));
        assert(!hookLog && aimCamera && markerID == 0xABC && dropKeep == originalKeep);
        assert(pullEndEvents.size() == 2 && pullEndEvents[1] == "beta");
        std::cout << "settings: numeric bounds, invalid values, custom events OK\n";
    }
}

int main()
{
    Probe();
    Trajectory();
    Terrain();
    Sequence();
    TerrainPull();
    Movement();
    Configuration();
}
