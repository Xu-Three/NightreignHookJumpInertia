#include "HookRope.h"
#include "HookAim.h"
#include "Settings.h"

namespace HookRope
{
    namespace
    {
        constexpr int   kSegments = 48;      // 与 scripts\nightreign-skills\hook_rope.ROPE_SEGMENTS 一致
        constexpr float kSegLen = 32.0f;     // hook_rope.ROPE_SEG_LEN
        constexpr float kHidden = 0.001f;    // hook_rope.HIDDEN
        constexpr auto  kRoot = "NWS_RopeRoot";
        constexpr auto  kTip = "NWS_RopeTip";
        constexpr auto  kPred = "NWS_RopeRootPred";

        struct Pose
        {
            RE::NiAVObject* object;
            RE::NiTransform world;
        };

        struct Cache
        {
            RE::NiAVObject*                tip = nullptr;   // 换了钩爪特效实例（新施放）就重新收集
            RE::NiAVObject*                artRoot = nullptr;
            std::array<RE::NiNode*, kSegments> segs{};
            int                            found = 0;
        };

        Cache             g_cache;
        std::vector<Pose> g_poses;          // 本帧算好的世界变换（后一个调用点原样重写）
        std::vector<RE::NiAVObject*> g_bounds;
        std::uint32_t     g_loggedSerial = 0;
        int               g_logStep = 0;

        RE::NiPoint3 Normalize(const RE::NiPoint3& a_v)
        {
            const float n = a_v.Length();
            return n > 1e-6f ? a_v / n : RE::NiPoint3(0.0f, 1.0f, 0.0f);
        }

        // 局部 +Y → a_dir，+Z 尽量朝上（同 hook_rope._frame）；NiMatrix3 列 = 局部轴在世界中的方向
        RE::NiMatrix3 Frame(const RE::NiPoint3& a_dir)
        {
            const auto y = Normalize(a_dir);
            RE::NiPoint3 up(0.0f, 0.0f, 1.0f);
            if (std::abs(y.Dot(up)) > 0.95f) {
                up = { 1.0f, 0.0f, 0.0f };
            }
            const auto x = Normalize(y.Cross(up));
            const auto z = x.Cross(y);
            RE::NiMatrix3 m;
            for (int i = 0; i < 3; ++i) {
                m.entry[i][0] = x[i];
                m.entry[i][1] = y[i];
                m.entry[i][2] = z[i];
            }
            return m;
        }

        RE::NiTransform Compose(const RE::NiTransform& a_parent, const RE::NiTransform& a_local)
        {
            RE::NiTransform out;
            out.rotate = a_parent.rotate * a_local.rotate;
            out.translate = a_parent.translate + a_parent.rotate * (a_local.translate * a_parent.scale);
            out.scale = a_parent.scale * a_local.scale;
            return out;
        }

        // 节点自己 + 直接子对象（绳段形状 / 钩爪头网格）的世界变换
        void Set(RE::NiAVObject* a_object, const RE::NiTransform& a_world)
        {
            g_poses.push_back({ a_object, a_world });
            if (auto* node = a_object->AsNode()) {
                for (auto& child : node->GetChildren()) {
                    if (child) {
                        g_poses.push_back({ child.get(), Compose(a_world, child->local) });
                        g_bounds.push_back(child.get());
                    }
                }
            }
            g_bounds.push_back(a_object);
        }

        void Shift(RE::NiAVObject* a_object, const RE::NiPoint3& a_offset)
        {
            RE::BSVisit::TraverseScenegraphObjects(a_object, [&](RE::NiAVObject* a_obj) {
                auto w = a_obj->world;
                w.translate += a_offset;
                g_poses.push_back({ a_obj, w });
                g_bounds.push_back(a_obj);
                return RE::BSVisit::BSVisitControl::kContinue;
            });
        }

        bool Collect(RE::NiAVObject* a_tip)
        {
            g_cache = {};
            g_cache.tip = a_tip;
            auto* top = a_tip;   // 往上找到特效 NIF 的根（父节点 = 挂点 NPC）
            while (top->parent && std::string_view(top->parent->name.c_str() ? top->parent->name.c_str() : "") != "NPC") {
                top = top->parent;
            }
            g_cache.artRoot = top;
            RE::BSVisit::TraverseScenegraphObjects(top, [&](RE::NiAVObject* a_obj) {
                const std::string_view n = a_obj->name.c_str() ? a_obj->name.c_str() : "";
                if (n.size() == 10 && n.starts_with("NWS_Rope") && std::isdigit(n[8]) && std::isdigit(n[9])) {
                    const int k = (n[8] - '0') * 10 + (n[9] - '0');
                    if (k < kSegments && a_obj->AsNode()) {
                        g_cache.segs[k] = a_obj->AsNode();
                        ++g_cache.found;
                    }
                }
                return RE::BSVisit::BSVisitControl::kContinue;
            });
            return g_cache.found == kSegments;
        }

        void Compute()
        {
            g_poses.clear();
            g_bounds.clear();
            if (!Settings::hookRope) {
                return;
            }
            const float since = HookAim::SinceCast();
            if (since < 0.0f || since > Settings::activeTime) {
                return;
            }
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* root3D = player ? player->Get3D(false) : nullptr;
            if (!root3D) {
                return;
            }
            auto* rootNode = root3D->GetObjectByName(RE::BSFixedString(kRoot));
            auto* tip = root3D->GetObjectByName(RE::BSFixedString(kTip));
            auto* pred = root3D->GetObjectByName(RE::BSFixedString(kPred));
            if (!rootNode || !tip || !pred || !tip->parent) {
                return;
            }
            if (tip != g_cache.tip && !Collect(tip)) {
                return;
            }
            if (g_cache.segs[0]->local.scale < 0.01f) {   // NIF 序列此刻不显示钩索（收在发射器里 / 已交给发射器收纳）
                return;
            }
            const auto S = rootNode->world.translate;
            const auto d = S - pred->world.translate;
            auto E = tip->world.translate;
            // 钩爪头：离预期发射器口越近，越多地整体平移到真实发射器口一侧
            const float nearDist = (E - pred->world.translate).Length();
            const float k = Settings::headBlendRadius > 0.0f ? std::clamp(1.0f - nearDist / Settings::headBlendRadius, 0.0f, 1.0f) : 0.0f;
            if (k > 0.0f) {
                const auto off = d * (k * k * (3.0f - 2.0f * k));
                Shift(tip->parent, off);   // 钩爪头骨节点及其下的网格、NWS_RopeTip
                E += off;
            }
            const auto v = E - S;
            const float L = v.Length();
            const auto dir = Normalize(v);
            const auto rot = Frame(dir);
            const int used = L < 1.0f ? 0 : (std::min)(kSegments, static_cast<int>(std::ceil(L / kSegLen)));
            for (int i = 0; i < kSegments; ++i) {
                RE::NiTransform w;
                w.rotate = rot;
                if (i < used) {
                    if (L <= kSegLen) {
                        w.translate = S + dir * (L * 0.5f);
                        w.scale = L / kSegLen;
                    } else {
                        const float c = kSegLen * 0.5f + (L - kSegLen) * (used > 1 ? static_cast<float>(i) / (used - 1) : 0.5f);
                        w.translate = S + dir * c;
                        w.scale = 1.0f;
                    }
                } else {
                    w.translate = S;
                    w.scale = kHidden;
                }
                Set(g_cache.segs[i], w);
            }
            if (Settings::hookLog) {
                const auto serial = HookAim::Serial();
                if (serial != g_loggedSerial) {
                    g_loggedSerial = serial;
                    g_logStep = 0;
                }
                static constexpr float kMarks[] = { 0.25f, 0.6f, 1.0f, 1.2f };
                if (g_logStep < 4 && since >= kMarks[g_logStep]) {
                    ++g_logStep;
                    logger::info("[钩索 #{}] {:.2f} s：发射器口偏差 {:.1f}（真实 vs 预期），钩爪头平移权重 {:.2f}，绳长 {:.0f}，{} 节",
                        serial, since, d.Length(), k, L, used);
                }
            }
        }

        void Apply()
        {
            for (auto& p : g_poses) {
                p.object->world = p.world;
            }
            for (auto* o : g_bounds) {
                o->UpdateWorldBound();
            }
            if (!g_poses.empty() && g_cache.artRoot) {   // 包围体逐级往上刷新，免得整根绳按旧包围体被裁剪
                for (auto* o = g_cache.artRoot; o; o = o->parent) {
                    o->UpdateWorldBound();
                }
            }
        }

        struct FrameHook
        {
            static void thunk()
            {
                func();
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
                Apply();   // 同一组值再写一次（中间引擎若按局部变换重算了世界变换）
            }
            static inline REL::Relocation<decltype(thunk)> func;
        };

        bool IsCall(std::uintptr_t a_addr) { return *reinterpret_cast<const std::uint8_t*>(a_addr) == 0xE8; }
    }

    void Install()
    {
        // 主循环 Main::Update（SE 35565 / AE 36564）；偏移同 Leash Framework FrameHook（SE 0x748 / 0x56D）
        const REL::Relocation<std::uintptr_t> mainUpdate{ REL::VariantID(35565, 36564, 0x5BAB10) };
        const auto frame = mainUpdate.address() + REL::VariantOffset(0x748, 0xC26, 0x7EE).offset();
        const auto late = mainUpdate.address() + REL::VariantOffset(0x56D, 0x9DC, 0x611).offset();
        if (!IsCall(frame) || !IsCall(late)) {
            logger::error("[钩索] 主循环调用点不是 call 指令（其他插件改过？），钩索贴合不启用");
            return;
        }
        auto& trampoline = SKSE::GetTrampoline();
        FrameHook::func = trampoline.write_call<5>(frame, FrameHook::thunk);
        LateHook::func = trampoline.write_call<5>(late, LateHook::thunk);
        logger::info("[钩索] 已挂接主循环（{:X} / {:X}）", frame - REL::Module::get().base(), late - REL::Module::get().base());
    }
}
