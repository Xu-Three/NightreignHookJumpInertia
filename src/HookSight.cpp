#include "HookSight.h"
#include "Settings.h"

namespace HookSight
{
    namespace
    {
        using Value = RE::GFxValue;
        constexpr auto clipName = "NWS_WylderAnchor";
        RE::NiPointer<RE::NiNode> arm;
        bool visible{};
        int color = -1;
        std::atomic<unsigned> epoch{};

        // 准星有深色轮廓。有效时圆心一点，落空时打叉，在同色背景上也能看出区别。
        void Paint(Value& clip, bool hit)
        {
            clip.Invoke("clear");
            auto line = [&](float x, float y, float endX, float endY) {
                clip.Invoke("moveTo", std::array<Value, 2>{ x, y });
                clip.Invoke("lineTo", std::array<Value, 2>{ endX, endY });
            };
            for (bool edge : { true, false }) {
                const int rgb = edge ? 0x081622 : hit ? 0x42C4FF : 0xFF514D;
                clip.Invoke("lineStyle", std::array<Value, 3>{ edge ? 4.25 : 2.15, rgb, edge ? 85 : 100 });
                constexpr float step = 3.14159265f / 16.f;
                for (int i = 0; i < 32; ++i) {
                    if (i % 8 == 0 || i % 8 == 7) continue;
                    const float a = i * step;
                    line(10.f * std::cos(a), 10.f * std::sin(a), 10.f * std::cos(a + step), 10.f * std::sin(a + step));
                }
                if (hit) {
                    line(-1.f, 0.f, 1.f, 0.f);
                    line(0.f, -14.f, 0.f, -8.f);
                    line(0.f, 8.f, 0.f, 14.f);
                    line(-14.f, 0.f, -8.f, 0.f);
                    line(8.f, 0.f, 14.f, 0.f);
                } else {
                    line(-4.f, -4.f, 4.f, 4.f);
                    line(-4.f, 4.f, 4.f, -4.f);
                }
            }
        }

        void Show(bool show, bool hit = false, float x = .5f, float y = .5f)
        {
            if (!show && !visible) return;
            visible = show;
            const auto id = ++epoch;
            auto* tasks = SKSE::GetTaskInterface();
            if (!tasks) return;
            tasks->AddUITask([show, x, y, hit, id]() {
                if (id != epoch.load()) return;
                auto* ui = RE::UI::GetSingleton();
                if (!ui) return;
                auto view = ui->GetMovieView(RE::HUDMenu::MENU_NAME);
                if (!view) return;
                Value root, clip;
                if (!view->GetVariable(&root, "_root") || !root.IsDisplayObject()) return;
                const bool exists = root.GetMember(clipName, &clip) && clip.IsDisplayObject();
                if (!show) {
                    if (exists) clip.SetDisplayInfo(Value::DisplayInfo(false));
                    return;
                }
                if (!exists && !root.CreateEmptyMovieClip(&clip, clipName, 29061)) return;
                Value previous;
                if (!exists || !clip.GetMember("nwsHit", &previous) || !previous.IsBool() || previous.GetBool() != hit) {
                    Paint(clip, hit);
                    clip.SetMember("nwsHit", Value(hit));
                    if (Settings::hookLog) logger::info("[预瞄] HUD 绘制 {}", hit ? "蓝" : "红");
                }
                auto frame = view->GetVisibleFrameRect();
                Value::DisplayInfo di(true);
                di.SetPosition(frame.left + (frame.right - frame.left) * x, frame.top + (frame.bottom - frame.top) * y);
                clip.SetDisplayInfo(di);
            });
        }

        void Attach(RE::PlayerCharacter* player)
        {
            auto* tree = player->Get3D(false);
            auto* bone = tree ? tree->GetObjectByName("NPC L Forearm [LLar]") : nullptr;
            auto* parent = bone ? bone->AsNode() : nullptr;
            if (!parent) return;
            RE::NiPointer<RE::NiNode> model;
            const RE::BSModelDB::DBTraits::ArgsType args{};
            if (RE::BSModelDB::Demand("RuneMagic\\NWSHookSight.nif", model, args) != RE::BSResource::ErrorCode::kNone || !model) return;
            RE::NiPointer<RE::NiObject> copy{ model->Clone() };
            auto* node = copy ? copy->AsNode() : nullptr;
            if (!node || node->parent || node == model.get()) return;
            arm.reset(node);
            parent->AttachChild(node, true);
            RE::NiUpdateData update{};
            update.flags.set(RE::NiUpdateData::Flag::kDirty);
            update.flags.set(RE::NiUpdateData::Flag::kDisableCollision);
            node->Update(update);
        }

        void Detach()
        {
            if (arm) {
                arm->SetAppCulled(true);
                if (auto* parent = arm->parent) parent->DetachChild(arm.get());
                arm.reset();
            }
        }
    }

    void Start(RE::PlayerCharacter* player)
    {
        color = -1;
        const bool ok = player->NotifyAnimationGraph("NWS_HookSightStart");
        Attach(player);
        if (Settings::hookLog) logger::info("[预瞄] 举臂，动作事件 {}，机械 {}", ok, !!arm);
    }

    void Draw(RE::PlayerCharacter* player)
    {
        const auto shot = HookAim::Preview(player);
        float x = .5f, y = .5f;
        auto* cam = RE::PlayerCamera::GetSingleton();
        if (shot.hit && cam && cam->cameraRoot) {
            for (const auto& child : cam->cameraRoot->GetChildren()) {
                auto* lens = netimmerse_cast<RE::NiCamera*>(child.get());
                if (!lens) continue;
                float px{}, py{}, z{};
                if (lens->WorldPtToScreenPt3(shot.anchor, px, py, z, .0001f) && std::isfinite(px) && std::isfinite(py)) {
                    x = std::clamp(px, .02f, .98f);
                    y = std::clamp(1.f - py, .04f, .96f);
                }
                break;
            }
        }
        if (Settings::hookLog && color != static_cast<int>(shot.hit)) {
            color = shot.hit;
            logger::info("[预瞄] {} 世界 {:.0f},{:.0f},{:.0f} 屏幕 {:.3f},{:.3f}",
                shot.hit ? "蓝" : "红", shot.anchor.x, shot.anchor.y, shot.anchor.z, x, y);
        }
        Show(true, shot.hit, x, y);
    }

    void End(RE::PlayerCharacter* player)
    {
        Reset();
        if (player && player->Get3D(false)) player->NotifyAnimationGraph("NWS_HookSightEnd");
    }

    void Reset()
    {
        Show(false);
        Detach();
    }
}
