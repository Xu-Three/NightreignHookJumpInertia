#include "HookContact.h"
#include "HookPose.h"
#include "HookRope.h"
#include "HookPuppet.h"
#include "HookControls.h"
#include "HookSkin.h"
#include "PileLight.h"
#include "PileFire.h"
#include "CastTiming.h"
#include "CastSwitch.h"
#include "HookAim.h"
#include "HookFacing.h"
#include "HookPull.h"
#include "Settings.h"

namespace HookPuppet
{
    namespace
    {
        using namespace HookPose;
        constexpr int kSegments = HookRope::longCount;
        constexpr float kHidden = 0.001f;
        struct Puppet
        {
            RE::NiAVObject* head = nullptr;
            std::array<RE::NiAVObject*, kSegments> segs{};
        };
        struct Refs
        {
            RE::NiAVObject* ropeRoot = nullptr;
            RE::NiAVObject* launch = nullptr;
            std::vector<RE::NiAVObject*> headRest, docks;
            std::array<RE::NiAVObject*, HookRope::shortCount> dockPool{};
            std::vector<Puppet> puppets;
        };
        struct Track
        {
            std::uint32_t serial = 0;
            HookAim::Clock::time_point start{};
            bool launched = false, done = false, logged = false;
            RE::NiPoint3 lastLaunch{};
            bool hasLaunch{};
            float peak = 0;
            HookAim::Shot traj;
            HookRope::State pose;
        };

        struct Write
        {
            RE::NiPointer<RE::NiAVObject> object;
            RE::NiTransform local, world;
        };

        // 只在主循环内按标识比较，不跨帧引用节点。场景卸载时与轨迹一起丢弃。
        struct Mount
        {
            std::uint32_t serial{};
            std::uintptr_t launch{}, head{};

            bool Prefer(RE::NiAVObject* node, std::uint32_t shot, std::uintptr_t id) const
            {
                if (!shot || !serial) return false;
                const bool same = reinterpret_cast<std::uintptr_t>(node) == id;
                return serial == shot ? same : !same;
            }
        } mounted;
        Track              g_track;
        std::vector<Write> g_writes;

        // 目标世界变换 → 记下局部（相对父节点当前世界）与世界；直接子对象（网格）按其局部合成世界
        void Put(RE::NiAVObject* a_obj, const RE::NiTransform& a_world)
        {
            RE::NiTransform local = a_world;
            if (auto* p = a_obj->parent) {
                const auto inv = Transpose(p->world.rotate);
                const float ps = p->world.scale > 1e-6f ? p->world.scale : 1.0f;
                local.rotate = inv * a_world.rotate;
                local.translate = (inv * (a_world.translate - p->world.translate)) / ps;
                local.scale = a_world.scale / ps;
            }
            g_writes.push_back({ RE::NiPointer<RE::NiAVObject>{a_obj}, local, a_world });
            if (auto* node = a_obj->AsNode()) {
                for (auto& child : node->GetChildren()) {
                    if (child) {
                        RE::NiTransform cw;
                        cw.rotate = a_world.rotate * child->local.rotate;
                        cw.translate = a_world.translate + a_world.rotate * (child->local.translate * a_world.scale);
                        cw.scale = a_world.scale * child->local.scale;
                        g_writes.push_back({ child, child->local, cw });
                    }
                }
            }
        }

        void Hide(RE::NiAVObject* a_obj)
        {
            if (!a_obj) {
                return;
            }
            auto w = a_obj->world;
            w.scale = kHidden;
            Put(a_obj, w);
        }

        bool Digit(char ch) { return ch >= '0' && ch <= '9'; }

        Refs Collect(RE::NiAVObject* a_root, std::uint32_t serial = 0)
        {
            Refs r;
            RE::NiAVObject* selected = nullptr;
            RE::BSVisit::TraverseScenegraphObjects(a_root, [&](RE::NiAVObject* a_obj) {
                const std::string_view n = a_obj->name.c_str() ? a_obj->name.c_str() : "";
                if (!n.starts_with("NWS_")) {
                    return RE::BSVisit::BSVisitControl::kContinue;
                }
                if (n == "NWS_PHead") {
                    Puppet pp{};
                    pp.head = a_obj;
                    r.puppets.push_back(pp);
                } else if (n.size() == 11 && n.starts_with("NWS_PRope") && Digit(n[9]) && Digit(n[10])) {
                    const int k = (n[9] - '0') * 10 + (n[10] - '0');
                    if (k < kSegments && !r.puppets.empty()) {
                        r.puppets.back().segs[k] = a_obj;   // 同一实例里钩索节紧跟在钩爪头之后（hook_nodes.add_puppet 的顺序）
                    }
                } else if (n == "NWS_RopeRoot") {
                    r.ropeRoot = a_obj;
                } else if (n == "NWS_LaunchPt") {
                    r.launch = a_obj;
                    if (mounted.Prefer(a_obj, serial, mounted.launch)) selected = a_obj;
                } else if (n == "NWS_HookHeadRest") {
                    r.headRest.push_back(a_obj);
                } else if (n.size() == 14 && n.starts_with("NWS_DockRope") &&
                           Digit(n[12]) && Digit(n[13])) {
                    const int i = (n[12]-'0')*10 + n[13]-'0';
                    if (i < HookRope::shortCount) r.docks.push_back(a_obj);
                }
                return RE::BSVisit::BSVisitControl::kContinue;
            });
            // 特效释放会留下可复用的槽位，遍历末尾不一定是本发。两侧挂点的顺序也可能不同。
            // 没有前次记录时沿用原选取逻辑。新机械未展开时等待，不能借用旧机械的可见爪口。
            if (selected && selected != r.launch) {
                r.launch = selected;
                r.ropeRoot = nullptr;
                if (auto* parent = selected->parent) {
                    for (auto& child : parent->GetChildren()) {
                        if (child && child->name == std::string_view("NWS_RopeRoot")) {
                            r.ropeRoot = child.get();
                            break;
                        }
                    }
                }
            }
            if (r.puppets.size() > 1) {
                for (auto it = r.puppets.rbegin(); it != r.puppets.rend(); ++it) {
                    if (mounted.Prefer(it->head, serial, mounted.head)) {
                        if (it != r.puppets.rbegin()) std::swap(*it, r.puppets.back());
                        break;
                    }
                }
            }
            // 收纳节直挂发射器根。仅允许与当前出绳口同一发射器的节点参与近手绘制。
            if (r.ropeRoot && r.launch && r.launch->parent == r.ropeRoot->parent) {
                for (auto* node : r.docks) {
                    for (auto* p = r.ropeRoot->parent; p; p = p->parent) {
                        if (p == node->parent) {
                            const auto name = std::string_view(node->name.c_str());
                            r.dockPool[(name[12]-'0')*10 + name[13]-'0'] = node;
                            break;
                        }
                    }
                }
            }
            return r;
        }

        RE::NiPoint3 PathAt(const HookAim::Shot& a_s, float a_tau)
        {
            const auto& p = a_s.path;
            if (p.empty()) {
                return a_s.anchor;
            }
            if (a_tau >= p.back().t) {
                return p.back().p;
            }
            const auto it = std::upper_bound(p.begin(), p.end(), a_tau, [](float t, const HookAim::Sample& s) { return t < s.t; });
            if (it == p.begin()) {
                return p.front().p;
            }
            const auto& b = *it;
            const auto& a = *(it - 1);
            const float f = b.t > a.t ? (a_tau - a.t) / (b.t - a.t) : 0.0f;
            return a.p + (b.p - a.p) * f;
        }

        void HidePuppets(const Refs& a_r)
        {
            for (auto* node : a_r.docks) Hide(node);
            for (const auto& pp : a_r.puppets) {
                Hide(pp.head);
                for (auto* s : pp.segs) {
                    Hide(s);
                }
            }
        }

        void Compute()
        {
            g_writes.clear();
            HookAim::Shot s;
            if (!Settings::hookPuppet) return;
            if (!HookAim::Get(s)) {
                // 法术结束以后，已挂接的 ARTO 仍可能留在场景树数秒。
                // 上一帧在飞的爪头需要最后一次写入隐藏比例，不能停在空中等模型卸载。
                if (g_track.launched && !g_track.done) {
                    auto* player = RE::PlayerCharacter::GetSingleton();
                    if (auto* tree = player ? player->Get3D(false) : nullptr) {
                        HidePuppets(Collect(tree));
                        g_track.done = true;
                    }
                }
                return;
            }
            if (s.serial != g_track.serial || s.start != g_track.start) {
                g_track = Track{};
                g_track.serial = s.serial;
                g_track.start = s.start;
            }
            if (g_track.done) return;
            const float t = std::chrono::duration<float>(HookAim::Clock::now() - s.start).count();
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* tree = player ? player->Get3D(false) : nullptr;
            if (!tree) return;
            // 只有实际读取过本发地面爪口才固定实例。空中和未出膛的取样保持原顺序。
            auto r = Collect(tree, s.serial == mounted.serial ? s.serial : 0);
            // 起手阶段复用绘制本来就要做的收集，跨帧只保留坐标。
            if (!s.fired && r.launch) {
                g_track.lastLaunch = r.launch->world.translate;
                g_track.hasLaunch = true;
            }
            // 跳跃的 back 是旧双模型的交接时刻，之后还有 150 ms 卷绳；普通版 back 已含收纳。
            const float finish = s.back + (s.jumpVisual ? 0.15f : 0.0f);
            if (t >= finish + 0.055f || t > 4.0f) {
                HidePuppets(r);
                // 快收已结束而待机爪头还在等旧时间轴。只接管当前机械的空白段，保持隐藏父节点与跳跃交接。
                if (s.ground && !s.jumpVisual && t < 1.48f && g_track.launched && !r.headRest.empty() &&
                    !HookContact::Interrupted(s.serial)) {
                    for (auto* rest : r.headRest) {
                        auto* parent = rest->parent;
                        if (r.launch && parent && r.launch->parent == parent &&
                            parent->world.scale > .01f && rest->world.scale < .01f) {
                            auto dock = rest->world;
                            dock.scale = 1.25f * parent->world.scale;
                            Put(rest, dock);
                            break;
                        }
                    }
                    return;
                }
                if (Settings::hookLog && g_track.logged)
                    logger::info("[钩索 #{}] 已收纳，惯性位移峰值 {:.2f}", s.serial, g_track.peak);
                g_track.done = true;
                return;
            }
            if (t < s.launch || r.puppets.empty() || !r.ropeRoot || !r.launch || HookContact::Interrupted(s.serial)) {
                HidePuppets(r);
                return;
            }
            if (!g_track.launched) {
                if (!HookAim::GetTrajectory(s.serial, g_track.traj)) {
                    HidePuppets(r);
                    return;
                }
                g_track.launched = true;
            }
            auto& tr = g_track.traj;
            const float tau = t - s.launch;
            RE::NiPoint3 drag;
            if (HookAim::GetDragAnchor(s.serial, drag) && !tr.path.empty()) {
                tr.anchor = drag;
                tr.path.back().p = drag;
            }
            HookRope::Input in;
            in.inertia = Settings::ropeInertia;
            in.tau = tau;
            in.travel = tr.tEnd;
            in.release = s.release - s.launch;
            in.span = finish - s.release;
            in.mouth = r.ropeRoot->world.translate;
            in.rest = r.launch->world.translate;
            in.launcher = r.launch->world.rotate;
            in.scale = std::clamp(tree->world.scale, 0.1f, 10.0f);
            in.anchor = PathAt(tr, tau);
            in.origin = tr.path.empty() ? in.rest : tr.path.front().p;
            in.contact = tr.hit;
            const float at = (std::min)(tau, tr.tEnd);
            const float lo = (std::max)(0.0f, at - 0.006f);
            in.tangent = PathAt(tr, (std::min)(tr.tEnd, at + 0.006f)) - PathAt(tr, lo);
            if (in.tangent.Length() < 0.001f) in.tangent = in.anchor - in.origin;
            if (in.tangent.Length() < 0.001f) in.tangent = Col(in.launcher, 1);

            HookRope::Output out;
            HookRope::Evaluate(in, g_track.pose, out);
            g_track.peak = (std::max)(g_track.peak, out.deflection);
            const auto& active = r.puppets.back();
            for (std::size_t k = 0; k + 1 < r.puppets.size(); ++k) {
                Hide(r.puppets[k].head);
                for (auto* node : r.puppets[k].segs) Hide(node);
            }
            for (auto* h : r.headRest) Hide(h);
            RE::NiTransform head;
            head.translate = out.head;
            head.rotate = out.rotation;
            head.scale = in.scale;
            Put(active.head, head);
            HookContact::Pose(s, tr.tEnd, t, finish, active.head, r.puppets.size() > 1);

            HookRope::Layout layout;
            const bool complete = std::all_of(r.dockPool.begin(), r.dockPool.end(), [](auto* n) { return n != nullptr; });
            const bool continuous = t < finish && HookSkin::Draw(out, in.scale, in.launcher, s.serial);
            if (t < finish && !continuous) HookRope::Arrange(out, complete, in.scale, layout);
            for (int i = 0; i < kSegments; ++i) {
                auto* node = active.segs[i];
                if (!node) continue;
                if (!layout.usesShortSegments && i < layout.used) Put(node, layout.pieces[i]);
                else Hide(node);
            }
            for (auto* node : r.docks) {
                const auto name = std::string_view(node->name.c_str());
                const int i = 10 * (name[12]-'0') + (name[13]-'0');
                if (layout.usesShortSegments && i < layout.used && r.dockPool[i] == node) Put(node, layout.pieces[i]);
                else Hide(node);
            }
            if (Settings::hookLog && !g_track.logged) {
                g_track.logged = true;
                logger::info("[钩索 #{}] 首帧 {:.3f} s，轨迹起点误差 {:.2f}，短节 {}，派生 {}，松钩 {:.3f}，收好 {:.3f}",
                    s.serial, tau, (in.origin-in.rest).Length(), complete, s.jumpVisual, s.release, finish);
            }
        }

        // 每轮单独收集。先登记父节点再登记子节点，倒序刷新时所有子树都已更新。
        struct BoundBatch
        {
            using Object = RE::NiAVObject;
            std::array<Object*, 2048> slots{};
            std::array<Object*, 1536> order;
            std::size_t count = 0;

            bool Add(Object* obj, unsigned depth = 0)
            {
                if (!obj) return true;
                if (depth >= 128 || count + depth >= order.size()) return false;
                auto h = reinterpret_cast<std::uintptr_t>(obj) >> 4;
                h = (h ^ (h >> 11)) & (slots.size() - 1);
                while (slots[h]) {
                    if (slots[h] == obj) return true;
                    h = (h + 1) & (slots.size() - 1);
                }
                slots[h] = obj;
                auto* parent = obj->parent;
                if (parent && (!parent->name.c_str() || std::string_view(parent->name.c_str()) != "NPC")) {
                    if (!Add(parent, depth + 1)) return false;
                }
                order[count++] = obj;
                return true;
            }
        };

        bool RefreshOnce()
        {
            BoundBatch batch;
            for (auto& w : g_writes) {
                if (!batch.Add(w.object.get())) return false;
            }
            while (batch.count) batch.order[--batch.count]->UpdateWorldBound();
            return true;
        }

        void Apply()
        {
            if (g_writes.empty()) return;
            for (auto& w : g_writes) {
                w.object->local = w.local;
                w.object->world = w.world;
            }
            // 极端层级或实例过多时沿用原始路径，不丢弃任何刷新。
            if (Settings::batchBounds && RefreshOnce()) return;
            for (auto& w : g_writes) {
                for (auto* o = w.object.get(); o; o = o->parent) {
                    o->UpdateWorldBound();
                    if (o->parent && o->parent->name.c_str() && std::string_view(o->parent->name.c_str()) == "NPC") {
                        break;   // 到挂点为止，再往上由引擎自己刷新
                    }
                }
            }
        }

        struct FrameHook
        {
            static void thunk()
            {
                func();
                HookControls::Tick();
                HookFacing::Update();   // 3.9.2：锁朝向到时释放
                HookAim::Tick();        // 4.6.0：出膛回调与平滑牵引独立于木偶实例
                HookSkin::Begin();
                Compute();
                HookSkin::End();
                Apply();
                HookContact::Commit();
                CastSwitch::TickView();
                PileLight::Tick();
                PileFire::Tick();
                CastTiming::Tick();
            }
            static inline REL::Relocation<decltype(thunk)> func;
        };

        struct LateHook
        {
            static void thunk(void* a_this)
            {
                func(a_this);
                Apply();
            }
            static inline REL::Relocation<decltype(thunk)> func;
        };

        bool IsCall(std::uintptr_t a_addr) { return *reinterpret_cast<const std::uint8_t*>(a_addr) == 0xE8; }
    }

    void Reset()
    {
        g_writes.clear();
        mounted = {};
        g_track = {};
    }

    bool ReadLaunchPoint(RE::PlayerCharacter* player, std::uint32_t serial, RE::NiPoint3& out, bool requireFlight)
    {
        if (!Settings::hookPuppet) return false;
        // 地面提前出膛时，挂接发射器、爪头和抽出收纳爪的时刻可能不同。只使用同一帧的可见爪口。
        if (auto* tree = player->Get3D(false)) {
            const auto r = Collect(tree, requireFlight ? serial : 0);
            if (r.launch) {
                out = r.launch->world.translate;
                if (!requireFlight) return true;
                if (r.launch->world.scale <= .01f || !r.ropeRoot ||
                    r.launch->parent != r.ropeRoot->parent || r.puppets.empty()) return false;
                mounted = { serial, reinterpret_cast<std::uintptr_t>(r.launch),
                            reinterpret_cast<std::uintptr_t>(r.puppets.back().head) };
                return true;
            }
        }
        if (requireFlight || serial != g_track.serial || !g_track.hasLaunch) return false;
        out = g_track.lastLaunch;
        return true;
    }

    void Install()
    {
        const REL::Relocation<std::uintptr_t> mainUpdate{ REL::VariantID(35565, 36564, 0x5BAB10) };
        const auto frame = mainUpdate.address() + REL::VariantOffset(0x748, 0xC26, 0x7EE).offset();
        const auto late = mainUpdate.address() + REL::VariantOffset(0x56D, 0x9DC, 0x611).offset();
        if (!IsCall(frame) || !IsCall(late)) {
            logger::error("[钩爪] 主循环调用点不是 call 指令（其他插件改过？），木偶钩爪与红温灯不启用");
            return;
        }
        const bool curves = HookRope::Load("Data\\SKSE\\Plugins\\NightreignWylderSkills.rope");
        logger::info("[钩索] 绳腹惯性 {:.2f}，{}", Settings::ropeInertia, curves ? "源曲线已载入" : "数据缺失或损坏，使用直线回收");
        auto& trampoline = SKSE::GetTrampoline();
        FrameHook::func = trampoline.write_call<5>(frame, FrameHook::thunk);
        LateHook::func = trampoline.write_call<5>(late, LateHook::thunk);
        PileFire::Enable();
        logger::info("[钩爪] 已挂接主循环（{:X} / {:X}）", frame - REL::Module::get().base(), late - REL::Module::get().base());
    }
}
