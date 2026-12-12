#include "HookSkin.h"
#include <chrono>
#include "HookTube.h"
#include "Settings.h"

namespace HookSkin
{
    namespace
    {
        struct Instance
        {
            RE::NiPointer<RE::NiNode> root, cell, parent;
            std::array<RE::NiAVObject*, HookRope::samples> bones{};
            RE::BSGeometry* mesh = nullptr;
            HookRope::Matrix previous{};
            std::uint32_t serial = 0;
            bool valid = false, visible = false;
        };
        Instance tube;
        bool failed = false;
        using Clock = std::chrono::steady_clock;
        Clock::time_point expiry{};

        RE::NiNode* CurrentScene()
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* cell = player ? player->GetParentCell() : nullptr;
            auto* loaded = cell && cell->IsAttached() ? cell->GetRuntimeData().loadedData : nullptr;
            return loaded ? loaded->cell3D.get() : nullptr;
        }

        void Refresh(RE::NiAVObject* node)
        {
            for (; node; node = node->parent) node->UpdateWorldBound();
        }

        void Release()
        {
            if (tube.root) {
                tube.root->SetAppCulled(true);
                if (auto* node = tube.root->parent) {
                    node->DetachChild(tube.root.get());
                    Refresh(node);
                }
            }
            tube = Instance{};
            expiry = {};
        }

        bool Fail(const char* reason)
        {
            logger::warn("[连续钩索] {}，回退分段绳，读档后重试", reason);
            failed = true;
            Release();
            return false;
        }

        bool Load()
        {
            RE::NiPointer<RE::NiNode> model;
            const RE::BSModelDB::DBTraits::ArgsType args{};
            if (RE::BSModelDB::Demand("RuneMagic\\NWSHookTube65.nif", model, args)
                != RE::BSResource::ErrorCode::kNone || !model) return Fail("无法加载 NWSHookTube65");
            RE::NiPointer<RE::NiObject> copy{ model->Clone() };
            auto* root = copy ? copy->AsNode() : nullptr;
            if (!root || root == model.get() || root->parent) return Fail("克隆失败");
            tube.root.reset(root);
            root->SetAppCulled(true);
            int meshes = 0;
            RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* mesh) {
                ++meshes;
                tube.mesh = mesh;
                return RE::BSVisit::BSVisitControl::kContinue;
            });
            if (meshes != 1 || !tube.mesh || tube.mesh->parent != root) return Fail("网格层级异常");
            const auto& skin = tube.mesh->GetGeometryRuntimeData().skinInstance;
            if (!skin || !skin->skinData || !skin->skinPartition || skin->rootParent != root ||
                skin->skinData->bones != HookRope::samples || !skin->bones || !skin->boneWorldTransforms)
                return Fail("蒙皮数据或骨数异常");
            for (int i = 0; i < HookRope::samples; ++i) {
                auto* bone = skin->bones[i];
                const auto name = std::string("NWS_Tube_") + std::to_string(i);
                if (!bone || bone->parent != root || !bone->name.c_str() || name != bone->name.c_str() ||
                    skin->boneWorldTransforms[i] != &bone->world) return Fail("骨序或克隆矩阵异常");
                tube.bones[i] = bone;
            }
            RE::NiUpdateData update{};
            root->Update(update);
            return true;
        }

        bool Bind()
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* cell = player ? player->GetParentCell() : nullptr;
            auto* loaded = cell && cell->IsAttached() ? cell->GetRuntimeData().loadedData : nullptr;
            auto* scene = loaded ? loaded->cell3D.get() : nullptr;
            if (!scene) return false;
            // 只在主更新中挂到当前区域的动态节点。切换区域时先释放旧树。
            using Dynamic = RE::NiAVObject*(RE::TESObjectCELL*);
            static REL::Relocation<Dynamic> dynamic{ REL::VariantID(18916, 19339, 0x28BF00) };
            auto* object = dynamic(cell);
            auto* node = object ? object->AsNode() : nullptr;
            if (!node || !(node->world.scale > 0.0001f)) return false;
            if (tube.root && tube.cell.get() == scene && tube.parent.get() == node && tube.root->parent == node)
                return true;
            const bool reuse = tube.root && !tube.root->parent && !tube.parent && Settings::reuseTube &&
                tube.cell.get() == scene && Clock::now() < expiry;
            if (!reuse) {
                Release();
                if (!Load()) return false;
            }
            expiry = {};
            tube.cell.reset(scene);
            tube.parent.reset(node);
            node->AttachChild(tube.root.get(), true);
            if (tube.root->parent != node) return Fail("场景挂接失败");
            return true;
        }
    }

    void Begin() { tube.visible = false; }
    void End()
    {
        if (!tube.root || tube.visible) return;
        if (!Settings::hookSkin || !Settings::reuseTube || tube.cell.get() != CurrentScene()) {
            Release();
            return;
        }
        if (!tube.parent) {
            if (Clock::now() >= expiry || tube.root->parent) Release();
            return;
        }
        if (tube.root->parent != tube.parent.get()) {
            Release();
            return;
        }
        tube.root->SetAppCulled(true);
        tube.parent->DetachChild(tube.root.get());
        Refresh(tube.parent.get());
        if (tube.root->parent) {
            Release();
            return;
        }
        tube.parent = {};
        tube.valid = false;
        expiry = Clock::now() + std::chrono::seconds(3);
    }
    void Reset() { Release(); failed = false; }

    bool Draw(const HookRope::Output& curve, float scale, const HookRope::Matrix& launcher, std::uint32_t serial)
    {
        if (!Settings::hookSkin || failed || curve.arc < 1 || !Bind()) return false;
        HookTube::Pose pose;
        const bool fresh = !tube.valid || serial != tube.serial;
        if (!HookTube::Solve(curve, scale, fresh ? launcher : tube.previous, pose)) return false;
        auto& root = *tube.root;
        const auto& parent = tube.parent->world;
        auto& local = root.local;
        local.rotate = HookPose::Transpose(parent.rotate);
        local.translate = local.rotate * (pose.center - parent.translate) / parent.scale;
        local.scale = 1.0f / parent.scale;
        for (int i = 0; i < HookRope::samples; ++i) {
            auto& bone = tube.bones[i]->local;
            bone.translate = curve.points[i] - pose.center;
            bone.rotate = pose.rings[i];
            bone.scale = scale;
        }
        root.SetAppCulled(false);
        RE::NiUpdateData update{};
        update.flags.set(RE::NiUpdateData::Flag::kDirty);
        update.flags.set(RE::NiUpdateData::Flag::kDisableCollision);
        root.Update(update);
        tube.mesh->UpdateWorldBound();
        tube.mesh->worldBound.center = pose.center;
        tube.mesh->worldBound.radius = pose.radius;
        Refresh(&root);
        tube.serial = serial;
        tube.previous = pose.rings.front();
        tube.valid = tube.visible = true;
        if (fresh && Settings::hookLog) logger::info("[连续钩索 #{}] 独立蒙皮已挂接，65 骨，弧长 {:.2f}", serial, curve.arc);
        return true;
    }
}
