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
        constexpr int   kSkinBorn = 74;      // 源包 02_GrapplingHook：Born00~73
        constexpr float kSegLen = 32.0f;     // hook_rope.ROPE_SEG_LEN
        constexpr float kHidden = 0.001f;    // hook_rope.HIDDEN
        constexpr float kTurnTime = 0.05f;   // 出膛后转向飞行方向的时间（hook_ids.HOOK_TURN_TIME）

        struct Puppet
        {
            RE::NiAVObject*                     head = nullptr;
            std::array<RE::NiAVObject*, kSegments> segs{};
        };

        // 4.2.1 Phase 0：源包蒙皮实例（NWS_HookMount 下保留源根 + 76 根 skin 骨）
        struct Skin
        {
            RE::NiAVObject*                      root = nullptr;
            RE::NiAVObject*                      body = nullptr;
            RE::NiAVObject*                      shape = nullptr;
            std::array<RE::NiAVObject*, kSkinBorn> born{};
            RE::NiAVObject*                      end = nullptr;
            bool valid() const { return root && born[0] && end; }
        };

        struct Refs
        {
            RE::NiAVObject*             ropeRoot = nullptr;
            RE::NiAVObject*             launch = nullptr;
            RE::NiAVObject*             handover = nullptr;
            std::vector<RE::NiAVObject*> headRest;
            std::vector<Puppet>         puppets;
            std::vector<Skin>           skins;
            bool                        sawMount = false;
            bool                        sawSource = false;
            bool                        sawBorn = false;
            bool                        sawEnd = false;
            bool                        sawShape = false;
            std::vector<std::string>    names;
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
            // 4.2.1 Phase 0：源蒙皮骨链的基准旋转 / 缩放（第一次看到 NWS_HookMount 时取）
            bool            skinBaseSet = false;
            RE::NiMatrix3   skinRot{};
            float           skinScale = 1.0f;
            RE::NiAVObject* skinShape = nullptr;
            bool            diag = false;
            bool            skinStarted = false;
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

        void HideSkin(const Skin& a_sk)
        {
            Hide(a_sk.body);
            for (auto* b : a_sk.born) {
                Hide(b);
            }
            Hide(a_sk.end);
        }

        void HideSkins(const Refs& a_r)
        {
            for (const auto& sk : a_r.skins) {
                HideSkin(sk);
            }
        }

        // 第一次看到源蒙皮时取骨链基准：源 NIF 的 Born 骨只做平移，旋转 / 缩放保持根节点即可。
        void CaptureSkinBase(const Skin& a_sk)
        {
            if (g_track.skinBaseSet || !a_sk.born[0]) {
                return;
            }
            g_track.skinRot = a_sk.born[0]->world.rotate;
            g_track.skinScale = a_sk.born[0]->world.scale > 1e-6f ? a_sk.born[0]->world.scale : 1.0f;
            g_track.skinShape = a_sk.shape;
            g_track.skinBaseSet = true;
        }

        Refs Collect(RE::NiAVObject* a_root)
        {
            Refs r;
            RE::BSVisit::TraverseScenegraphObjects(a_root, [&](RE::NiAVObject* a_obj) {
                const std::string_view n = a_obj->name.c_str() ? a_obj->name.c_str() : "";
                const bool keepNames = Settings::hookLog && !g_track.diag && (n.starts_with("NWS_") || n == "MechanicalSpace_02" ||
                    n == "Mechanical_02__BoneEnd" || n == "02_GrapplingHook");
                if (keepNames) {
                    r.names.emplace_back(n.data(), n.size());
                }
                // 4.2.1：源蒙皮的骨架根是 MechanicalSpace_02（NWS_HookMount 只是外层挂载根）。
                //   之前只在 NWS_HookMount 上开实例，若游戏挂接时改了根名 / 只保留源根，插件就收不到 skin；
                //   现在以源根为准，NWS_HookMount 只记诊断。
                if (n == "NWS_HookMount") {
                    r.sawMount = true;
                    return RE::BSVisit::BSVisitControl::kContinue;
                }
                if (n == "MechanicalSpace_02") {
                    r.sawSource = true;
                    r.skins.push_back({});
                    r.skins.back().root = a_obj;
                    return RE::BSVisit::BSVisitControl::kContinue;
                }
                constexpr std::string_view kBorn = "Mechanical_02__Born";
                if (n.size() == kBorn.size() + 2 && n.starts_with(kBorn) && std::isdigit(static_cast<unsigned char>(n[kBorn.size()])) &&
                    std::isdigit(static_cast<unsigned char>(n[kBorn.size() + 1]))) {
                    r.sawBorn = true;
                    const int k = (n[kBorn.size()] - '0') * 10 + (n[kBorn.size() + 1] - '0');
                    if (k < kSkinBorn && !r.skins.empty()) {
                        r.skins.back().born[k] = a_obj;
                    }
                    return RE::BSVisit::BSVisitControl::kContinue;
                }
                if (!r.skins.empty()) {
                    if (n == "Mechanical_02__BoneEnd") {
                        r.sawEnd = true;
                        r.skins.back().end = a_obj;
                        return RE::BSVisit::BSVisitControl::kContinue;
                    }
                    if (n == "Mechanical_02__Body") {
                        r.skins.back().body = a_obj;
                        return RE::BSVisit::BSVisitControl::kContinue;
                    }
                    if (n == "02_GrapplingHook") {
                        r.sawShape = true;
                        r.skins.back().shape = a_obj;
                        return RE::BSVisit::BSVisitControl::kContinue;
                    }
                }
                if (!n.starts_with("NWS_")) {
                    return RE::BSVisit::BSVisitControl::kContinue;
                }
                if (n == "NWS_PHead") {
                    r.puppets.push_back({ a_obj });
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
                } else if (n == "NWS_HookHeadRest") {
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

        // 4.2.1 Phase 0：源蒙皮骨链直线版。
        //   发射器口 S → 钩爪头 E，Born00~73 均匀分布，BoneEnd 在 E；Body 留在 S。
        //   源 NIF 的所有 Born 骨只有平移，旋转保持源根即可；先验证蒙皮能跟骨链连续变形，再在 4.3.0 做样条 / 收回混合。
        void ComputeSkin(const HookAim::Shot& a_s, float a_t, const Refs& a_r)
        {
            if (a_r.skins.empty()) {
                return;
            }
            const auto& sk = a_r.skins.back();
            if (!sk.valid() || !a_r.ropeRoot) {
                HideSkin(sk);
                return;
            }
            CaptureSkinBase(sk);
            if (a_t >= a_s.release) {
                if (Settings::hookLog && !g_track.logged) {
                    g_track.logged = true;
                    const auto S = a_r.ropeRoot->world.translate;
                    const auto E = PathAt(g_track.traj, a_s.release - a_s.launch);
                    logger::info("[钩爪 #{}] 源蒙皮松钩：骨链 {} 根 + BoneEnd，发射器口到钩头 {:.0f}，末端 ({:.0f}, {:.0f}, {:.0f})",
                        a_s.serial, kSkinBorn, (E - S).Length(), E.x, E.y, E.z);
                }
                HideSkin(sk);
                HidePuppets(a_r);
                return;
            }
            // 旧实例只留最后一个；隐藏其余源蒙皮与木偶
            for (std::size_t k = 0; k + 1 < a_r.skins.size(); ++k) {
                HideSkin(a_r.skins[k]);
            }
            HidePuppets(a_r);
            for (auto* h : a_r.headRest) {
                Hide(h);
            }
            const auto S = a_r.ropeRoot->world.translate;
            const auto E = PathAt(g_track.traj, a_t - a_s.launch);
            const auto v = E - S;
            const float L = v.Length();
            const auto dir = Normalize(v);
            if (Settings::hookLog && !g_track.skinStarted) {
                g_track.skinStarted = true;
                logger::info("[钩爪 #{}] 源蒙皮驱动开始：骨链 {} 根 + BoneEnd，S=({:.0f}, {:.0f}, {:.0f})，E=({:.0f}, {:.0f}, {:.0f})，绳长 {:.0f}",
                    a_s.serial, kSkinBorn, S.x, S.y, S.z, E.x, E.y, E.z, L);
            }
            RE::NiTransform w;
            w.rotate = g_track.skinRot;
            w.scale = g_track.skinScale;
            w.translate = S;
            if (sk.body) {
                Put(sk.body, w);
            }
            for (int i = 0; i < kSkinBorn; ++i) {
                if (!sk.born[i]) {
                    continue;
                }
                w.translate = S + dir * (L * (static_cast<float>(i) / static_cast<float>(kSkinBorn)));
                Put(sk.born[i], w);
            }
            w.translate = E;
            Put(sk.end, w);
            g_track.skinShape = sk.shape;
        }

        void Compute()
        {
            g_writes.clear();
            g_track.skinShape = nullptr;
            if (!Settings::hookPuppet && !Settings::skinHook) {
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
            const bool skinAvailable = Settings::skinHook && !r.skins.empty() && r.skins.back().valid();
            const Skin* skin = skinAvailable ? &r.skins.back() : nullptr;
            if (skin) {
                CaptureSkinBase(*skin);   // 出膛前也要先取基准，之后 HideSkin 只压骨头，不动挂载根
            }
            if (Settings::hookLog && !g_track.diag && t >= s.launch) {
                g_track.diag = true;
                std::string names;
                for (std::size_t i = 0; i < r.names.size() && i < 16; ++i) {
                    if (!names.empty()) {
                        names += ',';
                    }
                    names += r.names[i];
                }
                logger::info("[钩爪 #{}] 场景收集：mount={} source={} born={} end={} shape={}；skins={} valid={}；ropeRoot={} launch={} handover={}；puppets={}；names={}",
                    s.serial, r.sawMount, r.sawSource, r.sawBorn, r.sawEnd, r.sawShape, r.skins.size(), skin != nullptr,
                    r.ropeRoot != nullptr, r.launch != nullptr, r.handover != nullptr, r.puppets.size(), names);
            }
            if (t >= s.back || t > 4.0f) {
                HidePuppets(r);
                HideSkins(r);
                g_track.done = true;
                return;
            }
            if (t < s.launch || !r.ropeRoot || !r.launch || (!skin && !r.handover)) {
                HidePuppets(r);
                HideSkins(r);
                return;
            }
            const float tau = t - s.launch;
            if (!g_track.launched) {
                g_track.launched = true;
                g_track.launchRot = r.launch->world.rotate;
                g_track.traj = s;
                HookAim::Trace(player, r.launch->world.translate, g_track.traj);
                g_track.launchYaw = player->GetAngleZ();
                // 4.2.0：出膛帧把角色转向锚点（镜头准心可能不在正前方）；插件按锚点拉，朝向只影响动画
                if (Settings::aimTurn) {
                    const auto p = player->GetPosition();
                    const float fx = g_track.traj.anchor.x - p.x, fy = g_track.traj.anchor.y - p.y;
                    if (fx * fx + fy * fy > 100.0f) {
                        HookFacing::FaceYaw(std::atan2(fx, fy));
                    }
                }
                // 4.0.0 C 方案：用同一个锚点开始插件拉拽（动作根位移已在构建时清零）
                HookPull::Begin(player, g_track.traj);
            }
            if (skin) {
                ComputeSkin(s, t, r);
                return;
            }
            if (!r.skins.empty()) {
                HideSkins(r);   // bSkinHook=0 但部署的仍是源蒙皮 NIF：别让源模型静止挂在手上
            }
            if (r.puppets.empty()) {
                HidePuppets(r);
                return;
            }
            // 飞行期间发射器里的收纳钩爪头不显示（钩爪已射出）
            for (auto* h : r.headRest) {
                Hide(h);
            }
            const auto& tr = g_track.traj;
            RE::NiPoint3 pos;
            RE::NiMatrix3 rot;
            const auto hand = r.handover->world.translate;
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
                rot = Slerp(g_track.relRot, r.handover->world.rotate, h01);
            }
            g_track.prevHand = hand;
            g_track.prevTime = now;
            g_track.hasPrevHand = true;

            RE::NiTransform head;
            head.rotate = rot;
            head.translate = pos;
            head.scale = root3D->world.scale;
            const auto S = r.ropeRoot->world.translate;
            const auto v = pos - S;
            const float L = v.Length();
            const auto dirRope = Normalize(v);
            const auto ropeRot = RopeFrame(dirRope);
            const int used = L < 1.0f ? 0 : (std::min)(kSegments, static_cast<int>(std::ceil(L / kSegLen)));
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
                        w.translate = S + dirRope * (kSegLen * 0.5f + (L - kSegLen) * (used > 1 ? static_cast<float>(i) / (used - 1) : 0.5f));
                        w.scale = 1.0f;
                    } else {
                        w.translate = S;
                        w.scale = kHidden;
                    }
                    Put(pp.segs[i], w);
                }
            }
            if (Settings::hookLog && !g_track.logged && t >= s.release) {
                g_track.logged = true;
                logger::info("[钩爪 #{}] 松钩：出膛后角色转了 {:.1f}°，钩爪头离交接点 {:.0f}，绳长 {:.0f}（{} 节），木偶实例 {} 个", s.serial,
                    (player->GetAngleZ() - g_track.launchYaw) * 57.29578f, (hand - pos).Length(), L,
                    used, r.puppets.size());
            }
        }

        void Apply()
        {
            for (auto& w : g_writes) {
                w.object->local = w.local;
                w.object->world = w.world;
            }
            if (g_track.skinShape) {
                g_track.skinShape->UpdateWorldBound();   // 蒙皮网格的包围体不跟骨头自动刷新，手动更新防剔除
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
                Compute();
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
