#include "HookAim.h"
#include "Settings.h"

namespace HookAim
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        RE::EffectSetting*         g_marker = nullptr;
        RE::TESGlobal*             g_aim = nullptr;
        std::atomic<std::int64_t>  g_castTick{ 0 };   // steady_clock 纳秒；0 = 没有施放过
        std::atomic<std::uint32_t> g_serial{ 0 };

        struct Hit
        {
            bool          hit = false;
            RE::NiPoint3  point{};
            float         fraction = 1.0f;
            int           layer = -1;
        };

        RE::NiPoint3 Offset(const RE::NiPoint3& a_pos, float a_heading, float a_right, float a_ahead, float a_up)
        {
            // 天际：朝向角 a 时前方 = (sin a, cos a)，右方 = (cos a, −sin a)
            const float s = std::sin(a_heading), c = std::cos(a_heading);
            return { a_pos.x + c * a_right + s * a_ahead, a_pos.y - s * a_right + c * a_ahead, a_pos.z + a_up };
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

        void OnCast(RE::PlayerCharacter* a_player)
        {
            const auto serial = ++g_serial;
            g_castTick = Clock::now().time_since_epoch().count();
            if (!Settings::hookAim || !g_aim) {
                return;
            }
            const auto pos = a_player->GetPosition();
            const float heading = a_player->GetAngleZ();
            const auto from = Offset(pos, heading, Settings::originRight, Settings::originAhead, Settings::originUp);
            const auto anchor = Offset(pos, heading, Settings::anchorRight, Settings::anchorAhead, Settings::anchorUp);
            const auto to = from + (anchor - from) * Settings::rayOvershoot;
            const auto hit = Raycast(a_player, from, to);
            float dist = -1.0f;
            bool ok = hit.hit;
            if (ok) {
                const float dx = hit.point.x - pos.x, dy = hit.point.y - pos.y;
                dist = std::sqrt(dx * dx + dy * dy);
                ok = dist >= Settings::minHitDistance;
            }
            g_aim->value = ok ? 1.0f : 2.0f;
            if (Settings::hookLog) {
                logger::info("[钩爪 #{}] {}：射线 {:.0f} → 命中比例 {:.3f}，水平距离 {:.0f}，碰撞层 {}，命中点高差 {:.0f}；角色 ({:.0f}, {:.0f}, {:.0f}) 朝向 {:.1f}°",
                    serial, ok ? "命中 → 自拉" : "未命中 → 原地收回", (to - from).Length(), hit.fraction, dist, hit.layer,
                    hit.hit ? hit.point.z - pos.z : 0.0f, pos.x, pos.y, pos.z, heading * 57.29578f);
            }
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
                if (player && a_event->target.get() == player) {
                    OnCast(player);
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
        logger::info("[钩爪] 动作标记 {:X} → {:08X}，判定全局 {:X} → {:08X}", Settings::markerID,
            g_marker ? g_marker->GetFormID() : 0, Settings::aimGlobalID, g_aim ? g_aim->GetFormID() : 0);
        if (!g_marker) {
            logger::warn("[钩爪] 找不到动作标记（未启用追踪者技艺？），钩爪模块不工作");
            return;
        }
        if (auto* holder = RE::ScriptEventSourceHolder::GetSingleton()) {
            holder->AddEventSink<RE::TESMagicEffectApplyEvent>(ApplySink::Get());
        }
    }

    float SinceCast()
    {
        const auto tick = g_castTick.load();
        if (tick == 0) {
            return -1.0f;
        }
        return std::chrono::duration<float>(Clock::now().time_since_epoch() - Clock::duration(tick)).count();
    }

    std::uint32_t Serial() { return g_serial.load(); }
}
