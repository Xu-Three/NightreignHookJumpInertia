#include "PileContact.h"
#include "PileWorld.h"
#include "Settings.h"
#include <chrono>
#include <mutex>

namespace PileContact
{
    namespace
    {
        using namespace PRECISION_API;
        using Clock = std::chrono::steady_clock;
        // 三份机械模型的 Pile_01 顶点沿伸出轴投影，取最前 0.3 单位内的平均局部坐标。
        constexpr auto payload = "Node(NWS_CurrentTip)|ID(1)|Translation(-3.5454,3.0627,-2.4432)|"
            "RadiusMult(1.1)|DamageMult(0.01)|Duration(0.2)|NoRecoil|NoTrail";
        struct Window
        {
            Clock::time_point start{};
            const void* body{};
            RE::FormID hit{};
            bool queued{};
            std::uint32_t serial{};
        };
        std::mutex gate;
        Window window;
        bool available{};

        PreHitCallbackReturn Before(const PrecisionHitData& hit)
        {
            PreHitCallbackReturn result{};
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player || hit.attacker != player || !hit.hittingRigidBody) return result;
            std::lock_guard lock(gate);
            if (window.body != hit.hittingRigidBody) return result;
            // Precision 在命中暂停、相机抖动和实际近战前调用这里。
            auto* actor = hit.target ? hit.target->As<RE::Actor>() : nullptr;
            if (window.hit || !actor || actor == player || actor->IsDead() || actor->IsDisabled() ||
                !actor->Is3DLoaded() || !actor->IsHostileToActor(player)) {
                result.bIgnoreHit = true;
                return result;
            }
            const PileSurface::World scene(player);
            if (!scene.Ready() || !PileSurface::Reachable(scene, player->GetPosition(), hit.hitPos,
                                                          actor->GetPosition(), actor->GetHeight())) {
                result.bIgnoreHit = true;
                if (Settings::pileLog) logger::info("[遮挡 #{}] 跳过直击 {:08X}", window.serial, actor->GetFormID());
                return result;
            }
            window.hit = actor->GetFormID();
            return result;
        }

        RE::NiAVObject* Find(RE::PlayerCharacter* player)
        {
            auto* root = player->Get3D(false);
            if (!root) return nullptr;
            RE::NiAVObject* tip = nullptr;
            static const RE::BSFixedString mount("NWS_PileMount");
            static const RE::BSFixedString part("Mechanical_03__Pile_01");
            RE::BSVisit::TraverseScenegraphObjects(root, [&](RE::NiAVObject* obj) {
                if (obj->name == mount && obj->world.scale > .05f && !obj->GetAppCulled()) {
                    auto* candidate = obj->GetObjectByName(part);
                    if (candidate && candidate->world.scale > .05f && candidate->AsNode()) tip = candidate;
                }
                return RE::BSVisit::BSVisitControl::kContinue;
            });
            return tip;
        }
    }

    void Install(PRECISION_API::IVPrecision1* api)
    {
        available = api && api->AddPreHitCallback(SKSE::GetPluginHandle(), Before) == PRECISION_API::APIResult::OK;
        if (!available) logger::warn("[桩头] 未取得 Precision 命中过滤，关闭直击");
    }

    void Reset()
    {
        std::lock_guard lock(gate);
        window = {};
    }

    // 部分行为图会忽略未知注释。只有真实击发才开一次窗，空中第二次机械伸出不会重开。
    void Strike(std::uint32_t serial)
    {
        if (!available) return;
        std::lock_guard lock(gate);
        window = { Clock::now(), nullptr, 0, true, serial };
    }

    void Event(std::string_view tag)
    {
        if (!available) return;
        if (tag == "Collision_AttackEnd" || tag == "Collision_AttackStart" ||
            tag == "Collision_Cancel" || tag == "attackStop" || tag == "staggerStart") Reset();
    }

    void Tick()
    {
        if (!available) return;
        Clock::time_point began;
        {
            std::lock_guard lock(gate);
            if (!window.body && !window.queued) return;
            if (Clock::now() - window.start > std::chrono::milliseconds(450)) {
                window = {};
                return;
            }
            if (!window.queued) return;
            window.queued = false;
            began = window.start;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        RE::BSAnimationGraphManagerPtr manager;
        if (!player || !player->GetAnimationGraphManager(manager) || !manager) return;
        const auto i = manager->GetRuntimeData().activeGraph;
        if (i >= manager->graphs.size()) return;
        const auto graph = manager->graphs[i];
        if (!graph || graph->holder != player) return;
        auto* tip = Find(player);
        if (!tip) {
            if (Settings::pileLog) logger::info("[桩头] 未发现可见桩头，跳过直击");
            return;
        }
        // 与钩爪相同，只在同步分发时用唯一名字定位当前实例，不向骨架写入额外节点。
        const auto saved = tip->name;
        tip->name = "NWS_CurrentTip";
        RE::BSAnimationGraphEvent e{ RE::BSFixedString("Collision_Add"), player, RE::BSFixedString(payload) };
        graph->GetEventSource<RE::BSAnimationGraphEvent>()->SendEvent(&e);
        tip->name = saved;
        const void* body = nullptr;
        for (auto& child : tip->AsNode()->GetChildren()) {
            if (!child || !child->collisionObject) continue;
            const auto* c = child->collisionObject->AsBhkNiCollisionObject();
            if (c && c->body && c->body->referencedObject) body = c->body->referencedObject.get();
        }
        {
            std::lock_guard lock(gate);
            if (window.start == began) window.body = body;
        }
        if (Settings::pileLog) logger::info("[桩头] 精度判定={} 坐标={:.1f},{:.1f},{:.1f}",
            body != nullptr, tip->world.translate.x, tip->world.translate.y, tip->world.translate.z);
    }

    void After(const PRECISION_API::PrecisionHitData& hit, const RE::HitData& data)
    {
        if (!Settings::pileLog || !hit.hittingRigidBody || !hit.target) return;
        std::lock_guard lock(gate);
        if (window.body == hit.hittingRigidBody && window.hit == hit.target->GetFormID()) {
            logger::info("[桩头 #{}] 直击 {:08X} 近战={:.5f}", window.serial, window.hit, data.totalDamage);
            logger::info("[接触值 #{}] 武器={:08X} 物理={:.5f} 减免={:.5f} 重击={} 接触={:.1f},{:.1f},{:.1f}",
                window.serial, data.weapon ? data.weapon->GetFormID() : 0, data.physicalDamage, data.resistedPhysicalDamage,
                data.flags.any(RE::HitData::Flag::kPowerAttack), data.hitPosition.x, data.hitPosition.y, data.hitPosition.z);
        }
    }
}
