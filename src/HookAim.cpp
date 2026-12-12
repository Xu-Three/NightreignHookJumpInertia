// HookAim.cpp：钩爪瞄准、目标解析、出膛回调与拉目标牵引（4.11.4 约 1000 行）。按仓库规范说明未拆分：
//   共享 g_shot / g_targets / g_drag / g_published 等按发缓存状态，跨 TU 拆分需额外线程同步与接口、竞态风险更高；后续膨胀再拆 HookDrag.*。
#include "HookAim.h"
#include "HookAirProbe.h"
#include "HookAttackGuard.h"
#include "HookFacing.h"
#include "HookPull.h"
#include "Settings.h"
#include "TrueDirectionalMovementAPI.h"

#include <map>

namespace HookAim
{
    namespace
    {
        // 4.6.0：目标状态按施放序号缓存，连发（日志实测 0.6 s 内有两发）不会串台。
        struct TargetState
        {
            RE::NiPointer<RE::Actor> target;
            bool   resolved = false;      // 解析任务已跑完
            bool   pull = false;          // Mass <= 阈值 → 拉目标
            bool   cancelled = false;     // 被后一发接管
            bool   cooldownAtCast = false; // 冷却末尾追加时，出膛前原冷却可能已经结束。
            bool   airborne = false;      // 4.8.0：施放时由物理状态钩子判定离地
            float  mass = 0.0f;
            float  distance = 0.0f;
        };

        // 4.6.0：平滑牵引（只在主循环 Tick 中读写，不需要锁）。
        struct DragState
        {
            bool   active = false;
            std::uint32_t serial = 0;
            RE::NiPointer<RE::Actor> target;
            RE::NiPoint3 from{}, to{};
            Clock::time_point start{};
            float  duration = 0.3f;
            float  nextLog = 0.1f;
        };

        RE::EffectSetting* g_marker = nullptr;
        std::mutex         g_lock;
        Shot               g_shot;
        int                g_camAxis = -1;   // 镜头根节点哪一列是前方（自动判别，记一次日志）
        // 4.5.0：TDM 锁定目标与质量分流（1.3.0 规则，环战技前置）。
        TDM_API::IVTDM2*        g_tdm = nullptr;
        RE::SpellItem*          g_dragSpell = nullptr;   // EldenSkyrim.esp:00B907 RimImpact_Drag
        RE::SpellItem*          g_markSpell = nullptr;   // 本插件：拉目标动作标记
        RE::SpellItem*          g_lockMarkSpell = nullptr;   // 4.7.0：锁定但不拉拽自拉标记
        RE::SpellItem*          g_breakAttackSpell = nullptr; // 4.7.0：000D71（Self，给玩家）
        RE::SpellItem*          g_blockBrokenSpell = nullptr; // 4.7.0：00B910（Touch，给目标）
        RE::SpellItem*          g_airCastSpell = nullptr;     // 4.8.0：本插件 B56 空中施放标记
        RE::SpellItem*          g_artJumpSpell = nullptr;     // 4.12.3：B70 派生钩爪跳专用机械特效
        RE::SpellItem*          g_artOffSpell = nullptr;      // 4.12.4：B3E 收起机械特效（驱散常规）
        RE::EffectSetting*      g_airCastMark = nullptr;      // 4.9.1：B55（地面分支驱散上一发残留）
        RE::EffectSetting*      g_cooldown1 = nullptr;        // 4.19.1：B58 共享冷却，B59 免费追加机会
        RE::EffectSetting*      g_cooldown2 = nullptr;
        bool                    g_tokenWarned = false;        // 4.9.1：旧令牌绕过冷却只警告一次（主循环访问）
        std::map<std::uint32_t, TargetState> g_targets;  // 4.6.0：只保留最近 4 发
        Shot               g_published;                  // 4.6.0：Tick 算好的轨迹，HookPuppet 取用
        RE::NiPoint3       g_launchPoint{};              // 4.6.0：HookPuppet 收集到的真实出膛点
        std::uint32_t      g_launchSerial = 0;
        bool               g_launchValid = false;
        DragState          g_drag;                        // 只由主循环 Tick 访问
        std::atomic<bool>  g_dragCancel{ false };         // OnCast（事件线程）通知取消上一发牵引

        // 4.7.0：钩爪到达锚点（第 1 次判定）时施放破防，不含伤害；只由主循环 Tick 访问。
        struct BreakState
        {
            bool active = false, fired = false;
            std::uint32_t serial = 0;
            float at = 0.0f;                 // 相对剪辑开始的时间 = launch + tEnd + 0.02
            RE::NiPointer<RE::Actor> target;
        };
        BreakState g_break;

        TargetState GetTarget(std::uint32_t a_serial)
        {
            std::lock_guard l(g_lock);
            const auto it = g_targets.find(a_serial);
            return it != g_targets.end() ? it->second : TargetState{};
        }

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
        // 4.10.8 D2：起点距离 / 下落上限改为参数，地面调用仍传 fRange / fDropMaxFall（零回归）。
        DropResult ForceDrop(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_origin,
            const RE::NiPoint3& a_dir, float a_tStraight, float a_startDist, float a_maxFall)
        {
            DropResult r;
            const float dt = (std::max)(Settings::dropStepTime, 0.02f);
            const int   steps = std::clamp(Settings::dropSteps, 1, 8);
            const auto  vh0 = RE::NiPoint3(a_dir.x, a_dir.y, 0.0f) * (Settings::speed * Settings::dropKeep);
            const float vz0 = a_dir.z * Settings::speed * Settings::dropKeep;
            RE::NiPoint3 p = a_origin + a_dir * a_startDist;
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
                if (-fall > a_maxFall || dropT > Settings::maxDropTime) {
                    break;
                }
            }
            r.point = p;
            return r;
        }

        // 4.9.1：地面分支起手（主线程任务内，与 B08 施加同一帧左右）。
        //   ① 驱散上一发空中施放残留的 B55（1 s）：否则「空中施放后 1 s 内地面施放」时 NWSHookStart 会误判为空中、
        //      整段跳过 PlayIdle，只射出钩爪没有动作。本发是地面分支，B55 必然是上一发留下的。
        //   ② 发起手停止事件（原 NWSHookStart 里 5 次 SendAnimationEvent，每次与帧同步约 44 ms）。
        //   这两步都早于 B01 脚本 OnEffectStart（实测 B01 晚于 B08 施加 89~198 ms），脚本随后只做空中判断与 PlayIdle。
        void GroundStart(RE::PlayerCharacter* a_player, std::uint32_t a_serial)
        {
            int dispelled = 0;
            if (g_airCastMark) {
                if (auto* mt = a_player->AsMagicTarget()) {
                    std::vector<RE::ActiveEffect*> stale;
                    if (auto* list = mt->GetActiveEffectList()) {
                        for (auto* ae : *list) {
                            if (ae && ae->GetBaseObject() == g_airCastMark) {
                                stale.push_back(ae);
                            }
                        }
                    }
                    for (auto* ae : stale) {   // 先收集再驱散：驱散会改动效果列表
                        ae->Dispel(true);
                        ++dispelled;
                    }
                }
            }
            for (const auto& e : Settings::startStopEvents) {
                a_player->NotifyAnimationGraph(RE::BSFixedString(e.c_str()));
            }
            if (Settings::hookLog) {
                logger::info("[钩爪 #{}] 地面起手：停止事件 {} 个已同帧发出{}", a_serial, Settings::startStopEvents.size(),
                    dispelled ? "，驱散上一发空中标记残留" : "");
            }
        }

        // 4.5.0 / 4.6.0：施放瞬间在主线程解析 TDM 锁定目标，按序号写入状态表；
        //   早于 OAR 选动作（剪辑开始约在施放后 0.4 s）。各过滤分支都留原因日志，便于区分「没锁定」和「被过滤」。
        void ResolveTarget(std::uint32_t a_serial)
        {
            TargetState st;
            st.resolved = true;
            auto* player = RE::PlayerCharacter::GetSingleton();
            // 4.8.0 定稿：不读会闪烁的 bInJumpState，改由 HookPull 的空中 / 起跳物理钩子维护离地标志。
            //   空中施放标记必须在所有 skip 之前挂（未锁定空中也要），OAR 在动作开始时判断一次。
            if (player && g_cooldown1) {
                auto* target = player->AsMagicTarget();
                st.cooldownAtCast = target && target->HasMagicEffect(g_cooldown1);
            }
            st.airborne = HookAttackGuard::Resolve(HookPull::IsInAir(), player, g_shot.cast);
            // 4.11.3 诊断标记：本发判据 + B56 施放结果回读写进一行，只加日志、不改判定。
            auto* mt = player ? player->AsMagicTarget() : nullptr;
            const bool markBefore = mt && g_airCastMark && mt->HasMagicEffect(g_airCastMark);
            bool castTried = false;
            if (st.airborne && player && g_airCastSpell && a_serial == CurrentSerial()) {
                if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
                    caster->CastSpellImmediate(g_airCastSpell, false, player, 1.0f, false, 0.0f, player);
                    castTried = true;
                }
            }
            const bool markAfter = mt && g_airCastMark && mt->HasMagicEffect(g_airCastMark);
            if (Settings::airDiag && Settings::hookLog) {
                logger::info("[施放诊断 #{}] 物理离地 {}，B56 已发 {}，记录/施法器 {}/{}，B55 前 {} → 后 {}，分支 {}",
                    a_serial, st.airborne ? "是" : "否", castTried ? "是" : "否", g_airCastSpell ? "有" : "无",
                    player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant) ? "有" : "无", markBefore ? "有" : "无", markAfter ? "有" : "无", st.airborne ? "空中" : "地面");
            }
            if (!st.airborne && player && a_serial == CurrentSerial()) {
                GroundStart(player, a_serial);
            }
            auto store = [&]() {
                std::lock_guard l(g_lock);
                g_targets[a_serial] = st;
                // 4.10.0 热修二十四：只淘汰最旧发，绝不淘汰本发。读档后 serial 归零、map 残留高位 key 时，
                //   erase(begin()) 会误删刚写入的本发状态（拉目标 / 锁定钩点 / 破防静默失效）。
                while (g_targets.size() > 4) {
                    auto it = g_targets.begin();
                    if (it->first == a_serial && g_targets.size() > 1) {
                        ++it;
                    }
                    g_targets.erase(it);
                }
            };
            auto skip = [&](const char* a_why) {
                if (Settings::hookLog) {
                    logger::info("[钩爪 #{}] 目标解析跳过：{}", a_serial, a_why);
                }
                store();
            };
            if (!Settings::targetPull) {
                skip("bTargetPull=0");
                return;
            }
            if (!g_tdm) {
                skip("TDM 接口不可用");
                return;
            }
            if (!player || !g_tdm->GetTargetLockState()) {
                skip("未锁定目标");
                return;
            }
            auto ptr = g_tdm->GetCurrentTarget().get();
            RE::Actor* target = ptr.get();
            if (!target || target == player || target->IsDead(true)) {
                skip("目标无效 / 已死");
                return;
            }
            const auto pp = player->GetPosition(), tp = target->GetPosition();
            const RE::NiPoint3 flat{ tp.x - pp.x, tp.y - pp.y, 0.0f };
            if (flat.Length() > Settings::targetMaxRange) {
                skip("超出 fTargetMaxRange");
                return;
            }
            bool los = false;
            if (!player->HasLineOfSight(target, los) || !los) {
                skip("无视线 LOS");
                return;
            }
            float mass = 999.0f;
            if (auto* av = target->AsActorValueOwner()) {
                mass = av->GetActorValue(RE::ActorValue::kMass);
            }
            st.target = ptr;
            st.mass = mass;
            st.distance = flat.Length();
            st.pull = mass <= Settings::targetMassLimit;
            // 4.8.0 定稿：空中不设计拉人分支，一律统一自拉（不分质量 / 格挡）。
            if (st.airborne && st.pull) {
                st.pull = false;
                if (Settings::hookLog) {
                    logger::info("[钩爪 #{}] 空中施放：不拉人，统一按钩点水平自拉", a_serial);
                }
            }
            // 4.7.0：格挡中的目标不会被拉近，按重目标自拉处理（原版：破坏防御力量可观，但拉不动）
            if (st.pull && target->IsBlocking()) {
                st.pull = false;
                if (Settings::hookLog) {
                    logger::info("[钩爪 #{}] 目标格挡中，不拉拽，按锁定自拉处理", a_serial);
                }
            }
            // 只有仍是最新一发才施放标记：旧发的延迟任务不会给新发挂上标记
            if (a_serial == CurrentSerial()) {
                if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
                    if (st.pull && g_markSpell) {
                        caster->CastSpellImmediate(g_markSpell, false, player, 1.0f, false, 0.0f, player);
                    } else if (!st.pull && g_lockMarkSpell) {
                        // 4.7.0 方案 A：锁定但不拉拽 → 换根位移清零动作，由 HookPull 按钩点驱动
                        caster->CastSpellImmediate(g_lockMarkSpell, false, player, 1.0f, false, 0.0f, player);
                    }
                }
            }
            if (Settings::hookLog) {
                logger::info("[钩爪 #{}] 锁定目标：质量 {:.1f}，距离 {:.0f}，{}", a_serial, mass, flat.Length(),
                    st.pull ? "拉目标（原地动作）" : "锁定自拉（按钩点驱动）");
            }
            store();
        }

        void OnCast(Clock::time_point a_eventTime)
        {
            std::lock_guard l(g_lock);
            // 4.6.0：新发接管旧发——旧发的目标状态标为取消，未完成的平滑牵引由 TickDrag 收尾
            if (g_shot.serial) {
                const auto it = g_targets.find(g_shot.serial);
                if (it != g_targets.end()) {
                    it->second.cancelled = true;
                }
            }
            Shot shot;
            shot.serial = g_shot.serial + 1;
            shot.cast = a_eventTime;
            shot.launch = Settings::pullLaunch;
            shot.release = Settings::pullRelease;
            shot.back = Settings::pullBack;
            g_shot = std::move(shot);
            g_launchValid = false;
            g_published = Shot{};
            g_dragCancel = true;
            HookPull::OnCast();   // 4.11.1：清「自本发施放以来落地过」标志（早于任何落地 / Begin）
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
                // 4.5.0 / 4.6.0：目标解析与拉目标标记施放必须早于 OAR 选动作，排到主线程（同 HookFacing）；
                //   捕获施放序号，连发时旧任务只写自己的槽，不会覆盖新发目标。
                const auto serial = CurrentSerial();
                if (auto* tasks = SKSE::GetTaskInterface()) {
                    tasks->AddTask([serial]() { ResolveTarget(serial); });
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
                    if (a_event && a_event->tag.c_str()) {
                        HookAttackGuard::OnGraphEvent(a_event->tag.c_str());
                    }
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
                        logger::info("[钩爪 #{}] 剪辑开始（施放后 {:.3f} s，[施放诊断] 此刻物理离地 {}）",
                            g_shot.serial, since, HookPull::IsInAir() ? "是" : "否");
                    }
                } else if (g_shot.serial && g_shot.fallback && since < 1.5f) {
                    // 4.9.1：兜底之后真实事件才到。出膛回调还没触发就按真实时刻重新对齐（出膛 / 转向 / 拉拽 / 木偶都随之后移）；
                    //   已出膛则只记一行，不再挪时间轴（避免已发布的轨迹与拉拽时刻前后不一）。
                    g_shot.fallback = false;
                    if (!g_shot.fired) {
                        g_shot.start = now;
                    }
                    if (Settings::hookLog) {
                        logger::info("[钩爪 #{}] 剪辑开始晚于兜底（施放后 {:.3f} s）：{}", g_shot.serial, since,
                            g_shot.fired ? "已出膛，时间轴不再调整" : "已按真实时刻重新对齐");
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
        g_lockMarkSpell = dh ? dh->LookupForm<RE::SpellItem>(Settings::lockMarkSpell, Settings::plugin) : nullptr;
        g_breakAttackSpell = dh ? dh->LookupForm<RE::SpellItem>(Settings::breakAttackSpell, "EldenSkyrim.esp") : nullptr;
        g_blockBrokenSpell = dh ? dh->LookupForm<RE::SpellItem>(Settings::blockBrokenSpell, "EldenSkyrim.esp") : nullptr;
        g_airCastSpell = dh ? dh->LookupForm<RE::SpellItem>(Settings::airCastSpell, Settings::plugin) : nullptr;
        g_artJumpSpell = dh ? dh->LookupForm<RE::SpellItem>(Settings::artJumpSpell, Settings::plugin) : nullptr;
        g_artOffSpell = dh ? dh->LookupForm<RE::SpellItem>(Settings::artOffSpell, Settings::plugin) : nullptr;
        g_airCastMark = dh ? dh->LookupForm<RE::EffectSetting>(Settings::airCastMarkID, Settings::plugin) : nullptr;
        g_cooldown1 = dh ? dh->LookupForm<RE::EffectSetting>(Settings::cooldown1ID, Settings::plugin) : nullptr;
        g_cooldown2 = dh ? dh->LookupForm<RE::EffectSetting>(Settings::cooldown2ID, Settings::plugin) : nullptr;
        logger::info("[钩爪] 空中标记效果 {}，共享冷却 {}，追加标记 {}", g_airCastMark ? "OK" : "无",
            g_cooldown1 ? "OK" : "无", g_cooldown2 ? "OK" : "无");
        logger::info("[钩爪] TDM {}，牵引硬直 {}，拉目标标记 {}，锁定自拉标记 {}，破防 {}/{}，空中标记 {}",
            g_tdm ? "OK" : "无", g_dragSpell ? "OK" : "无", g_markSpell ? "OK" : "无", g_lockMarkSpell ? "OK" : "无",
            g_breakAttackSpell ? "OK" : "无", g_blockBrokenSpell ? "OK" : "无", g_airCastSpell ? "OK" : "无");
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
            // 4.10.0 热修二十四：读档后 serial 从 0 重新计数，目标状态与出膛轨迹等跨会话状态一并清空，
            //   否则残留的高位 serial 会让 store() 淘汰掉本发状态，拉目标 / 锁定钩点 / 破防全部静默失效。
            g_shot = Shot{};
            g_targets.clear();
            g_published = Shot{};
            g_launchValid = false;
            g_launchSerial = 0;
            g_launchPoint = {};
            g_dragCancel = true;
        }
        g_drag = DragState{};      // 只由主循环 Tick 访问：读档时正在进行的平滑牵引立即作废
        g_break = BreakState{};    // 只由主循环 Tick 访问：待命中的破防立即作废
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            player->AddAnimationGraphEventSink(GraphSink::Get());
        }
    }

    void Trace(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_origin, Shot& a_io)
    {
        const auto pos = a_player->GetPosition();
        const float yaw = a_player->GetAngleZ();
        const auto ts = GetTarget(a_io.serial);
        // 4.10.9 A+B：角色位移仍纯水平（只钳 anchor.z 供拉拽 / TDM 转向用），
        //   钩爪 / 钩索视觉的 path 保留 3D 下坠；只在空中生效，地面 4.4.0 强制下落不变。
        auto clampAir = [&]() {
            if (!ts.airborne) {
                return;
            }
            a_io.anchor.z = a_origin.z;
            if (a_io.path.empty()) {
                const RE::NiPoint3 flat{ a_io.anchor.x - a_io.origin.x, a_io.anchor.y - a_io.origin.y, 0.0f };
                a_io.tEnd = std::clamp(flat.Length() / Settings::speed, 0.02f, 1.2f);
                return;
            }
            a_io.path.front().p = a_origin;   // A3：首点对齐真实出膛点
            for (std::size_t i = 1; i < a_io.path.size(); ++i) {
                // B 硬约束：空中轨迹 Z 单调不增，杜绝「绳索反而更朝上」
                a_io.path[i].p.z = (std::min)(a_io.path[i].p.z, a_io.path[i - 1].p.z);
            }
            a_io.tEnd = a_io.path.back().t;   // 飞行时间用真实时间轴，避免 PathAt 时间戳倒退
        };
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
        // 4.8.0 曾把空中瞄点钳到出膛高度，让第二次射线跟着变成水平线。
        //   实机问题（23:15–23:16 一轮）：视角朝下跳起时，水平射线从胸口高度射出、永远打不到脚下地面，
        //   钩点水平距离只剩 7 / 31 / 59 / 161 / 234 / 395 / 660，全部「水平射线未命中」→ 不位移。
        //   4.8.1 改为：命中判定保留镜头准心的 3D 方向，只有 clampAir() 把视觉 / 拉拽钳平。
        //   bAirFlatAim=1 可回退到 4.8.0 的水平判定，便于 A/B 对比。
        if (ts.airborne && Settings::airFlatAim) {
            aim.z = a_origin.z;
        }
        // 4.5.0 / 4.6.0：轻目标（或 bHeavySnap=1）钩点直接取目标身上，跳过 LOS 层场景射线
        //   （LOS 层打不到 actor，实机表现为钩爪穿过敌人打到身后地面）。
        //   Mass > 阈值且 bHeavySnap=0 时不进此分支：钩点贴脸但玩家仍固定前冲 1375 会违和。
        // 4.8.0：空中锁定目标也走钩点分支（不依赖 bHeavySnap），只取目标的水平方向、Z 钳平到出膛高度。
        if (ts.resolved && ts.target && !ts.cancelled && (ts.pull || Settings::heavySnap || ts.airborne)) {
            const auto tp = ts.target->GetPosition();
            a_io.origin = a_origin;
            a_io.path.clear();
            a_io.anchor = RE::NiPoint3(tp.x, tp.y, tp.z + Settings::targetZOffset);
            a_io.hit = true;
            clampAir();      // 先取水平锚点；锁定目标钩点仍是水平视觉
            const float d = (a_io.anchor - a_origin).Length();
            a_io.tEnd = std::clamp(d / Settings::speed, 0.02f, 1.2f);
            a_io.path.push_back({ 0.0f, a_origin });
            a_io.path.push_back({ a_io.tEnd, a_io.anchor });
            if (Settings::airDiag && ts.airborne && Settings::hookLog) {
                logger::info("[钩爪 #{}] 空中锚点钳平到出膛高度 {:.0f}（钩爪 / 钩索水平）", a_io.serial, a_origin.z);
            }
            if (Settings::hookLog) {
                const char* mode = ts.pull ? "拉目标" : (ts.airborne ? "空中自拉（不拉人）" : "自拉（重目标 bHeavySnap=1）");
                logger::info("[钩爪 #{}] 锁定目标钩点：飞行 {:.3f} s，{}，目标 ({:.0f}, {:.0f}, {:.0f})",
                    a_io.serial, a_io.tEnd, mode, tp.x, tp.y, tp.z);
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
        // 4.10.9 A1+A2：空中多点向下探测，钩住真实实体就给 3D 下坠轨迹；失败回落到 4.10.8 的链路。
        //   定稿第 3 条「未命中不位移」不变 —— 钩点始终来自射线命中，位移仍由 HookPull 决定。
        bool airProbed = false;
        if (ts.airborne && Settings::airDownProbe) {
            const RE::NiPoint3 cur{ hookHit.point.x - a_origin.x, hookHit.point.y - a_origin.y, 0.0f };
            auto pr = HookAirProbe::Probe(a_player, a_origin, dir, hookHit.hit ? cur.Length() : 0.0f,
                [a_player](RE::PlayerCharacter*, const RE::NiPoint3& a_from, const RE::NiPoint3& a_to) -> HookAirProbe::DownHit {
                    const auto h = Raycast(a_player, a_from, a_to);
                    return { h.hit, h.point, h.layer };
                });
            rays += pr.rays;
            if (pr.ok) {
                a_io.origin = a_origin;
                a_io.path = std::move(pr.path);
                a_io.anchor = pr.anchor;
                a_io.hit = true;
                a_io.tEnd = pr.tEnd;
                layer = pr.layer;
                dropped = true;
                airProbed = true;
                if (Settings::airDiag && Settings::hookLog) {
                    logger::info("[钩爪 #{}] 空中探测：可扎点 {:.0f}，落点高差 {:.0f}，射线 {} 次，3D 下坠轨迹",
                        a_io.serial, pr.dist, -pr.fall, pr.rays);
                }
            }
        }
        if (airProbed) {
            // 轨迹已由 HookAirProbe::Probe 填好
        } else if (hookHit.hit) {
            a_io.anchor = hookHit.point;
            a_io.hit = true;
            const float dist = (a_io.anchor - a_origin).Length();
            a_io.tEnd = std::clamp(dist / Settings::speed, 0.02f, 1.2f);
            a_io.path.push_back({ 0.0f, a_origin });
            a_io.path.push_back({ a_io.tEnd, a_io.anchor });
        } else if (Settings::forceDrop && !ts.airborne) {
            dropped = true;
            const float tStraight = Settings::range / Settings::speed;
            const auto drop = ForceDrop(a_player, a_origin, dir, tStraight, Settings::range, Settings::dropMaxFall);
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
        } else if (Settings::forceDrop && ts.airborne) {
            // 4.10.8 D2：平视跳起时 3D 判定射线打不到实体，空中从更近的水平距离开始下坠找实体；
            //   下坠上限可用出膛点正下方的地面落差自适应放宽。抬头时只压平下坠起点方向，3D 判定 aim 不变。
            dropped = true;
            RE::NiPoint3 airDir = dir;
            if (airDir.z > 0.0f) {
                airDir.z = 0.0f;
                airDir = Normalize(airDir);
            }
            const float airStart = (std::min)(Settings::airDropStart, Settings::range);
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
                        a_io.serial, down.hit ? "有地面" : "无地面",
                        down.hit ? a_origin.z - down.point.z : 0.0f, airMaxFall);
                }
            }
            const float tAir = airStart / Settings::speed;
            const auto drop = ForceDrop(a_player, a_origin, airDir, tAir, airStart, airMaxFall);
            rays += drop.rays;
            layer = drop.layer;
            a_io.path.push_back({ 0.0f, a_origin });
            a_io.path.push_back({ tAir, a_origin + airDir * airStart });
            for (const auto& smp : drop.samples) {
                a_io.path.push_back(smp);
            }
            a_io.anchor = drop.point;
            a_io.hit = drop.hit;
            a_io.tEnd = a_io.path.back().t;
            if (Settings::airDiag && Settings::hookLog) {
                logger::info("[钩爪 #{}] 空中下坠：起点 {:.0f}，阶梯 {} 次，落点高差 {:.0f}，{}",
                    a_io.serial, airStart, drop.rays, a_io.anchor.z - a_origin.z,
                    drop.hit ? "钩住" : "未命中（不位移）");
            }
        } else {
            a_io.anchor = aim;
            a_io.hit = false;
            const float dist = (a_io.anchor - a_origin).Length();
            a_io.tEnd = std::clamp(dist / Settings::speed, 0.02f, 1.2f);
            a_io.path.push_back({ 0.0f, a_origin });
            a_io.path.push_back({ a_io.tEnd, a_io.anchor });
        }
        clampAir();   // 4.10.9：各路径统一取水平锚点，并约束空中 path 的 Z 单调不增（保留 3D 下坠）
        if (Settings::airDiag && ts.airborne && Settings::hookLog) {
            logger::info("[钩爪 #{}] 空中轨迹：3D 判定{}，锚点 Z 取水平基准 {:.0f}（钩爪 / 钩索按 3D 轨迹）",
                a_io.serial, a_io.hit ? "命中" : "未命中（不位移，保留跳跃惯性）", a_origin.z);
        }
        if (Settings::hookLog) {
            const float hx = a_io.anchor.x - pos.x, hy = a_io.anchor.y - pos.y;
            logger::info("[钩爪 #{}] 出膛轨迹：{}，朝向 {:.1f}°，飞行 {:.3f} s，{}，钩点水平 {:.0f}、高差 {:.0f}，碰撞层 {}，强制下落 {}，射线 {} 次；角色 ({:.0f}, {:.0f}, {:.0f})",
                a_io.serial, cameraAim ? "镜头准心" : "固定前方", yaw * 57.29578f, a_io.tEnd,
                a_io.hit ? "钩住" : "没碰到（停在空中）", std::sqrt(hx * hx + hy * hy), a_io.anchor.z - pos.z,
                layer, dropped ? "是" : "否", rays, pos.x, pos.y, pos.z);
        }
    }

    // 4.6.0：平滑牵引，每帧由 Tick() 在主线程驱动。目标处于 RimImpact_Drag 硬直期间，
    //   逐帧写 SetPosition（第二参数 true 更新角色控制器）；日志同时记录期望 / 实际偏差，判断是否被 AI 抢回。
    void TickDrag()
    {
        if (g_dragCancel.exchange(false)) {
            if (g_drag.active && Settings::hookLog) {
                logger::info("[牵引 #{}] 被新一次施放接管", g_drag.serial);
            }
            g_drag = DragState{};
        }
        if (!g_drag.active) {
            return;
        }
        auto* target = g_drag.target.get();
        if (!target || target->IsDead(true)) {
            if (Settings::hookLog) {
                logger::info("[牵引 #{}] 目标失效，提前结束", g_drag.serial);
            }
            g_drag = DragState{};
            return;
        }
        const float elapsed = std::chrono::duration<float>(Clock::now() - g_drag.start).count();
        const float u = std::clamp(elapsed / (std::max)(g_drag.duration, 0.01f), 0.0f, 1.0f);
        const float e = u * u * (3.0f - 2.0f * u);
        const auto want = g_drag.from + (g_drag.to - g_drag.from) * e;
        target->SetPosition(want, true);
        if (Settings::hookLog && elapsed >= g_drag.nextLog) {
            const auto actual = target->GetPosition();
            logger::info("[牵引 #{}] {:.2f} s：期望 ({:.0f}, {:.0f})，实际 ({:.0f}, {:.0f})，偏差 {:.1f}",
                g_drag.serial, elapsed, want.x, want.y, actual.x, actual.y,
                RE::NiPoint3(actual.x - want.x, actual.y - want.y, 0.0f).Length());
            g_drag.nextLog = elapsed + 0.1f;
        }
        if (u >= 1.0f) {
            target->SetPosition(g_drag.to, true);
            const auto actual = target->GetPosition();
            if (Settings::hookLog) {
                logger::info("[牵引 #{}] 完成：终点偏差 {:.1f}", g_drag.serial,
                    RE::NiPoint3(actual.x - g_drag.to.x, actual.y - g_drag.to.y, 0.0f).Length());
            }
            g_drag = DragState{};
        }
    }

    // 4.6.0：出膛回调独立于 ARTO 木偶实例（4.5.1 的 -Pull 动作缺特效时整条链路会被跳过）。
    // 4.7.0 第 1 次判定：钩爪到达锚点时只施放破防，不造成伤害。
    //   000D71 AttackBlockBroken 是 Self 投送（给玩家「本次攻击无视格挡」），
    //   00B910 RimImpact_BlockBroken 是 Touch（让目标格挡失效 2 s）。
    void TickBreak()
    {
        if (!g_break.active || g_break.fired) {
            return;
        }
        Shot s;
        if (!Get(s) || s.serial != g_break.serial) {
            g_break = BreakState{};   // 新一发接管，旧的待命中作废
            return;
        }
        const float t = std::chrono::duration<float>(Clock::now() - s.start).count();
        if (t < g_break.at) {
            return;
        }
        g_break.fired = true;
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* target = g_break.target.get();
        if (!player || !target || target->IsDead(true)) {
            return;
        }
        if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
            if (g_breakAttackSpell) {
                caster->CastSpellImmediate(g_breakAttackSpell, false, player, 1.0f, false, 0.0f, player);
            }
            if (g_blockBrokenSpell) {
                caster->CastSpellImmediate(g_blockBrokenSpell, false, target, 1.0f, false, 0.0f, player);
            }
        }
        if (Settings::hookLog) {
            logger::info("[钩爪 #{}] 命中破防：无视格挡 → 玩家，格挡失效 → 目标（无伤害判定）", g_break.serial);
        }
    }

    void Tick()
    {
        TickDrag();
        TickBreak();
        Shot s;
        if (!Get(s)) {
            return;
        }
        {
            std::lock_guard l(g_lock);
            if (g_shot.serial != s.serial || g_shot.fired) {
                return;
            }
        }
        const float t = std::chrono::duration<float>(Clock::now() - s.start).count();
        if (t < s.launch) {
            return;
        }
        {
            std::lock_guard l(g_lock);
            if (g_shot.fired) {
                return;
            }
            g_shot.fired = true;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return;
        }
        // 追加不重启计时。施放与出膛均无共享冷却时，才提示检查旧令牌。
        //   通常是旧存档里仍绑定环战技 CostBBSpell 的令牌（README 4.9.0「代价」）。只警告一次，不改行为。
        if (!g_tokenWarned && g_cooldown1 && g_cooldown2) {
            auto* mt = player->AsMagicTarget();
            if (mt && !mt->HasMagicEffect(g_cooldown1) && !mt->HasMagicEffect(g_cooldown2) &&
                !GetTarget(s.serial).cooldownAtCast) {
                g_tokenWarned = true;
                logger::warn("[钩爪 #{}] 本发没有挂上冷却：收藏栏令牌可能仍是旧存档里绑定 CostBBSpell 的实例，"
                             "请 player.removeitem / additem 重新获取钩爪射击令牌并重新加入收藏栏",
                    s.serial);
            }
        }
        // 出膛点优先用 HookPuppet 收集到的真实 NWS_LaunchPt；没收集到时用相对角色的估计点
        RE::NiPoint3 origin;
        {
            std::lock_guard l(g_lock);
            if (g_launchValid && g_launchSerial == s.serial) {
                origin = g_launchPoint;
            } else {
                const auto p = player->GetPosition();
                const float yaw = player->GetAngleZ();
                const float sn = std::sin(yaw), cs = std::cos(yaw);
                origin = { p.x + cs * Settings::mouthRight + sn * Settings::mouthAhead,
                    p.y - sn * Settings::mouthRight + cs * Settings::mouthAhead, p.z + Settings::mouthUp };
            }
        }
        Shot traj = s;
        Trace(player, origin, traj);
        if (Settings::aimTurn) {
            const auto p = player->GetPosition();
            const float fx = traj.anchor.x - p.x, fy = traj.anchor.y - p.y;
            if (fx * fx + fy * fy > 100.0f) {
                HookFacing::FaceYaw(std::atan2(fx, fy));
            }
        }
        const auto ts = GetTarget(s.serial);
        // 4.12.0：空中钩爪接触实体（3D 判定命中）后自动派生钩爪跳，贴原作「判定接触 → 钩爪跳姿态 + 自拉惯性」。
        //   只在出膛帧按实际轨迹判定，不依赖剪辑开播瞬间的物理状态或注入器 GO 时间窗；
        //   NWS_HookAirJumpGo 由注入器 HookJumpHitAuto Start 起手，起跳段 0 s 的 NWS_HookJumpGo 注解
        //   让 HookPull::BeginJump 接上沿朝向 888.65 的惯性。
        if (Settings::airJumpDerive && ts.airborne && traj.hit && !ts.cancelled && !ts.pull) {
            player->NotifyAnimationGraph(RE::BSFixedString("NWS_HookAirJumpGo"));
            // 4.12.3：派生帧施放提前时刻机械序列（B70 → ARTO B88/B89，mBegin 从这一帧起播），
            //   并把 Shot::release/back 按同一基准（相对 s.start）设为 t + JUMP_RELEASE/JUMP_BACK，
            //   让 HookPuppet 的 Hermite 收回与机械 NIF 的收纳段同步；4.12.1 的反向拉扯即因两者不同步。
            // 4.12.4：常规机械特效（B14 → ARTO B80/B81）其实在剪辑 0 s 注解已施放，它的 mBegin
            //   在 1.18~1.40 还会播一次收纳（实机「两次回收」）。故派生帧先施放 B3E（Dispel with
            //   Keywords = kw_art）驱散 B09/B0A，再施放 B70；顺序不能反（新特效也带 kw_art）。
            if (Settings::jumpDeriveArt && g_artJumpSpell) {
                if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
                    if (g_artOffSpell) {
                        caster->CastSpellImmediate(g_artOffSpell, false, player, 1.0f, false, 0.0f, player);
                    }
                    caster->CastSpellImmediate(g_artJumpSpell, false, player, 1.0f, false, 0.0f, player);
                }
                std::lock_guard l(g_lock);
                if (g_shot.serial == s.serial) {
                    g_shot.jumpVisual = true;
                    g_shot.release = t + Settings::jumpArtRelease;
                    g_shot.back = t + Settings::jumpArtBack;
                }
            }
            if (Settings::hookLog) {
                logger::info("[钩爪 #{}] 空中命中实体：自动派生钩爪跳（NWS_HookAirJumpGo）{}", s.serial,
                    Settings::jumpDeriveArt ? "，驱散常规机械特效 + 专用序列与提前松钩同帧" : "");
            }
        }
        // 4.7.0 方案 A：只有「锁定但不拉拽」（重目标 / 格挡中目标）才启用插件按钩点驱动；
        //   未锁定自拉仍用动作自带的 1375 前冲，拉目标由下面的 OnTargetHit 牵引。
        // 4.8.0 定稿：空中一律自拉，-Air / -AirLock / -AirLanded 三套动作的根位移都已清零，
        //   必须全部交给 HookPull 水平驱动；Begin() 里的 !hit 早退保证没钩到东西时不位移。
        if (!ts.cancelled && !ts.pull && (ts.airborne || (ts.resolved && ts.target))) {
            if (Settings::airDiag && ts.airborne && Settings::hookLog) {
                logger::info("[钩爪 #{}] 空中自拉交给 HookPull 水平驱动（未命中则不位移）", s.serial);
            }
            HookPull::Begin(player, traj, ts.airborne);   // 4.11.1：施放瞬间的 airborne，不是出膛帧的物理状态
        }
        // 4.7.0：钩爪到达锚点（launch + tEnd）时施放破防，无伤害；失衡由动作里的标记版注释承担
        if (Settings::breakOnHit && ts.resolved && ts.target && !ts.cancelled) {
            g_break = BreakState{};
            g_break.active = true;
            g_break.serial = s.serial;
            g_break.target = ts.target;
            g_break.at = traj.launch + traj.tEnd + 0.02f;
        }
        OnTargetHit(traj);
        {
            std::lock_guard l(g_lock);
            g_published = traj;
        }
    }

    bool GetTrajectory(std::uint32_t a_serial, Shot& a_out)
    {
        std::lock_guard l(g_lock);
        if (g_published.serial != a_serial) {
            return false;
        }
        a_out = g_published;
        return true;
    }

    void SetLaunchPoint(std::uint32_t a_serial, const RE::NiPoint3& a_pos)
    {
        std::lock_guard l(g_lock);
        g_launchPoint = a_pos;
        g_launchSerial = a_serial;
        g_launchValid = true;
    }

    bool GetDragAnchor(std::uint32_t a_serial, RE::NiPoint3& a_out)
    {
        if (!g_drag.active || g_drag.serial != a_serial || !g_drag.target) {
            return false;
        }
        const auto p = g_drag.target->GetPosition();
        a_out = { p.x, p.y, p.z + Settings::targetZOffset };
        return true;
    }

    void OnTargetHit(const Shot& a_shot)
    {
        const auto ts = GetTarget(a_shot.serial);
        if (!ts.resolved || !ts.pull || !ts.target || ts.cancelled) {
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* target = ts.target.get();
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
        // 4.6.0：目标已经比停距更近时不移动，也不再打印误导性的「拉目标到身前」
        if (h <= stop + 1.0f) {
            if (Settings::hookLog) {
                logger::info("[钩爪 #{}] 目标已在身前（原距 {:.0f} ≤ 停距 {:.0f}），跳过拉取", a_shot.serial, h, stop);
            }
            return;
        }
        const RE::NiPoint3 to{ pp.x + flat.x / h * stop, pp.y + flat.y / h * stop, tp.z };
        if (Settings::dragDuration <= 0.0f) {
            target->SetPosition(to, true);
            if (Settings::hookLog) {
                logger::info("[钩爪 #{}] 拉目标到身前（单次）：原距 {:.0f}，停在 {:.0f}", a_shot.serial, h, stop);
            }
            return;
        }
        if (g_drag.active && Settings::hookLog) {
            logger::info("[牵引 #{}] 被新一次命中接管", g_drag.serial);
        }
        g_drag = DragState{};
        g_drag.active = true;
        g_drag.serial = a_shot.serial;
        g_drag.target = ts.target;
        g_drag.from = tp;
        g_drag.to = to;
        g_drag.start = Clock::now();
        g_drag.duration = Settings::dragDuration;
        g_drag.nextLog = 0.1f;
        if (Settings::hookLog) {
            logger::info("[牵引 #{}] 开始：原距 {:.0f} → 停在 {:.0f}，用时 {:.2f} s",
                a_shot.serial, h, stop, g_drag.duration);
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
            g_shot.fallback = true;
            g_shot.start = g_shot.cast + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(Settings::startFallback));
            if (Settings::hookLog) {
                logger::warn("[钩爪 #{}] 没收到剪辑开始事件，按施放后 {:.2f} s 对齐（[施放诊断] 此刻物理离地 {}，本发无钩爪动作开播）",
                    g_shot.serial, Settings::startFallback, HookPull::IsInAir() ? "是" : "否");
            }
        }
        a_out = g_shot;
        return true;
    }
}
