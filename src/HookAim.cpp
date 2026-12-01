#include "HookAim.h"
#include "Settings.h"
#include "TrueDirectionalMovementAPI.h"

namespace HookAim
{
    namespace
    {
        RE::EffectSetting* g_marker = nullptr;
        std::mutex         g_lock;
        Shot               g_shot;
        int                g_camAxis = -1;   // 镜头根节点哪一列是前方（自动判别，记一次日志）
        // 4.5.0：TDM 锁定目标与质量分流（1.3.0 规则，环战技前置）。
        TDM_API::IVTDM2*        g_tdm = nullptr;
        RE::SpellItem*          g_dragSpell = nullptr;   // EldenSkyrim.esp:00B907 RimImpact_Drag
        RE::SpellItem*          g_markSpell = nullptr;   // 本插件：拉目标动作标记
        RE::NiPointer<RE::Actor> g_target;
        bool                    g_pullTarget = false;
        std::atomic<bool>       g_resolved{ false };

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

        // 镜头位置与前方：镜头根节点的 X / Y 列哪个更朝向角色（三人称镜头在角色身后），哪个就是前方。
        // 同 3.8.0；4.2.0 用来做准心锚点。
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

        // 4.4.0：准心仰角钳制。准心朝正上方时直线段朝上飞再下落会绕回脚边；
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

        struct DropResult
        {
            bool         hit = false;
            RE::NiPoint3 point{};
            int          layer = -1;
            int          rays = 0;
            std::vector<Sample> samples;              // 复用 HookAim::Sample，避免额外头文件依赖
        };

        // 4.4.0：轻量强制下落，恢复 3.9.x「钩爪必须扎到实体」的行为。
        //   3.9.x 用 240 Hz 逐段射线（最多 360 次 PickObject，是 3.8.0 热键卡顿来源）；
        //   这里只在直线段末端后用 iDropSteps 个较长步长探测，总射线数不超过 1 + iDropSteps。
        DropResult ForceDrop(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_origin,
            const RE::NiPoint3& a_dir, float a_tStraight)
        {
            DropResult r;
            const float dt = (std::max)(Settings::dropStepTime, 0.02f);
            const int   steps = std::clamp(Settings::dropSteps, 1, 8);
            const auto  vh0 = RE::NiPoint3(a_dir.x, a_dir.y, 0.0f) * (Settings::speed * Settings::dropKeep);
            const float vz0 = a_dir.z * Settings::speed * Settings::dropKeep;
            RE::NiPoint3 p = a_origin + a_dir * Settings::range;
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
                    r.samples.push_back({ t + h.fraction * dt, h.point });
                    return r;
                }
                fall += np.z - p.z;
                t += dt;
                p = np;
                r.samples.push_back({ t, p });
                if (-fall > Settings::dropMaxFall || dropT > Settings::maxDropTime) {
                    break;
                }
            }
            r.point = p;
            return r;
        }

        // 4.5.0：施放瞬间在主线程解析 TDM 锁定目标。只读判定与施放标记都在主线程，
        //   且早于 OAR 选动作（剪辑开始约在施放后 0.4 s），不会有时序竞态。
        void ResolveTarget()
        {
            g_pullTarget = false;
            g_target.reset();
            g_resolved = false;
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!Settings::targetPull || !g_tdm || !player || !g_tdm->GetTargetLockState()) {
                g_resolved = true;
                return;
            }
            auto ptr = g_tdm->GetCurrentTarget().get();
            RE::Actor* target = ptr.get();
            if (!target || target == player || target->IsDead(true)) {
                g_resolved = true;
                return;
            }
            const auto pp = player->GetPosition(), tp = target->GetPosition();
            const RE::NiPoint3 flat{ tp.x - pp.x, tp.y - pp.y, 0.0f };
            if (flat.Length() > Settings::targetMaxRange) {
                g_resolved = true;
                return;
            }
            bool los = false;
            if (!player->HasLineOfSight(target, los) || !los) {
                g_resolved = true;
                return;
            }
            float mass = 999.0f;
            if (auto* av = target->AsActorValueOwner()) {
                mass = av->GetActorValue(RE::ActorValue::kMass);
            }
            g_target = ptr;
            g_pullTarget = mass <= Settings::targetMassLimit;
            if (g_pullTarget && g_markSpell) {
                if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
                    caster->CastSpellImmediate(g_markSpell, false, player, 1.0f, false, 0.0f, player);
                }
            }
            if (Settings::hookLog) {
                logger::info("[钩爪 #{}] 锁定目标：质量 {:.1f}，距离 {:.0f}，{}", CurrentSerial(), mass, flat.Length(),
                    g_pullTarget ? "拉目标（原地动作）" : "自拉（固定前冲）");
            }
            g_resolved = true;
        }

        void OnCast(Clock::time_point a_eventTime)
        {
            std::lock_guard l(g_lock);
            Shot shot;
            shot.serial = g_shot.serial + 1;
            shot.cast = a_eventTime;
            shot.launch = Settings::pullLaunch;
            shot.release = Settings::pullRelease;
            shot.back = Settings::pullBack;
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
                // 3.9.1：这里只记施放时间（不碰游戏状态，线程无关）；射线在出膛那一帧由 HookPuppet 在主线程调 Trace
                OnCast(Clock::now());
                // 4.5.0：目标解析与拉目标标记施放必须早于 OAR 选动作，排到主线程（同 HookFacing）
                g_resolved = false;
                if (auto* tasks = SKSE::GetTaskInterface()) {
                    tasks->AddTask([]() { ResolveTarget(); });
                }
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
                if (!a_event || !a_event->tag.c_str() || std::string_view(a_event->tag.c_str()) != Settings::pullStartEvent) {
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
                        logger::info("[钩爪 #{}] 剪辑开始（施放后 {:.3f} s）", g_shot.serial, since);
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
        logger::info("[钩爪] 动作标记 {:08X}", g_marker ? g_marker->GetFormID() : 0);
        g_tdm = reinterpret_cast<TDM_API::IVTDM2*>(TDM_API::RequestPluginAPI(TDM_API::InterfaceVersion::V2));
        g_dragSpell = dh ? dh->LookupForm<RE::SpellItem>(Settings::dragSpell, "EldenSkyrim.esp") : nullptr;
        g_markSpell = dh ? dh->LookupForm<RE::SpellItem>(Settings::pullMarkSpell, Settings::plugin) : nullptr;
        logger::info("[钩爪] TDM {}，牵引硬直 {}，拉目标标记 {}", g_tdm ? "OK" : "无",
            g_dragSpell ? "OK" : "无", g_markSpell ? "OK" : "无");
        if (!g_marker) {
            logger::warn("[钩爪] 找不到动作标记（未启用追踪者技艺？），钩爪模块不工作");
            return;
        }
        if (auto* holder = RE::ScriptEventSourceHolder::GetSingleton()) {
            holder->AddEventSink<RE::TESMagicEffectApplyEvent>(ApplySink::Get());
        }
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

    void Trace(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_origin, Shot& a_io)
    {
        const auto pos = a_player->GetPosition();
        const float yaw = a_player->GetAngleZ();
        RE::NiPoint3 aim;
        bool cameraAim = false;
        if (Settings::aimCamera) {
            RE::NiPoint3 camPos, fwd;
            if (Camera(a_player, camPos, fwd)) {
                const auto chest = pos + RE::NiPoint3(0.0f, 0.0f, Settings::mouthUp);
                const auto from = camPos + fwd * (std::max)(0.0f, (chest - camPos).Dot(fwd));
                const auto to = from + fwd * Settings::aimRange;
                const auto h = Raycast(a_player, from, to);
                // 没命中（看天空 / 悬崖外）只用 fRange 1100，避免把玩家拉向 3000 外的空中
                aim = h.hit ? h.point : from + fwd * Settings::range;
                cameraAim = true;
            }
        }
        if (!cameraAim) {   // 镜头不可用：回退到 3.9.x 的固定设计钩点
            const float s = std::sin(yaw), c = std::cos(yaw);
            aim = { pos.x + c * Settings::aimRight + s * Settings::aimAhead,
                pos.y - s * Settings::aimRight + c * Settings::aimAhead, pos.z + Settings::aimUp };
        }
        // 4.5.0：有 TDM 锁定目标时钩点直接取目标身上，跳过 LOS 层场景射线
        //   （LOS 层打不到 actor，实机表现为钩爪穿过敌人打到身后地面）。
        if (g_resolved && g_target) {
            const auto tp = g_target->GetPosition();
            a_io.origin = a_origin;
            a_io.path.clear();
            a_io.anchor = RE::NiPoint3(tp.x, tp.y, tp.z + Settings::targetZOffset);
            a_io.hit = true;
            const float d = (a_io.anchor - a_origin).Length();
            a_io.tEnd = std::clamp(d / Settings::speed, 0.02f, 1.2f);
            a_io.path.push_back({ 0.0f, a_origin });
            a_io.path.push_back({ a_io.tEnd, a_io.anchor });
            if (Settings::hookLog) {
                logger::info("[钩爪 #{}] 锁定目标钩点：飞行 {:.3f} s，{}，目标 ({:.0f}, {:.0f}, {:.0f})",
                    a_io.serial, a_io.tEnd, g_pullTarget ? "拉目标" : "自拉", tp.x, tp.y, tp.z);
            }
            return;
        }
        // 4.4.0：镜头 1 次 + 发射器到瞄点 1 次射线（4.2.0 的两次射线方案，不卡顿）；
        //   第二次未命中时改用轻量强制下落找实体落点，钩爪不再停在半空。
        a_io.origin = a_origin;
        a_io.path.clear();
        const auto hookHit = Raycast(a_player, a_origin, aim);
        const auto dir = ClampPitch(Normalize(aim - a_origin), yaw);
        int  layer = hookHit.layer;
        int  rays = cameraAim ? 2 : 1;
        bool dropped = false;
        if (hookHit.hit) {
            a_io.anchor = hookHit.point;
            a_io.hit = true;
            const float dist = (a_io.anchor - a_origin).Length();
            a_io.tEnd = std::clamp(dist / Settings::speed, 0.02f, 1.2f);
            a_io.path.push_back({ 0.0f, a_origin });
            a_io.path.push_back({ a_io.tEnd, a_io.anchor });
        } else if (Settings::forceDrop) {
            dropped = true;
            const float tStraight = Settings::range / Settings::speed;
            const auto drop = ForceDrop(a_player, a_origin, dir, tStraight);
            rays += drop.rays;
            layer = drop.layer;
            a_io.path.push_back({ 0.0f, a_origin });
            a_io.path.push_back({ tStraight, a_origin + dir * Settings::range });
            for (const auto& smp : drop.samples) {
                a_io.path.push_back(smp);
            }
            a_io.anchor = drop.point;
            a_io.hit = drop.hit;
            a_io.tEnd = a_io.path.back().t;
        } else {
            a_io.anchor = aim;
            a_io.hit = false;
            const float dist = (a_io.anchor - a_origin).Length();
            a_io.tEnd = std::clamp(dist / Settings::speed, 0.02f, 1.2f);
            a_io.path.push_back({ 0.0f, a_origin });
            a_io.path.push_back({ a_io.tEnd, a_io.anchor });
        }
        if (Settings::hookLog) {
            const float hx = a_io.anchor.x - pos.x, hy = a_io.anchor.y - pos.y;
            logger::info("[钩爪 #{}] 出膛轨迹：{}，朝向 {:.1f}°，飞行 {:.3f} s，{}，钩点水平 {:.0f}、高差 {:.0f}，碰撞层 {}，强制下落 {}，射线 {} 次；角色 ({:.0f}, {:.0f}, {:.0f})",
                a_io.serial, cameraAim ? "镜头准心" : "固定前方", yaw * 57.29578f, a_io.tEnd,
                a_io.hit ? "钩住" : "没碰到（停在空中）", std::sqrt(hx * hx + hy * hy), a_io.anchor.z - pos.z,
                layer, dropped ? "是" : "否", rays, pos.x, pos.y, pos.z);
        }
    }

    void OnTargetHit()
    {
        if (!g_resolved || !g_pullTarget || !g_target) {
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* target = g_target.get();
        if (!player || !target || target->IsDead(true)) {
            return;
        }
        if (g_dragSpell) {
            if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
                caster->CastSpellImmediate(g_dragSpell, false, target, 1.0f, false, 0.0f, player);
            }
        }
        const auto pp = player->GetPosition(), tp = target->GetPosition();
        const RE::NiPoint3 flat{ tp.x - pp.x, tp.y - pp.y, 0.0f };
        const float h = flat.Length();
        const float stop = Settings::pullStopGap;
        if (h > stop + 1.0f) {
            target->SetPosition(RE::NiPoint3(pp.x + flat.x / h * stop, pp.y + flat.y / h * stop, tp.z), true);
        }
        if (Settings::hookLog) {
            logger::info("[钩爪] 拉目标到身前：原距 {:.0f}，停在 {:.0f}", h, stop);
        }
    }

    std::uint32_t CurrentSerial()
    {
        std::lock_guard l(g_lock);
        return g_shot.serial;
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
