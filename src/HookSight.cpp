#include "HookSight.h"
#include "HookTarget.h"
#include "Settings.h"

namespace HookSight
{
    namespace
    {
        using Value = RE::GFxValue;
        constexpr auto clipName = "NWS_WylderAnchor";
        constexpr auto imageName = "marker";
        constexpr auto movieName = "NWSHookAnchor.swf";
        bool visible{};
        int color = -1;
        HookAim::Shot frame;
        std::atomic<unsigned> epoch{};

        // 将定位和载入分开。只在 HUD 自己的子容器内载入一次，异步完成也不能把已取消的准心重新显示。
        void Show(bool show, bool hit = false, float x = .5f, float y = .5f, float scale = 100.f, bool prepare = false)
        {
            if (!show && !prepare && !visible) return;
            visible = show;
            const auto id = ++epoch;
            auto* tasks = SKSE::GetTaskInterface();
            if (!tasks) return;
            tasks->AddUITask([show, x, y, hit, scale, id, prepare]() {
                if (id != epoch.load()) return;
                auto* ui = RE::UI::GetSingleton();
                if (!ui) return;
                auto view = ui->GetMovieView(RE::HUDMenu::MENU_NAME);
                if (!view) return;
                Value root, clip, image;
                if (!view->GetVariable(&root, "_root") || !root.IsDisplayObject()) return;
                const bool exists = root.GetMember(clipName, &clip) && clip.IsDisplayObject();
                if (!exists && ((!prepare && !show) || !root.CreateEmptyMovieClip(&clip, clipName, 29061))) return;
                Value::DisplayInfo di;
                di.SetVisible(false);
                if (!show || !exists) clip.SetDisplayInfo(di);
                if (!show && !prepare) return;
                if (!clip.GetMember(imageName, &image) || !image.IsDisplayObject()) {
                    if (!clip.CreateEmptyMovieClip(&image, imageName, 1)) return;
                    const bool queued = image.Invoke("loadMovie", std::array<Value, 1>{ movieName });
                    if (Settings::hookLog) logger::info("[预瞄] 载入落点图 {}", queued);
                    return;
                }
                if (!show) return;
                Value frames;
                if (!image.GetMember("_totalframes", &frames) || !frames.IsNumber() || frames.GetNumber() < 2.) return;
                Value previous;
                const bool repaint = !clip.GetMember("nwsHit", &previous) || !previous.IsBool() || previous.GetBool() != hit;
                if (repaint) {
                    if (!image.GotoAndStop(hit ? "valid" : "miss")) return;
                    clip.SetMember("nwsHit", Value(hit));
                }
                const auto area = view->GetVisibleFrameRect();
                const auto* movie = view->GetMovieDef();
                const float width = movie ? movie->GetWidth() : 1280.f;
                const float unit = area.right - area.left > width * 8.f ? .05f : 1.f;
                // SWF 以原图亮点为局部原点。两种颜色和各个分辨率使用相同落点。
                di.SetVisible(true);
                di.SetScale(scale, scale);
                di.SetPosition((area.left + (area.right - area.left) * x) * unit,
                    (area.top + (area.bottom - area.top) * y) * unit);
                const bool placed = clip.SetDisplayInfo(di);
                if (repaint && Settings::hookLog)
                    logger::info("[预瞄] HUD {} 帧数 {} 定位 {}", hit ? "蓝" : "红", frames.GetNumber(), placed);
            });
        }
    }

    void Prepare()
    {
        Show(false, false, .5f, .5f, 100.f, true);
    }

    void Start()
    {
        color = -1;
        if (Settings::hookLog) logger::info("[预瞄] 保持当前动作");
    }

    void Draw(RE::PlayerCharacter* player)
    {
        HookAim::Shot shot{};
        shot.sight = true;
        HookTarget::Plan(player, HookTarget::Select(player, {}), shot);
        float x = .5f, y = shot.cursorY;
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
        // 源片近地点较大，远墙和落空较小。围绕亮点连续缩放，避免远端缩到看不清。
        const float distance = (shot.anchor - player->GetPosition()).Length();
        const float scale = shot.hit ? std::clamp(67000.f / (distance + 300.f), 65.f, 135.f) : 65.f;
        Show(true, shot.hit, x, y, scale);
        frame = std::move(shot);
    }

    HookAim::Shot End()
    {
        auto released = std::move(frame);
        Reset();
        return released;
    }

    void Reset()
    {
        frame = {};
        Show(false);
    }
}
