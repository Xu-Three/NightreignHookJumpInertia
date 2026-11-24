#include "HookAim.h"
#include "Settings.h"

namespace HookAim
{
    namespace
    {
        constexpr float kStep = 1.0f / 240.0f;

        RE::EffectSetting* g_marker = nullptr;
        std::mutex         g_lock;
        Shot               g_shot;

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

        // 直线 range → 急速下落；碰到东西停在那里，fMaxDropTime 内没碰到停在空中
        bool Simulate(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_origin, const RE::NiPoint3& a_dir, Shot& a_shot, int& a_layer)
        {
            a_shot.path.clear();
            a_shot.path.push_back({ 0.0f, a_origin });
            RE::NiPoint3 p = a_origin, v = a_dir * Settings::speed, vh0{};
            float traveled = 0.0f, dropT = 0.0f, vz0 = 0.0f;
            bool  drop = false;
            for (float t = 0.0f; t < 1.5f; t += kStep) {
                if (!drop && traveled >= Settings::range) {
                    drop = true;
                    vh0 = { v.x, v.y, 0.0f };
                    vz0 = v.z;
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
                if (drop && dropT > Settings::maxDropTime) {
                    break;
                }
            }
            a_shot.tEnd = a_shot.path.back().t;
            a_shot.anchor = p;
            return false;
        }

        void OnCast(RE::PlayerCharacter* a_player, Clock::time_point a_eventTime)
        {
            Shot shot;
            {
                std::lock_guard l(g_lock);
                shot.serial = g_shot.serial + 1;
            }
            shot.cast = a_eventTime;
            const auto pos = a_player->GetPosition();
            const float yaw = a_player->GetAngleZ();
            const float s = std::sin(yaw), c = std::cos(yaw);   // 前方 = (sin, cos)，右方 = (cos, −sin)
            auto at = [&](float a_right, float a_ahead, float a_up) {
                return RE::NiPoint3(pos.x + c * a_right + s * a_ahead, pos.y - s * a_right + c * a_ahead, pos.z + a_up);
            };
            shot.origin = at(Settings::mouthRight, Settings::mouthAhead, Settings::mouthUp);
            const auto dir = Normalize(at(Settings::aimRight, Settings::aimAhead, Settings::aimUp) - shot.origin);
            int layer = -1;
            shot.hit = Simulate(a_player, shot.origin, dir, shot, layer);
            shot.launch = Settings::pullLaunch;
            shot.release = Settings::pullRelease;
            shot.back = Settings::pullBack;
            if (Settings::hookLog) {
                const float hx = shot.anchor.x - pos.x, hy = shot.anchor.y - pos.y;
                logger::info("[钩爪 #{}] 轨迹：飞行 {:.3f} s，{}，钩点水平 {:.0f}、高差 {:.0f}，碰撞层 {}；角色 ({:.0f}, {:.0f}, {:.0f})", shot.serial,
                    shot.tEnd, shot.hit ? "钩住" : "没碰到（停在空中）", std::sqrt(hx * hx + hy * hy), shot.anchor.z - pos.z, layer, pos.x, pos.y,
                    pos.z);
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
                // 3.8.1：事件可能在 Papyrus 线程上发出，射线等放到主线程任务里做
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
