#include "HookContact.h"
#include "PileContact.h"
#include "PrecisionAPI.h"
#include "Settings.h"

namespace HookContact
{
    namespace
    {
        using Clock = HookAim::Clock;
        using Graph = RE::BSTEventSource<RE::BSAnimationGraphEvent>;
        struct State
        {
            std::uint32_t serial{};
            Clock::time_point start{}, cancel{};
            bool armed{}, blocked{}, jump{}, reached{}, interrupted{}, waiting{};
            RE::FormID target{};
            // 两程各自绑定，只比较地址，绝不解引用跨帧的物理对象。
            std::array<const void*, 3> bodies{};
            bool returning{}, allowReturn{};
            std::vector<RE::FormID> excluded;
            std::vector<ReturnHit> pending;
        };
        struct Frame
        {
            std::uint32_t serial{};
            float t{}, arrival{}, release{}, finish{};
            RE::NiAVObject* head{};
            bool alias{};
        };
        struct Sweep
        {
            std::uint32_t serial{};
            bool sent{}, recalled{}, live{};
            float close{};
            unsigned arrived{};
        };
        State state;
        std::mutex mutex;
        std::atomic<bool> changed{ false };
        thread_local bool sending{};
        Frame frame;     // 下面两项只由主循环访问
        Sweep sweep;

        // 持锁使用。同一发的去程、回程、三个碰撞体共享这一份牵引记录。
        bool ReserveOnce(RE::FormID id)
        {
            if (!state.allowReturn || !id ||
                std::find(state.excluded.begin(), state.excluded.end(), id) != state.excluded.end()) return false;
            state.excluded.push_back(id);
            return true;
        }

        void OnHit(const PRECISION_API::PrecisionHitData& contact, const RE::HitData& data)
        {
            PileContact::After(contact, data);
            if (!contact.attacker || contact.attacker != RE::PlayerCharacter::GetSingleton() ||
                !contact.hittingRigidBody || !contact.target) return;
            std::lock_guard l(mutex);
            if (state.blocked || !state.armed ||
                std::find(state.bodies.begin(), state.bodies.end(), contact.hittingRigidBody) == state.bodies.end()) return;
            const auto id = contact.target->GetFormID();
            if (!state.returning) {
                if (!state.target || state.reached || state.target != id) return;
                state.reached = true;
                // 对方在出膛后举盾也需要保留格挡。仍然允许去程命中破防。
                auto* actor = contact.target->As<RE::Actor>();
                if (data.flags.any(RE::HitData::Flag::kBlocked) || (actor && actor->IsBlocking())) ReserveOnce(id);
                if (Settings::hookLog) logger::info("[接触 #{}] 去程命中锁定目标 {:08X}", state.serial, state.target);
                return;
            }
            // 回程不补交去程回执。只登记命中的角色，绝不干预 Precision 的两程伤害。
            if (contact.target == contact.attacker || !state.allowReturn) return;
            auto* actor = contact.target->As<RE::Actor>();
            if (!actor || !ReserveOnce(id) || data.flags.any(RE::HitData::Flag::kBlocked) || actor->IsBlocking()) return;
            state.pending.push_back({ actor->GetHandle(), actor->GetPosition() });
            if (Settings::hookLog) logger::info("[接触 #{}] 回程命中 {:08X}", state.serial, id);
        }

        void Remember(std::uint32_t serial, RE::NiAVObject* head, bool back)
        {
            auto* node = head->AsNode();
            if (!node) return;
            std::array<const void*, 3> bodies{};
            std::size_t count = 0;
            for (auto& child : node->GetChildren()) {
                if (!child || !child->collisionObject || count >= bodies.size()) continue;
                const auto* c = child->collisionObject->AsBhkNiCollisionObject();
                if (c && c->body && c->body->referencedObject) bodies[count++] = c->body->referencedObject.get();
            }
            std::lock_guard l(mutex);
            if (state.serial == serial && !state.blocked) {
                state.bodies = bodies;
                state.returning = back;
            }
            if (Settings::hookLog) logger::info("[接触 #{}] 绑定碰撞体 {} 个", serial, count);
        }

        // 不持有状态锁分发消息。通知会同步经过本插件和 Precision 各自的监听器。
        bool Send(std::uint32_t serial, RE::PlayerCharacter* actor, Graph* graph,
            const char* tag, const char* payload = "")
        {
            if (!Active(serial)) return false;
            RE::BSAnimationGraphEvent e{ RE::BSFixedString(tag), actor, RE::BSFixedString(payload) };
            sending = true;
            graph->SendEvent(&e);
            sending = false;
            return true;
        }

        bool Add(const Frame& f, RE::PlayerCharacter* actor, Graph* graph, bool back)
        {
            if (!f.head || f.head->world.scale < 0.09f) return false;
            if (!Send(f.serial, actor, graph, "Collision_AttackStart")) return false;
            // 2.0.4 同步按名取第一份。连发旧特效未退时，只在本次消息分发期间给当前实例独立名字。
            const auto saved = f.head->name;
            const char* name = f.alias ? "NWS_ClawCurrent" : "NWS_PHead";
            if (f.alias) f.head->name = name;
            bool issued = false;
            for (int y : { 4, 12, 20 }) {
                // 同程三点共用命中表，两程分表。伤害、技能经验及命中停顿全部交给 Precision。
                char payload[192];
                std::snprintf(payload, sizeof(payload),
                    "Node(%s)|ID(%d)|Translation(0,%d,-3.8)|RadiusMult(1.1)|Duration(%s)|NoRecoil|NoTrail",
                    name, back ? 72 : 71, y, back ? "0.29" : "0.45");
                if (!Send(f.serial, actor, graph, "Collision_Add", payload)) break;
                issued = true;
            }
            if (f.alias) f.head->name = saved;
            if (issued) Remember(f.serial, f.head, back);
            if (Settings::hookLog) logger::info("[接触 #{}] {}程 {:.3f}，到点 {:.3f}，收回 {:.3f}，结束 {:.3f}，多实例 {}",
                f.serial, back ? "回" : "去", f.t, f.arrival, f.release, f.finish, f.alias);
            return issued;
        }
    }

    void Install()
    {
        using namespace PRECISION_API;
        bool hasReceiver = false;
        if (GetModuleHandleA("Precision.dll")) {
            auto* api = static_cast<IVPrecision1*>(RequestPluginAPI(InterfaceVersion::V1));
            PileContact::Install(api);
            hasReceiver = api && api->AddPostHitCallback(SKSE::GetPluginHandle(), OnHit) == APIResult::OK;
        }
        if (hasReceiver) logger::info("[接触] Precision 命中回执已注册，锁定自拉与牵引等待本发爪头确认");
        else logger::warn("[接触] 未取得 Precision 命中回执，暂停按角色判定的牵引与破防，请检查 Precision 2.0.4");
    }

    void Reset()
    {
        // 读档或换招在主线程撤销本发，晚帧不能再使用上一棵场景树的爪头。
        frame = {};
        sweep = {};
        std::lock_guard l(mutex);
        state = {};
        changed = false;
    }

    void Begin(std::uint32_t serial)
    {
        std::lock_guard l(mutex);
        state = {};
        state.serial = serial;
        state.start = Clock::now();
        changed = true;
    }

    bool AlignLaunch(std::uint32_t serial, float elapsed, float& launch)
    {
        std::lock_guard l(mutex);
        if (state.serial != serial || state.blocked) return true;
        // 追加恰遇命中停顿时，剪辑已开播而 0.037 s 的碰撞起手仍没到。
        // 只在原有的起手接收期内等。第一帧从手边出发，避免先飞进近处的目标再生成刚体。
        if (!state.armed && elapsed < .220f) {
            state.waiting = true;
            return false;
        }
        if (state.armed && state.waiting) {
            state.waiting = false;
            if (Settings::hookLog) logger::info("[接触 #{}] 出膛同步 {:.3f} → {:.3f}", serial, launch, elapsed);
            launch = elapsed;
        }
        return true;
    }

    void Expect(std::uint32_t serial, RE::FormID target, bool allowReturn)
    {
        std::lock_guard l(mutex);
        if (state.serial != serial) return;
        state.target = target;
        state.allowReturn = allowReturn;
    }

    bool Reserve(std::uint32_t serial, RE::FormID target)
    {
        std::lock_guard l(mutex);
        return state.serial == serial && !state.blocked && ReserveOnce(target);
    }

    std::vector<ReturnHit> TakeReturns(std::uint32_t serial)
    {
        std::lock_guard l(mutex);
        if (state.serial != serial || !state.armed || state.blocked) return {};
        return std::exchange(state.pending, {});
    }

    bool Active(std::uint32_t serial)
    {
        std::lock_guard l(mutex);
        return serial && state.serial == serial && state.armed && !state.blocked;
    }

    bool Interrupted(std::uint32_t serial)
    {
        std::lock_guard l(mutex);
        return state.serial == serial && state.interrupted;
    }

    bool Confirmed(std::uint32_t serial)
    {
        std::lock_guard l(mutex);
        return state.serial == serial && state.armed && !state.blocked && state.reached;
    }

    void Event(std::string_view tag)
    {
        if (sending) return;
        if (tag != "Collision_AttackStart" && tag != "Collision_Start" && tag != "Collision_AttackEnd" &&
            tag != "Collision_Cancel" && tag != "NWS_HookJumpGo" && tag != "attackStop" &&
            tag != "staggerStart" && tag != "ADTF_Reapply_attackStart" && tag != "ADTF_Reapply_attackPowerStartInPlace" &&
            tag != "Bfco_AttackStartFX" && tag.find("StaggerInitiateOpen") == tag.npos) return;
        std::lock_guard l(mutex);
        if (!state.serial || state.interrupted) return;
        if (tag == "staggerStart" || tag.find("StaggerInitiateOpen") != tag.npos) {
            state.interrupted = state.blocked = true;
            return;
        }
        const auto now = Clock::now();
        const auto age = now - state.start;
        if (tag == "Collision_AttackStart" && !state.armed && !state.blocked && age < 220ms) {
            state.armed = true;
            return;
        }
        if (tag == "NWS_HookJumpGo" && !state.jump && state.armed &&
            (!state.blocked || (state.cancel != Clock::time_point{} && now - state.cancel < 70ms))) {
            state.jump = true;
            state.blocked = false;
            return;
        }
        if (tag == "Collision_Cancel" && state.armed) {
            state.cancel = now;
            state.blocked = true;
            return;
        }
        if ((tag == "Bfco_AttackStartFX" && age < 185ms) || (tag == "attackStop" && state.jump)) return;
        if (state.armed) {
            state.cancel = {};
            state.blocked = true;
        }
    }

    void Pose(const HookAim::Shot& shot, float travel, float elapsed, float finish, RE::NiAVObject* head, bool multiple)
    {
        frame = { shot.serial, elapsed, shot.launch + travel, shot.release, finish, head, multiple };
    }

    bool OutboundFinished(std::uint32_t serial)
    {
        return !changed && sweep.serial == serial && sweep.sent && !sweep.live;
    }

    void PrepareNext(std::uint32_t serial)
    {
        // 追加时上一发可能刚开始回收。先让旧的序号结束自己的碰撞，再移交给新剪辑。
        // 晚到的解析任务不能撤掉已开播的新一发。别的动作接管后也不能向它发结束。
        std::uint32_t previous;
        {
            std::lock_guard l(mutex);
            previous = state.serial;
        }
        if (sweep.live && sweep.serial != serial) CloseSweep();
        // CloseSweep 可能同步触发新动作。只撤销调用前那一发。
        std::lock_guard l(mutex);
        if (state.serial == previous && previous != serial) state = {};
    }

    void CloseSweep()
    {
        // 追加或换招会在下一帧绘制之前收起爪头。丢弃未画出的姿态，走与模型消失相同的结束路径。
        // Commit 只在本发仍占用这一程时发结束事件。被别的攻击接管后不能清掉新判定。
        frame = {};
        Commit();
    }

    void Commit()
    {
        const auto f = std::exchange(frame, Frame{});
        if (!f.head && !sweep.live) return;
        const auto serial = f.head ? f.serial : sweep.serial;
        // 同一发重新对齐开播时间时，也必须从去程重新开始。
        if (changed.exchange(false) || sweep.serial != serial) sweep = { serial };
        if (!Active(serial)) {
            sweep.live = false;
            return;
        }
        const bool go = f.head && !sweep.sent && f.t <= f.arrival + 0.06f && f.t < f.release;
        const bool back = f.head && !sweep.recalled && f.t >= f.release - 0.034f && f.t < f.finish - 0.028f;
        // 30 帧时刚体会落后显示约两帧，再下一帧由 Precision 结算。到点前不能计入这几帧。
        if (sweep.live && !sweep.recalled && f.head && f.t >= f.arrival) ++sweep.arrived;
        // 已命中且完成扎入后，留两帧交接给收绳。尚未有物理回执的则多等一次物理更新。
        const bool settled = !sweep.recalled && ((sweep.arrived >= 3 && f.t >= f.arrival + .037f && Confirmed(serial)) ||
            (sweep.arrived >= 5 && f.t >= f.arrival + .068f));
        const bool clear = sweep.live && (!f.head || settled || f.t >= sweep.close);
        if (!go && !back && !clear) return;
        auto* actor = RE::PlayerCharacter::GetSingleton();
        RE::BSAnimationGraphManagerPtr manager;
        if (!actor || !actor->GetAnimationGraphManager(manager) || !manager) return;
        const auto i = manager->GetRuntimeData().activeGraph;
        if (i >= manager->graphs.size()) return;
        const auto graph = manager->graphs[i];
        if (!graph || graph->holder != actor) return;
        auto* source = graph->GetEventSource<RE::BSAnimationGraphEvent>();
        if (clear) {
            // 命中停顿会延后 Duration 和剪辑尾注。以可见模型的时间为准，不清除已接管的后续攻击。
            {
                // 解绑后物理地址可能被复用，两程结束时都要清掉。
                std::lock_guard l(mutex);
                if (state.serial == serial) state.bodies = {};
            }
            Send(serial, actor, source, "Collision_AttackEnd");
            sweep.live = false;
            if (Settings::hookLog) logger::info("[接触 #{}] 收束 {:.3f}", serial, f.t);
            if (!sweep.recalled && f.head && !back) Send(serial, actor, source, "Collision_AttackStart");
        }
        if (!f.head || sweep.live || (!go && !back)) return;
        if (Add(f, actor, source, back)) {
            if (back) sweep.recalled = true;
            else sweep.sent = true;
            sweep.live = true;
            sweep.close = back ? f.finish - 0.020f : (std::min)(f.release - 0.050f, f.arrival + 0.175f);
        }
    }
}
