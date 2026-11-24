#include "HookAim.h"
#include "Settings.h"

namespace HookAim
{
    namespace
    {
        constexpr float kStep = 1.0f / 240.0f;

        RE::EffectSetting* g_marker = nullptr;
        RE::TESGlobal*     g_aim = nullptr;
        RE::TESGlobal*     g_tier = nullptr;
        std::mutex         g_lock;
        Shot               g_shot;
        int                g_camAxis = -1;   // 镜头根节点哪一列是前方（自动判别，记一次日志）
        std::atomic<DWORD> g_mainThread{ 0 };   // 3.8.1：主线程 ID（主线程任务里记下）
        bool               g_threadLogged = false;

        struct Hit
        {
            bool         hit = false;
            RE::NiPoint3 point{};
            float        fraction = 1.0f;
            int          layer = -1;
        };

        RE::NiPoint3 Normalize(const RE::NiPoint3& a_v)
        {
            const float n = a_v.Length();
            return n > 1e-6f ? a_v / n : RE::NiPoint3(0.0f, 1.0f, 0.0f);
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
            {
                RE::BSReadLockGuard lock(world->worldLock);
                world->PickObject(pick);
            }
            if (!pick.rayOutput.HasHit()) {
                return out;
            }
            out.hit = true;
            out.fraction = pick.rayOutput.hitFraction;
            out.point = a_from + (a_to - a_from) * out.fraction;
            out.layer = static_cast<int>(pick.rayOutput.rootCollidable->GetCollisionLayer());
            return out;
        }

        // 镜头位置与前方：镜头根节点的 X / Y 列哪个更朝向角色（三人称镜头在角色身后），哪个就是前方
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
            if (axis != g_camAxis) {
                g_camAxis = axis;
                logger::info("[钩爪] 镜头前方 = 镜头根节点局部 {} 轴", axis == 0 ? "X" : "Y");
            }
            a_fwd = Normalize(col[axis]);
            return true;
        }

        // 抛射物：直线 range → 急速下落；返回是否碰到东西
        bool Simulate(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_origin, const RE::NiPoint3& a_dir, Shot& a_shot, int& a_layer)
        {
            a_shot.path.clear();
            a_shot.path.push_back({ 0.0f, a_origin });
            RE::NiPoint3 p = a_origin, v = a_dir * Settings::speed, vh0{}, dropZ{};
            float traveled = 0.0f, dropT = 0.0f, vz0 = 0.0f;
            bool  drop = false;
            for (float t = 0.0f; t < 1.5f; t += kStep) {
                if (!drop && traveled >= Settings::range) {
                    drop = true;
                    vh0 = { v.x, v.y, 0.0f };
                    vz0 = v.z;
                    dropZ = p;
                }
                if (drop) {
                    dropT += kStep;
                    const float keep = 1.0f - (1.0f - Settings::dropKeep) * (std::min)(1.0f, dropT / Settings::dropDecay);
                    v = vh0 * keep;
                    v.z = vz0 * keep - Settings::dropGravity * dropT;
                }
                const auto np = p + v * kStep;
                const auto hit = Raycast(a_player, p, np);
                if (hit.hit) {
                    a_shot.tEnd = t + hit.fraction * kStep;
                    a_shot.anchor = hit.point;
                    a_shot.path.push_back({ a_shot.tEnd, hit.point });
                    a_layer = hit.layer;
                    return true;
                }
                if (!drop) {
                    traveled += (np - p).Length();
                }
                p = np;
                a_shot.path.push_back({ t + kStep, p });
                if (drop && (dropZ.z - p.z > Settings::maxDropDepth || dropT > Settings::maxDropTime)) {
                    break;
                }
            }
            a_shot.tEnd = a_shot.path.back().t;
            a_shot.anchor = p;
            return false;
        }

        int TierOf(float a_travel)
        {
            const auto& t = Settings::tiers;
            if (t.empty() || a_travel >= (t.back() + Settings::fullTravel) * 0.5f) {
                return static_cast<int>(t.size()) + 1;   // 原动作
            }
            int best = 0;
            for (int i = 1; i < static_cast<int>(t.size()); ++i) {
                if (std::abs(t[i] - a_travel) < std::abs(t[best] - a_travel)) {
                    best = i;
                }
            }
            return best + 1;
        }

        void OnCast(RE::PlayerCharacter* a_player, Clock::time_point a_eventTime)
        {
            Shot shot;
            {
                std::lock_guard l(g_lock);
                shot.serial = g_shot.serial + 1;
            }
            shot.cast = a_eventTime;   // 3.8.1：施放时刻 = 事件时刻（判定本身在随后的主线程任务里）
            const auto pos = a_player->GetPosition();
            RE::NiPoint3 camPos, fwd;
            float yaw = a_player->GetAngleZ();
            RE::NiPoint3 aimPt = pos + RE::NiPoint3(std::sin(yaw), std::cos(yaw), 0.0f) * Settings::range;
            if (Camera(a_player, camPos, fwd)) {
                const auto chest = pos + RE::NiPoint3(0.0f, 0.0f, Settings::mouthUp);
                const auto from = camPos + fwd * (std::max)(0.0f, (chest - camPos).Dot(fwd));   // 从角色附近起算，不打到镜头与角色之间的东西
                const auto to = from + fwd * Settings::aimRange;
                const auto h = Raycast(a_player, from, to);
                aimPt = h.hit ? h.point : to;
            }
            const float dx = aimPt.x - pos.x, dy = aimPt.y - pos.y;
            if (dx * dx + dy * dy > 1.0f) {
                yaw = std::atan2(dx, dy);
            }
            const float s = std::sin(yaw), c = std::cos(yaw);   // 前方 = (sin, cos)，右方 = (cos, −sin)
            shot.origin = { pos.x + c * Settings::mouthRight + s * Settings::mouthAhead,
                pos.y - s * Settings::mouthRight + c * Settings::mouthAhead, pos.z + Settings::mouthUp };
            const auto dir = Normalize(aimPt - shot.origin);
            int layer = -1;
            shot.hit = Simulate(a_player, shot.origin, dir, shot, layer);
            const float hx = shot.anchor.x - pos.x, hy = shot.anchor.y - pos.y;
            const float dist = std::sqrt(hx * hx + hy * hy);
            const float travel = dist - Settings::anchorAhead;
            shot.pull = shot.hit && travel >= Settings::minPull;
            const int tier = shot.pull ? TierOf(travel) : 0;
            shot.launch = shot.pull ? Settings::pullLaunch : Settings::missLaunch;
            shot.release = shot.pull ? Settings::pullRelease : Settings::missRelease;
            shot.back = shot.pull ? Settings::pullBack : Settings::missBack;
            if (Settings::hookAim && g_aim) {
                g_aim->value = shot.pull ? 1.0f : 2.0f;
                if (g_tier) {
                    g_tier->value = static_cast<float>(tier);
                }
            }
            if (Settings::faceAnchor) {
                const auto& face = shot.hit ? shot.anchor : aimPt;
                const float fx = face.x - pos.x, fy = face.y - pos.y;
                if (fx * fx + fy * fy > 100.0f) {
                    a_player->SetHeading(std::atan2(fx, fy));
                }
                a_player->SetGraphVariableBool(RE::BSFixedString("TDM_LockRotation"), true);
            }
            if (Settings::hookLog) {
                logger::info("[钩爪 #{}] {}：准心前方 ({:.2f}, {:.2f}, {:.2f})，瞄准点距 {:.0f}，飞行 {:.3f} s，钩点水平 {:.0f}、高差 {:.0f}，碰撞层 {}，"
                             "前冲 {:.0f} → 档 {}；角色 ({:.0f}, {:.0f}, {:.0f})，施放后 {:.3f} s 判定",
                    shot.serial, shot.pull ? "自拉" : (shot.hit ? "太近 → 原地收回" : "落空 → 原地收回"), fwd.x, fwd.y, fwd.z,
                    (aimPt - pos).Length(), shot.tEnd, dist, shot.anchor.z - pos.z, layer, travel, tier, pos.x, pos.y, pos.z,
                    std::chrono::duration<float>(Clock::now() - shot.cast).count());
            }
            std::lock_guard l(g_lock);
            g_shot = std::move(shot);
        }

        class ApplySink : public RE::BSTEventSink<RE::TESMagicEffectApplyEvent>
        {
        public:
            static ApplySink* Get()
            {
                static ApplySink s;
                return &s;
            }

            RE::BSEventNotifyControl ProcessEvent(const RE::TESMagicEffectApplyEvent* a_event,
                RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override
            {
                if (!a_event || !g_marker || a_event->magicEffect != g_marker->GetFormID()) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                auto* player = RE::PlayerCharacter::GetSingleton();
                if (!player || a_event->target.get() != player) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                // 3.8.1（用户：连续钩爪后角色被拉回之前几次自拉的起点）：本事件可能在 Papyrus 线程上发出（咒物由脚本 CostBBSpell 施放），
                //   3.8.0 在这里直接 SetHeading（引擎 SetRotationZ，会把角色标记为“已移动”）、写图变量，与主线程的根位移并发。
                //   改为：这里只排一个主线程任务，射线 / 全局变量 / 转身 / 锁转向都在主线程做（OAR 选动作在 0.2 s 后，来得及）。
                const DWORD tid = GetCurrentThreadId();
                if (!g_threadLogged) {
                    g_threadLogged = true;
                    logger::info("[钩爪] 标记施加事件所在线程：{}（{}）", tid == g_mainThread.load() ? "主线程" : "非主线程", tid);
                }
                const auto when = Clock::now();
                SKSE::GetTaskInterface()->AddTask([when]() {
                    if (auto* p = RE::PlayerCharacter::GetSingleton()) {
                        OnCast(p, when);
                    }
                });
                return RE::BSEventNotifyControl::kContinue;
            }
        };

        class GraphSink : public RE::BSTEventSink<RE::BSAnimationGraphEvent>
        {
        public:
            static GraphSink* Get()
            {
                static GraphSink s;
                return &s;
            }

            RE::BSEventNotifyControl ProcessEvent(const RE::BSAnimationGraphEvent* a_event,
                RE::BSTEventSource<RE::BSAnimationGraphEvent>*) override
            {
                if (!a_event || !a_event->tag.c_str()) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                const std::string_view tag = a_event->tag.c_str();
                if (tag != Settings::pullStartEvent && tag != Settings::missStartEvent) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                auto* player = RE::PlayerCharacter::GetSingleton();
                if (!player || a_event->holder != player) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                std::lock_guard l(g_lock);
                const auto now = Clock::now();
                const float since = std::chrono::duration<float>(now - g_shot.cast).count();
                if (g_shot.serial && !g_shot.started && since < 1.5f) {
                    g_shot.started = true;
                    g_shot.start = now;
                    if (Settings::hookLog) {
                        logger::info("[钩爪 #{}] 剪辑开始 {}（施放后 {:.3f} s）", g_shot.serial, tag, since);
                    }
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };
    }

    void OnDataLoaded()
    {
        auto* dh = RE::TESDataHandler::GetSingleton();
        g_marker = dh ? dh->LookupForm<RE::EffectSetting>(Settings::markerID, Settings::plugin) : nullptr;
        g_aim = dh ? dh->LookupForm<RE::TESGlobal>(Settings::aimGlobalID, Settings::plugin) : nullptr;
        g_tier = dh ? dh->LookupForm<RE::TESGlobal>(Settings::tierGlobalID, Settings::plugin) : nullptr;
        logger::info("[钩爪] 动作标记 {:08X}，判定全局 {:08X}，分档全局 {:08X}", g_marker ? g_marker->GetFormID() : 0,
            g_aim ? g_aim->GetFormID() : 0, g_tier ? g_tier->GetFormID() : 0);
        if (!g_marker) {
            logger::warn("[钩爪] 找不到动作标记（未启用追踪者技艺？），钩爪模块不工作");
            return;
        }
        if (auto* holder = RE::ScriptEventSourceHolder::GetSingleton()) {
            holder->AddEventSink<RE::TESMagicEffectApplyEvent>(ApplySink::Get());
        }
        g_mainThread = GetCurrentThreadId();   // kDataLoaded 消息在主线程发出
    }

    void OnGameLoaded()
    {
        {
            std::lock_guard l(g_lock);
            g_shot = Shot{};
        }
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            player->AddAnimationGraphEventSink(GraphSink::Get());
        }
    }

    bool Get(Shot& a_out)
    {
        std::lock_guard l(g_lock);
        if (!g_shot.serial) {
            return false;
        }
        if (!g_shot.started) {
            const float since = std::chrono::duration<float>(Clock::now() - g_shot.cast).count();
            if (since < Settings::startFallback) {
                return false;
            }
            g_shot.started = true;
            g_shot.start = g_shot.cast + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(Settings::startFallback));
            if (Settings::hookLog) {
                logger::warn("[钩爪 #{}] 没收到剪辑开始事件，按施放后 {:.2f} s 对齐", g_shot.serial, Settings::startFallback);
            }
        }
        a_out = g_shot;
        return true;
    }
}
