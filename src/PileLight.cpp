#include "PileLight.h"
#include "Settings.h"

namespace PileLight
{
    namespace
    {
        struct Sample
        {
            RE::NiPoint3 pos{};
            float heat = 0;
        };

        RE::NiPointer<RE::ShadowSceneNode> owner;
        RE::NiPointer<RE::NiPointLight> point;
        RE::NiPointer<RE::BSLight> handle;
        RE::NiPointer<RE::NiNode> cellRoot;
        float peak = 0;

        // 读取本帧材质控制器的结果。暂停、慢动作和取消都服从模型自己的时钟。
        bool Jaw(RE::BSGeometry* mesh, Sample& out)
        {
            if (mesh->GetAppCulled() || !(mesh->world.scale > 0.02f)) return false;
            if (!mesh->parent || mesh->parent->GetAppCulled()) return false;
            auto* prop = mesh->lightingShaderProp_cast();
            if (!prop || !prop->emissiveColor || !std::isfinite(prop->emissiveMult)) return false;
            out.pos = mesh->world * mesh->GetModelData().modelBound.center;
            out.heat = prop->emissiveMult;
            return true;
        }

        void Measure(RE::NiAVObject* mount, RE::NiAVObject* tree, Sample& best)
        {
            if (mount->GetAppCulled() || !mount->parent || mount->parent->GetAppCulled()) return;
            Sample lower, upper;
            bool hasLower = false, hasUpper = false;
            RE::BSVisit::TraverseScenegraphGeometries(mount, [&](RE::BSGeometry* mesh) {
                const std::string_view name = mesh->name.c_str() ? mesh->name.c_str() : "";
                if (name == "mesh_Jaw_Lower") hasLower = Jaw(mesh, lower);
                if (name == "mesh_Jaw_Upper") hasUpper = Jaw(mesh, upper);
                return RE::BSVisit::BSVisitControl::kContinue;
            });
            if (!hasLower || !hasUpper) return;
            // 1.92 对应 build_surface_heat.py 中蓄力峰值。重叠实例分别采样，绝不跨模型配对。
            const float heat = std::clamp((lower.heat + upper.heat) / (2.0f * 1.92f), 0.0f, 1.0f);
            if (!(heat > 0.002f && heat >= best.heat)) return;
            const float scale = tree->world.scale;
            if (!((lower.pos - upper.pos).SqrLength() < 48 * 48 * scale * scale)) return;
            const auto mid = (lower.pos + upper.pos) * 0.5f;
            if (!((mid - tree->world.translate).SqrLength() < 350 * 350 * scale * scale)) return;
            best = { mid, heat };
        }

        Sample Read(RE::NiAVObject* tree)
        {
            Sample best;
            static const RE::BSFixedString mountName("NWS_PileMount");
            if (!tree || tree->GetAppCulled() || !tree->GetObjectByName(mountName)) return best;
            RE::BSVisit::TraverseScenegraphObjects(tree, [&](RE::NiAVObject* obj) {
                if (obj->name == mountName) Measure(obj, tree, best);
                return RE::BSVisit::BSVisitControl::kContinue;
            });
            return best;
        }

        void Update(const Sample& sample, float radius)
        {
            // 独立世界坐标，不向玩家骨架写入节点，也不持有钳口引用。
            point->local.translate = sample.pos;
            point->world.translate = sample.pos;
            auto& data = point->GetLightRuntimeData();
            const float strength = Settings::pileIntensity * sample.heat;
            data.ambient = RE::NiColor{ 0, 0, 0 };
            data.diffuse = RE::NiColor{ strength, strength * (0.035f + 0.08f * sample.heat), strength * 0.024f };
            data.fade = 1.0f;
            if (data.radius.x != radius) {
                data.radius = RE::NiPoint3{ radius, radius, radius };
                point->SetLightAttenuation(radius);
            }
            RE::NiUpdateData update{};
            update.flags.set(RE::NiUpdateData::Flag::kDirty);
            update.flags.set(RE::NiUpdateData::Flag::kDisableCollision);
            point->Update(update);
            point->worldBound.center = sample.pos;
            point->worldBound.radius = radius;
        }
    }

    void Reset()
    {
        if (owner && handle) {
            point->GetLightRuntimeData().fade = 0;
            owner->RemoveLight(handle);
            if (Settings::pileLog) logger::info("[红温灯] 撤灯，峰值 {:.3f}", peak);
        }
        handle.reset();
        point.reset();
        cellRoot.reset();
        owner.reset();
        peak = 0;
    }

    void Tick()
    {
        auto* player = Settings::pileLight && Settings::pileIntensity > 0 ? RE::PlayerCharacter::GetSingleton() : nullptr;
        auto* cell = player ? player->GetParentCell() : nullptr;
        auto* loaded = cell && cell->IsAttached() ? cell->GetRuntimeData().loadedData : nullptr;
        auto* root = loaded ? loaded->cell3D.get() : nullptr;
        auto* tree = root ? player->Get3D(false) : nullptr;
        const auto sample = Read(tree);
        if (sample.heat <= 0) {
            if (point) Reset();
            return;
        }
        auto* scene = RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0];
        if (scene != owner.get() || root != cellRoot.get()) Reset();
        if (!scene) return;
        if (!point) point.reset(RE::NiPointLight::Create());
        if (!point) return;
        const float radius = 72.0f * Settings::pileRadiusScale * std::clamp(tree->world.scale, 0.5f, 2.0f);
        Update(sample, radius);
        peak = (std::max)(peak, sample.heat);
        if (handle) return;

        RE::ShadowSceneNode::LIGHT_CREATE_PARAMS params{};
        params.dynamic = true;
        params.shadowLight = false;
        params.neverFades = true;
        params.falloff = 1.0f;
        params.nearDistance = 1.0f;
        handle.reset(scene->AddLight(point.get(), params));
        if (!handle) {
            Reset();
            return;
        }
        owner.reset(scene);
        cellRoot.reset(root);
        if (Settings::pileLog) logger::info("[红温灯] 点亮，半径 {:.1f}，初始热度 {:.3f}", radius, sample.heat);
    }
}
