#include "HookTrajectory.h"
#include "HookAirProbe.h"
#include "Settings.h"

namespace HookTrajectory
{
    namespace
    {
        // 准心仰角钳制。准心朝正上方时直线段朝上飞再下落会绕回脚边；
        //   把初始方向压进最大仰角，正上方退化成角色前方。
        RE::NiPoint3 ClampPitch(const RE::NiPoint3& a_dir, float a_yaw)
        {
            const float maxZ = std::sin(Settings::maxAimPitch * 3.14159265f / 180.0f);
            if (a_dir.z <= maxZ) {
                return a_dir;
            }
            RE::NiPoint3 h{ std::sin(a_yaw), std::cos(a_yaw), 0.0f };
            if (a_dir.x * a_dir.x + a_dir.y * a_dir.y > 1e-6f) {
                h = Normalize(RE::NiPoint3(a_dir.x, a_dir.y, 0.0f));
            }
            const float horiz = std::sqrt((std::max)(0.0f, 1.0f - maxZ * maxZ));
            return Normalize(h * horiz + RE::NiPoint3(0.0f, 0.0f, maxZ));
        }

        // 以胸口为中心，沿第三人称镜头射线找圆柱、上下平面和球面的最近出口。
        // 起算点是胸口在瞄线上的投影，不能把相机的偏移再送给角色当额外射程。
        float TerrainRay(const RE::NiPoint3& offset, const RE::NiPoint3& dir)
        {
            const float r = Settings::terrainHorizontal, h = Settings::terrainVertical, d = Settings::terrainDistance;
            const float xy2 = offset.x * offset.x + offset.y * offset.y;
            if (xy2 > r * r || std::abs(offset.z) > h || offset.Dot(offset) > d * d) return 0.f;
            const auto exit = [](float a, float b, float c) {
                return (std::sqrt((std::max)(0.f, b * b + a * c)) - b) / a;
            };
            float maxT = exit(1.f, offset.Dot(dir), d * d - offset.Dot(offset));
            const float flat = dir.x * dir.x + dir.y * dir.y;
            if (flat > 1.e-8f) maxT = (std::min)(maxT,
                exit(flat, offset.x * dir.x + offset.y * dir.y, r * r - xy2));
            if (std::abs(dir.z) > 1.e-5f)
                maxT = (std::min)(maxT, ((dir.z > 0.f ? h : -h) - offset.z) / dir.z);
            return (std::max)(0.f, maxT);
        }

        bool InReach(const RE::NiPoint3& point, const RE::NiPoint3& chest)
        {
            const auto v = point - chest;
            // 容差只用于大世界坐标的浮点舍入，不包括射线末端 3 单位的表面复查。
            const float r = Settings::terrainHorizontal + .125f, d = Settings::terrainDistance + .125f;
            return v.x * v.x + v.y * v.y <= r * r && std::abs(v.z) <= Settings::terrainVertical + .125f &&
                v.Dot(v) <= d * d;
        }

        struct DropResult
        {
            bool         hit = false;
            RE::NiPoint3 point{};
            int          layer = -1;
            int          rays = 0;
        };

        // 地面与空中共用同一段下落积分，直接写入本发路径。
        DropResult ForceDrop(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_dir,
            float a_startDist, float a_maxFall, HookAim::Shot& shot, bool airborne)
        {
            const auto& a_origin = shot.origin;
            const float a_tStraight = a_startDist / Settings::speed;
            DropResult r;
            const float dt = (std::max)(Settings::dropStepTime, 0.02f);
            const int   steps = std::clamp(Settings::dropSteps, 1, 8);
            // 地面直射已到水平边界。余段只向下找支撑，避免靠下落越过射程，空中仍用原抛线。
            const auto  vh0 = RE::NiPoint3(a_dir.x, a_dir.y, 0.0f) * (airborne ? Settings::speed * Settings::dropKeep : 0.f);
            const float vz0 = (airborne ? a_dir.z : (std::min)(a_dir.z, 0.f)) * Settings::speed * Settings::dropKeep;
            RE::NiPoint3 p = a_origin + a_dir * a_startDist;
            shot.path.reserve(2 + steps);
            shot.path.push_back({ 0.f, a_origin });
            shot.path.push_back({ a_tStraight, p });
            float t = a_tStraight, dropT = 0.0f, fall = 0.0f;
            for (int i = 0; i < steps; ++i) {
                dropT += dt;
                const float keep = 1.0f - (1.0f - Settings::dropKeep) *
                    (std::min)(1.0f, dropT / (std::max)(Settings::dropDecay, 0.01f));
                RE::NiPoint3 v = vh0 * keep;
                v.z = vz0 * keep - Settings::dropGravity * dropT;
                const auto np = p + v * dt;
                ++r.rays;
                const auto h = Raycast(a_player, p, np);
                if (h.hit) {
                    r.hit = true;
                    r.point = h.point;
                    r.layer = h.layer;
                    shot.path.push_back({ t + h.fraction * dt, h.point });
                    return r;
                }
                fall += np.z - p.z;
                t += dt;
                p = np;
                shot.path.push_back({ t, p });
                if (-fall > a_maxFall || dropT > Settings::maxDropTime) {
                    break;
                }
            }
            r.point = p;
            return r;
        }

        void ClampAir(HookAim::Shot& shot)
        {
            // 位移按水平锚点计算，爪头只允许水平或下降。
            shot.anchor.z = shot.origin.z;
            for (std::size_t i = 1; i < shot.path.size(); ++i) {
                auto& z = shot.path[i].p.z;
                z = (std::min)(z, shot.path[i - 1].p.z);
            }
        }

        void Snap(const RE::NiPoint3& a_origin, HookAim::Shot& a_io, bool airborne, RE::NiPoint3 anchor)
        {
            if (airborne) anchor.z = (std::min)(anchor.z, a_origin.z);
            a_io.anchor = anchor;
            a_io.hit = true;
            a_io.path.reserve(3);
            const float d = (a_io.anchor - a_origin).Length();
            a_io.tEnd = std::clamp(d / Settings::speed, 0.02f, 1.2f);
            a_io.path.push_back({ 0.0f, a_origin });
            // 爪尖到达后，依照可见爪头的长度继续扎入。高速单步直停时，刚体的首次接触帧可能已经零速。
            // 最后 22 个单位约 56 ms，不改变飞行段速度、最终锚点、伤害和碰撞体尺寸。
            const float depth = (std::min)(22.f, d * .35f);
            if (depth > 1.f && a_io.tEnd < 0.80f && Settings::speed > 420.f) {
                const float touch = (std::max)(.012f, a_io.tEnd - depth / Settings::speed);
                a_io.path.push_back({ touch, a_io.anchor + (a_origin - a_io.anchor) * (depth / d) });
                a_io.tEnd = touch + .056f;
            }
            a_io.path.push_back({ a_io.tEnd, a_io.anchor });
            if (airborne) ClampAir(a_io);
        }

        float FallLimit(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_origin,
            std::uint32_t serial, int& rays)
        {
            float airMaxFall = Settings::airDropMaxFall;
            if (Settings::airDownProbe) {
                ++rays;
                const auto down = Raycast(a_player, a_origin,
                    a_origin - RE::NiPoint3(0.0f, 0.0f, Settings::airDownProbeRange));
                if (down.hit) {
                    airMaxFall = (std::min)(Settings::airDownProbeRange,
                        (std::max)(airMaxFall, a_origin.z - down.point.z + 200.0f));
                }
                if (Settings::airDiag && Settings::hookLog) {
                    logger::info("[钩爪 #{}] 空中下坠：正下方 {}，落差 {:.0f}，上限 {:.0f}",
                        serial, down.hit ? "有地面" : "无地面",
                        down.hit ? a_origin.z - down.point.z : 0.0f, airMaxFall);
                }
            }
            return airMaxFall;
        }

        // 以松手前最后一帧为准。只保留世界坐标，出膛时从真实爪口逐段重测遮挡和支撑。
        // 红标不补拉。蓝标对应的物体移开也会落空，不用过期的坐标制造钩点。
        void Released(RE::PlayerCharacter* player, HookAim::Shot& shot)
        {
            auto& path = shot.path;
            const bool blue = shot.hit;
            const auto chest = player->GetPosition() + RE::NiPoint3(0.f, 0.f, Settings::mouthUp);
            shot.hit = false;
            const auto was = path[1].p - path[0].p;
            const auto now = path[1].p - shot.origin;
            const bool passed = was.x * now.x + was.y * now.y < 0.f;
            path[0].p = shot.origin;
            const float change = now.Length() / Settings::speed - path[1].t;
            int layer = -1;
            for (std::size_t i = 1; i < path.size(); ++i) {
                auto& next = path[i];
                const auto& prev = path[i - 1];
                next.t = (std::max)(prev.t + .001f, next.t + change);
                const auto end = next.p + Normalize(next.p - prev.p) * (blue && i + 1 == path.size() ? 3.f : 0.f);
                const auto hit = Raycast(player, prev.p, end);
                if (!hit.hit) continue;
                next.p = hit.point;
                next.t = prev.t + (next.t - prev.t) * hit.fraction;
                shot.hit = blue && !passed && InReach(next.p, chest);
                layer = hit.layer;
                path.resize(i + 1);
                break;
            }
            shot.anchor = path.back().p;
            shot.tEnd = path.back().t = (std::max)(.02f, path.back().t);
            if (Settings::hookLog) {
                logger::info("[钩爪 #{}] 松手轨迹{} 世界 {:.0f},{:.0f},{:.0f}，碰撞层 {}，射线 {} 次",
                    shot.serial, shot.hit ? "蓝" : "红", shot.anchor.x, shot.anchor.y, shot.anchor.z,
                    layer, path.size() - 1);
            }
        }
    }

    void Trace(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_origin, HookAim::Shot& a_io,
        bool airborne, const RE::NiPoint3* lockedAnchor)
    {
        a_io.origin = a_origin;
        if (!airborne && !lockedAnchor && a_io.freeGround && a_io.sight && a_io.path.size() > 1)
            return Released(a_player, a_io);
        a_io.path.clear();
        if (lockedAnchor) {
            Snap(a_origin, a_io, airborne, *lockedAnchor);
            return;
        }

        const auto pos = a_player->GetPosition();
        const auto chest = pos + RE::NiPoint3(0.f, 0.f, Settings::mouthUp);
        const float yaw = a_player->GetAngleZ();
        RE::NiPoint3 aim;
        bool cameraAim = false, surface = false;
        if (Settings::aimCamera) {
            RE::NiPoint3 camPos, fwd;
            if (Camera(a_player, camPos, fwd)) {
                if (!airborne && a_io.sight) {
                    a_io.cursorY = HookAim::SightHeight(fwd.z);
                    SightRay(camPos, fwd);
                }
                const auto from = camPos + fwd * (std::max)(0.0f, (chest - camPos).Dot(fwd));
                const float length = airborne ? Settings::aimRange : TerrainRay(from - chest, fwd);
                const auto to = from + fwd * length;
                const auto h = length > 0.f ? Raycast(a_player, from, to) : Hit{};
                aim = h.hit ? h.point : airborne ? from + fwd * Settings::range : to;
                cameraAim = true;
                surface = h.hit;
            }
        }
        if (!cameraAim) {   // 镜头不可用：回退到 3.9.x 的固定设计钩点
            const float s = std::sin(yaw), c = std::cos(yaw);
            aim = { pos.x + c * Settings::aimRight + s * Settings::aimAhead,
                pos.y - s * Settings::aimRight + c * Settings::aimAhead, pos.z + Settings::aimUp };
        }
        if (airborne && Settings::airFlatAim) {
            aim.z = a_origin.z;
        }
        const auto raw = Normalize(aim - a_origin);
        const auto dir = ClampPitch(raw, yaw);
        if (!airborne) {
            // 以真实发射器为起点复核遮挡，穿过准心表面少许，避免恰落在终点的射线漏报。
            // 朝天的直射保留仰角，能勾住上方实体，但不把急坠时掠过的远处地面当钩点。
            // 未命中时也复查准心终点，避免近处墙角被镜头射线跳过。
            if (surface) aim = aim + raw * 3.f;
        }
        const auto hookHit = Raycast(a_player, a_origin, aim);
        int  layer = hookHit.layer;
        int  rays = cameraAim ? 2 : 1;
        bool dropped = false;

        if (airborne && Settings::airDownProbe) {
            const RE::NiPoint3 cur{ hookHit.point.x - a_origin.x, hookHit.point.y - a_origin.y, 0.0f };
            auto pr = HookAirProbe::Probe(a_player, a_origin, dir, hookHit.hit ? cur.Length() : 0.f);
            rays += pr.rays;
            if (pr.ok) {
                a_io.path = std::move(pr.path);
                a_io.anchor = pr.anchor;
                a_io.hit = true;
                a_io.tEnd = pr.tEnd;
                layer = pr.layer;
                dropped = true;
                if (Settings::airDiag && Settings::hookLog) {
                    logger::info("[钩爪 #{}] 空中探测：可扎点 {:.0f}，落点高差 {:.0f}，射线 {} 次，3D 下坠轨迹",
                        a_io.serial, pr.dist, -pr.fall, pr.rays);
                }
            }
        }

        if (!dropped && !hookHit.hit && Settings::forceDrop) {
            dropped = true;
            auto direction = airborne ? dir : raw;
            if (airborne && direction.z > 0.f) {
                direction.z = 0.f;
                direction = Normalize(direction);
            }
            const float start = airborne ? (std::min)(Settings::airDropStart, Settings::range) : (aim - a_origin).Length();
            const float limit = airborne ? FallLimit(a_player, a_origin, a_io.serial, rays) : Settings::dropMaxFall;
            const auto drop = ForceDrop(a_player, direction, start, limit, a_io, airborne);
            rays += drop.rays;
            layer = drop.layer;
            a_io.anchor = drop.point;
            a_io.hit = drop.hit && (airborne || (direction.z < .10f &&
                a_origin.z - drop.point.z <= Settings::dropMaxFall));
            a_io.tEnd = a_io.path.back().t;
            if (airborne && Settings::airDiag && Settings::hookLog) {
                logger::info("[钩爪 #{}] 空中下坠：起点 {:.0f}，阶梯 {} 次，落点高差 {:.0f}，{}",
                    a_io.serial, start, drop.rays, a_io.anchor.z - a_origin.z,
                    drop.hit ? "钩住" : "未命中（不位移）");
            }
        } else if (!dropped) {
            a_io.anchor = hookHit.hit ? hookHit.point : aim;
            a_io.hit = hookHit.hit;
            a_io.path.reserve(2);
            const float dist = (a_io.anchor - a_origin).Length();
            a_io.tEnd = std::clamp(dist / Settings::speed, 0.02f, 1.2f);
            a_io.path.push_back({ 0.0f, a_origin });
            a_io.path.push_back({ a_io.tEnd, a_io.anchor });
        }
        if (airborne) ClampAir(a_io);
        else if (a_io.hit && !InReach(a_io.anchor, chest)) a_io.hit = false;
        if (Settings::airDiag && airborne && Settings::hookLog) {
            logger::info("[钩爪 #{}] 空中轨迹：3D 判定{}，锚点 Z 取水平基准 {:.0f}（钩爪 / 钩索按 3D 轨迹）",
                a_io.serial, a_io.hit ? "命中" : "未命中（不位移，保留跳跃惯性）", a_origin.z);
        }
        if (a_io.serial && Settings::hookLog) {
            const float hx = a_io.anchor.x - pos.x, hy = a_io.anchor.y - pos.y;
            logger::info("[钩爪 #{}] 出膛轨迹：{}，朝向 {:.1f}°，飞行 {:.3f} s，{}，钩点水平 {:.0f}、高差 {:.0f}，碰撞层 {}，强制下落 {}，射线 {} 次；角色 ({:.0f}, {:.0f}, {:.0f})",
                a_io.serial, cameraAim ? "镜头准心" : "固定前方", yaw * 57.29578f, a_io.tEnd,
                a_io.hit ? "钩住" : "没碰到（停在空中）", std::sqrt(hx * hx + hy * hy), a_io.anchor.z - pos.z,
                layer, dropped ? "是" : "否", rays, pos.x, pos.y, pos.z);
        }
    }
}
