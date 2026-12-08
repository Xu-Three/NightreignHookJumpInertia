#include "HookPuppet.h"
#include "HookAim.h"
#include "HookFacing.h"
#include "HookPull.h"
#include "Settings.h"

namespace HookPuppet
{
    namespace
    {
        constexpr int   kSegments = 56;      // scripts\nightreign-skills\hook_ids.PUPPET_SEGMENTS
        constexpr float kSegLen = 32.0f;     // hook_rope.ROPE_SEG_LEN
        constexpr float kHidden = 0.001f;    // hook_rope.HIDDEN
        constexpr float kTurnTime = 0.05f;   // 出膛后转向飞行方向的时间（hook_ids.HOOK_TURN_TIME）

        struct Puppet
        {
            RE::NiAVObject*                     head = nullptr;
            std::array<RE::NiAVObject*, kSegments> segs{};
            // 4.3.0：发射器参照点按特效实例配对，避免连续施放时用上一次的发射器口驱动新钩爪
            RE::NiAVObject*                     ropeRoot = nullptr;
            RE::NiAVObject*                     launch = nullptr;
            RE::NiAVObject*                     handover = nullptr;
        };

        struct Refs
        {
            RE::NiAVObject*             ropeRoot = nullptr;
            RE::NiAVObject*             launch = nullptr;
            RE::NiAVObject*             handover = nullptr;
            std::vector<RE::NiAVObject*> headRest;
            std::vector<Puppet>         puppets;
        };

        struct Track   // 每次施放的运行状态（序号变了就重置）
        {
            std::uint32_t   serial = 0;
            bool            launched = false, released = false, done = false, logged = false;
            RE::NiPoint3    offset{}, lastPos{}, relPos{}, prevHand{};
            RE::NiMatrix3   launchRot{}, lastRot{}, relRot{};
            bool            hasPrevHand = false;
            HookAim::Clock::time_point prevTime{};
            HookAim::Shot   traj;   // 3.9.1：出膛那一帧算的轨迹（起点 = 真实出膛点、方向 = 此刻朝向）
            float           launchYaw = 0.0f;
            float           maxRopeL = 0.0f, maxSegScale = 1.0f;  // 4.10.9 ①：飞行段最大绳长与节距缩放（验收用）
        };

        struct Write
        {
            RE::NiAVObject* object;
            RE::NiTransform local, world;
        };

        Track              g_track;
        std::vector<Write> g_writes;

        RE::NiPoint3 Normalize(const RE::NiPoint3& a_v)
        {
            const float n = a_v.Length();
            return n > 1e-6f ? a_v / n : RE::NiPoint3(0.0f, 1.0f, 0.0f);
        }

        RE::NiPoint3 Col(const RE::NiMatrix3& a_m, int a_j) { return { a_m.entry[0][a_j], a_m.entry[1][a_j], a_m.entry[2][a_j] }; }

        RE::NiMatrix3 FromCols(const RE::NiPoint3& a_x, const RE::NiPoint3& a_y, const RE::NiPoint3& a_z)
        {
            RE::NiMatrix3 m;
            for (int i = 0; i < 3; ++i) {
                m.entry[i][0] = a_x[i];
                m.entry[i][1] = a_y[i];
                m.entry[i][2] = a_z[i];
            }
            return m;
        }

        RE::NiMatrix3 Transpose(const RE::NiMatrix3& a_m)
        {
            RE::NiMatrix3 t;
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) {
                    t.entry[i][j] = a_m.entry[j][i];
                }
            }
            return t;
        }

        // 四元数（w, x, y, z）：矩阵互转、最小转角、球面插值
        std::array<float, 4> ToQuat(const RE::NiMatrix3& a_m)
        {
            const auto& e = a_m.entry;
            std::array<float, 4> q{};
            const float tr = e[0][0] + e[1][1] + e[2][2];
            if (tr > 0.0f) {
                const float s = std::sqrt(tr + 1.0f) * 2.0f;
                q = { 0.25f * s, (e[2][1] - e[1][2]) / s, (e[0][2] - e[2][0]) / s, (e[1][0] - e[0][1]) / s };
            } else if (e[0][0] > e[1][1] && e[0][0] > e[2][2]) {
                const float s = std::sqrt(1.0f + e[0][0] - e[1][1] - e[2][2]) * 2.0f;
                q = { (e[2][1] - e[1][2]) / s, 0.25f * s, (e[0][1] + e[1][0]) / s, (e[0][2] + e[2][0]) / s };
            } else if (e[1][1] > e[2][2]) {
                const float s = std::sqrt(1.0f + e[1][1] - e[0][0] - e[2][2]) * 2.0f;
                q = { (e[0][2] - e[2][0]) / s, (e[0][1] + e[1][0]) / s, 0.25f * s, (e[1][2] + e[2][1]) / s };
            } else {
                const float s = std::sqrt(1.0f + e[2][2] - e[0][0] - e[1][1]) * 2.0f;
                q = { (e[1][0] - e[0][1]) / s, (e[0][2] + e[2][0]) / s, (e[1][2] + e[2][1]) / s, 0.25f * s };
            }
            return q;
        }

        RE::NiMatrix3 FromQuat(const std::array<float, 4>& a_q)
        {
            const float w = a_q[0], x = a_q[1], y = a_q[2], z = a_q[3];
            RE::NiMatrix3 m;
            m.entry[0][0] = 1 - 2 * (y * y + z * z);
            m.entry[0][1] = 2 * (x * y - z * w);
            m.entry[0][2] = 2 * (x * z + y * w);
            m.entry[1][0] = 2 * (x * y + z * w);
            m.entry[1][1] = 1 - 2 * (x * x + z * z);
            m.entry[1][2] = 2 * (y * z - x * w);
            m.entry[2][0] = 2 * (x * z - y * w);
            m.entry[2][1] = 2 * (y * z + x * w);
            m.entry[2][2] = 1 - 2 * (x * x + y * y);
            return m;
        }

        RE::NiMatrix3 Slerp(const RE::NiMatrix3& a_a, const RE::NiMatrix3& a_b, float a_u)
        {
            auto qa = ToQuat(a_a), qb = ToQuat(a_b);
            float d = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3];
            if (d < 0.0f) {
                for (auto& v : qb) {
                    v = -v;
                }
                d = -d;
            }
            std::array<float, 4> q{};
            if (d > 0.9995f) {
                for (int i = 0; i < 4; ++i) {
                    q[i] = qa[i] + (qb[i] - qa[i]) * a_u;
                }
            } else {
                const float th = std::acos(d), s = std::sin(th);
                const float wa = std::sin((1 - a_u) * th) / s, wb = std::sin(a_u * th) / s;
                for (int i = 0; i < 4; ++i) {
                    q[i] = qa[i] * wa + qb[i] * wb;
                }
            }
            const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
            for (auto& v : q) {
                v /= n;
            }
            return FromQuat(q);
        }

        // 把 a_rot 的 +Y 最小转角转到 a_dir（保留滚转）
        RE::NiMatrix3 TurnTo(const RE::NiMatrix3& a_rot, const RE::NiPoint3& a_dir)
        {
            const auto a = Normalize(Col(a_rot, 1)), b = Normalize(a_dir);
            const auto c = a.Cross(b);
            const float d = a.Dot(b);
            if (d < -0.9999f) {
                return a_rot;
            }
            std::array<float, 4> q{ 1.0f + d, c.x, c.y, c.z };
            const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
            for (auto& v : q) {
                v /= n;
            }
            return FromQuat(q) * a_rot;
        }

        // 局部 +Y → a_dir，+Z 尽量朝上（钩索节，同 hook_rope._frame）
        RE::NiMatrix3 RopeFrame(const RE::NiPoint3& a_dir)
        {
            const auto y = Normalize(a_dir);
            RE::NiPoint3 up(0.0f, 0.0f, 1.0f);
            if (std::abs(y.Dot(up)) > 0.95f) {
                up = { 1.0f, 0.0f, 0.0f };
            }
            const auto x = Normalize(y.Cross(up));
            return FromCols(x, y, x.Cross(y));
        }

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
            g_writes.push_back({ a_obj, local, a_world });
            if (auto* node = a_obj->AsNode()) {
                for (auto& child : node->GetChildren()) {
                    if (child) {
                        RE::NiTransform cw;
                        cw.rotate = a_world.rotate * child->local.rotate;
                        cw.translate = a_world.translate + a_world.rotate * (child->local.translate * a_world.scale);
                        cw.scale = a_world.scale * child->local.scale;
                        g_writes.push_back({ child.get(), child->local, cw });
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

        Refs Collect(RE::NiAVObject* a_root)
        {
            Refs r;
            RE::BSVisit::TraverseScenegraphObjects(a_root, [&](RE::NiAVObject* a_obj) {
                const std::string_view n = a_obj->name.c_str() ? a_obj->name.c_str() : "";
                if (!n.starts_with("NWS_")) {
                    return RE::BSVisit::BSVisitControl::kContinue;
                }
                if (n == "NWS_PHead") {
                    Puppet pp{};
                    pp.head = a_obj;
                    pp.ropeRoot = r.ropeRoot;
                    pp.launch = r.launch;
                    pp.handover = r.handover;
                    r.puppets.push_back(pp);
                } else if (n.size() == 11 && n.starts_with("NWS_PRope") && std::isdigit(n[9]) && std::isdigit(n[10])) {
                    const int k = (n[9] - '0') * 10 + (n[10] - '0');
                    if (k < kSegments && !r.puppets.empty()) {
                        r.puppets.back().segs[k] = a_obj;   // 同一实例里钩索节紧跟在钩爪头之后（hook_nodes.add_puppet 的顺序）
                    }
                } else if (n == "NWS_RopeRoot") {
                    r.ropeRoot = a_obj;                     // 多个发射器实例时取最后挂上的（新施放的）
                } else if (n == "NWS_LaunchPt") {
                    r.launch = a_obj;
                } else if (n == "NWS_HandoverPt") {
                    r.handover = a_obj;
                } else if (n == "NWS_HookHeadRest" || n.starts_with("NWS_DockRope")) {
                    // 4.3.0：收纳静态头与 40 节预烘焙钩索改用木偶绳索连续收回，隐藏以消除断裂错位
                    r.headRest.push_back(a_obj);
                }
                return RE::BSVisit::BSVisitControl::kContinue;
            });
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
            if (!Settings::hookPuppet) {
                return;
            }
            HookAim::Shot s;
            if (!HookAim::Get(s)) {
                return;
            }
            if (s.serial != g_track.serial) {
                g_track = Track{};
                g_track.serial = s.serial;
            }
            if (g_track.done) {
                return;
            }
            const auto now = HookAim::Clock::now();
            const float t = std::chrono::duration<float>(now - s.start).count();
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* root3D = player ? player->Get3D(false) : nullptr;
            if (!root3D) {
                return;
            }
            const auto r = Collect(root3D);
            const auto* active = r.puppets.empty() ? nullptr : &r.puppets.back();
        auto* ropeRoot = active && active->ropeRoot ? active->ropeRoot : r.ropeRoot;
        auto* launch = active && active->launch ? active->launch : r.launch;
        auto* handover = active && active->handover ? active->handover : r.handover;
        // 4.6.0：真实出膛点交给 HookAim::Tick（出膛回调已不依赖本函数是否收集到木偶实例）
        if (launch) {
            HookAim::SetLaunchPoint(s.serial, launch->world.translate);
        }
        if (t >= s.back || t > 4.0f) {
                HidePuppets(r);
                g_track.done = true;
                return;
            }
            if (t < s.launch || r.puppets.empty() || !ropeRoot || !launch || !handover) {
                HidePuppets(r);
                return;
            }
            // 飞行期间发射器里的收纳钩爪头不显示（钩爪已射出）
            for (auto* h : r.headRest) {
                Hide(h);
            }
            const float tau = t - s.launch;
            if (!g_track.launched) {
                // 4.6.0：轨迹 / 转向 / 拉拽 / 拉目标都由 HookAim::Tick 独立算好，木偶只负责摆视觉
                HookAim::Shot traj;
                if (!HookAim::GetTrajectory(s.serial, traj)) {
                    HidePuppets(r);
                    return;   // 等 Tick 发布轨迹（通常下一帧），玩法逻辑不因此停摆
                }
                g_track.launched = true;
                g_track.launchRot = launch->world.rotate;
                g_track.traj = traj;
                g_track.launchYaw = player->GetAngleZ();
            }
            auto& tr = g_track.traj;
            // 4.6.0：平滑牵引期间钩索锚点跟着目标当前位置走，避免目标移动后绳子指向旧位置
            RE::NiPoint3 dragAnchor;
            if (HookAim::GetDragAnchor(s.serial, dragAnchor) && !tr.path.empty()) {
                tr.anchor = dragAnchor;
                tr.path.back().p = dragAnchor;
            }
            RE::NiPoint3 pos;
            RE::NiMatrix3 rot;
            // 4.3.0：收回目标改为发射器口，木偶绳索连续缩短到手边，不再交接给预烘焙收纳动画
            const auto S = ropeRoot->world.translate;
            const auto hand = S;
            if (t < s.release) {
                pos = PathAt(tr, tau);
                const float d = 1.0f / 120.0f;
                auto dir = PathAt(tr, (std::min)(tau, tr.tEnd - d) + d) - PathAt(tr, (std::min)(tau, tr.tEnd - d));
                if (dir.Length() < 1e-3f) {
                    rot = g_track.lastRot;
                } else {
                    const auto aim = TurnTo(g_track.launchRot, dir);
                    rot = tau < kTurnTime ? Slerp(g_track.launchRot, aim, tau / kTurnTime) : aim;
                }
                g_track.lastPos = pos;
                g_track.lastRot = rot;
            } else {
                if (!g_track.released) {
                    g_track.released = true;
                    g_track.relPos = g_track.lastPos;
                    g_track.relRot = g_track.lastRot;
                }
                const float span = s.back - s.release;
                const float u = std::clamp((t - s.release) / span, 0.0f, 1.0f);
                RE::NiPoint3 vel{};
                const float dt = std::chrono::duration<float>(now - g_track.prevTime).count();
                if (g_track.hasPrevHand && dt > 1e-4f) {
                    vel = (hand - g_track.prevHand) / dt;
                }
                const float h01 = u * u * (3.0f - 2.0f * u), h11 = u * u * (u - 1.0f);
                pos = g_track.relPos + (hand - g_track.relPos) * h01 + vel * (span * h11);
                rot = Slerp(g_track.relRot, handover->world.rotate, h01);
            }
            g_track.prevHand = hand;
            g_track.prevTime = now;
            g_track.hasPrevHand = true;

            RE::NiTransform head;
            head.rotate = rot;
            head.translate = pos;
            head.scale = root3D->world.scale;
            const auto v = pos - S;
            const float L = v.Length();
            const auto dirRope = Normalize(v);
            const auto ropeRot = RopeFrame(dirRope);
            const int used = L < 1.0f ? 0 : (std::min)(kSegments, static_cast<int>(std::ceil(L / kSegLen)));
            // 4.10.9 ①：按实际节点间距拉伸每节，56 节在任意长度下首尾相接（不改 NIF、不加节点）。
            //   pitch = 相邻节中心距；segScale = pitch / 32，短绳时 <1（轻微重叠，同原有行为）。
            const float pitch = used > 1 ? (L - kSegLen) / static_cast<float>(used - 1) : L;
            const float segScale = (std::max)(pitch / kSegLen, 0.01f);
            if (t < s.release) {
                g_track.maxRopeL = (std::max)(g_track.maxRopeL, L);
                g_track.maxSegScale = (std::max)(g_track.maxSegScale, segScale);
            }
            // 3.9.0：同一时刻可能挂着上一次施放的木偶实例（钩爪特效 3 s 才消失），只驱动最后挂上的那个，其余隐藏
            for (std::size_t k = 0; k + 1 < r.puppets.size(); ++k) {
                Hide(r.puppets[k].head);
                for (auto* sg : r.puppets[k].segs) {
                    Hide(sg);
                }
            }
            {
                const auto& pp = r.puppets.back();
                Put(pp.head, head);
                for (int i = 0; i < kSegments; ++i) {
                    if (!pp.segs[i]) {
                        continue;
                    }
                    RE::NiTransform w;
                    w.rotate = ropeRot;
                    if (i < used && L <= kSegLen) {
                        w.translate = S + dirRope * (L * 0.5f);
                        w.scale = L / kSegLen;
                    } else if (i < used) {
                        w.translate = S + dirRope * (kSegLen * segScale * 0.5f + (L - kSegLen) * (used > 1 ? static_cast<float>(i) / (used - 1) : 0.5f));
                        w.scale = segScale;
                    } else {
                        w.translate = S;
                        w.scale = kHidden;
                    }
                    Put(pp.segs[i], w);
                }
            }
            if (Settings::hookLog && !g_track.logged && t >= s.release) {
                g_track.logged = true;
                // 4.10.9 A3：真实发射器口与轨迹首点的 Z 差，量化「绳索发射位置浮空」
                const float muzzleGap = tr.path.empty() ? 0.0f : S.z - tr.path.front().p.z;
                logger::info("[钩爪 #{}] 松钩：出膛后角色转了 {:.1f}°，钩爪头离发射器口 {:.0f}，绳长 {:.0f}（{} 节），最大绳长 {:.0f}（节距 ×{:.2f}），发射器口高差 {:.0f}，木偶实例 {} 个",
                    s.serial, (player->GetAngleZ() - g_track.launchYaw) * 57.29578f, (hand - pos).Length(), L,
                    used, g_track.maxRopeL, g_track.maxSegScale, muzzleGap, r.puppets.size());
            }
        }

        void Apply()
        {
            for (auto& w : g_writes) {
                w.object->local = w.local;
                w.object->world = w.world;
            }
            for (auto& w : g_writes) {
                for (auto* o = w.object; o; o = o->parent) {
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
                HookFacing::Update();   // 3.9.2：锁朝向到时释放
                Compute();              // 先收集真实出膛点 / 摆木偶
                HookAim::Tick();        // 4.6.0：出膛回调与平滑牵引独立于木偶实例
                Apply();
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

    void Install()
    {
        const REL::Relocation<std::uintptr_t> mainUpdate{ REL::VariantID(35565, 36564, 0x5BAB10) };
        const auto frame = mainUpdate.address() + REL::VariantOffset(0x748, 0xC26, 0x7EE).offset();
        const auto late = mainUpdate.address() + REL::VariantOffset(0x56D, 0x9DC, 0x611).offset();
        if (!IsCall(frame) || !IsCall(late)) {
            logger::error("[钩爪] 主循环调用点不是 call 指令（其他插件改过？），木偶钩爪不启用");
            return;
        }
        auto& trampoline = SKSE::GetTrampoline();
        FrameHook::func = trampoline.write_call<5>(frame, FrameHook::thunk);
        LateHook::func = trampoline.write_call<5>(late, LateHook::thunk);
        logger::info("[钩爪] 已挂接主循环（{:X} / {:X}）", frame - REL::Module::get().base(), late - REL::Module::get().base());
    }
}
