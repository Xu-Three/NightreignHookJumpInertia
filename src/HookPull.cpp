// HookPull.cpp：钩爪自拉水平速度驱动（4.0.0）、钩爪跳交接（4.1.0）、空中 / 地面物理钩子（4.8.0）、
//   落地滑行（4.11.0）。按仓库规范说明未拆分：这些状态共用 g_state / g_lock / g_active，
//   跨 TU 拆分要给物理钩子里的每帧读写增加同步与接口，反而提高竞态风险；后续膨胀再拆 HookSlide.*。
#include "HookPull.h"
#include "Carry.h"
#include "HookAttackGuard.h"
#include "Settings.h"

#include <xmmintrin.h>

namespace HookPull
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        // 游戏单位 / Havok 米（同 Carry / Blast 的 69.99125）
        constexpr float kUnitsPerHavok = 69.99125f;
        // 4.11.2：滑行时长随初速缩放（T = fLandSlideTime × clamp(v0/600, 0.25, 1)）
        constexpr float kSlideScaleRef = 600.0f;
        constexpr float kSlideMinScale = 0.25f;
        // SetLinearVelocityImpl 的 vtable 槽（CommonLib 头文件注释与实际一致）
        constexpr std::size_t kSetLinearVelocitySlot = 0x07;

        struct State
        {
            bool                           active = false;
            std::uint32_t                  serial = 0;
            Clock::time_point              start{};        // 自拉剪辑 0 s
            RE::NiPoint3                   target{};
            RE::bhkCharacterController*     controller = nullptr;
            float                          startAt = 0.45f; // 相对剪辑 0 s
            float                          endAt = 1.90f;
            float                          speedMax = 1800.0f;
            float                          arrive = 5.0f;
            Clock::time_point              lastLog{};
            // 4.1.0 钩爪跳交接：NWS_HookJumpGo 后按 jumpFrom → jumpSpeed 过渡，保持 jumpUntil 秒
            bool                           jump = false;
            Clock::time_point              jumpStart{};
            float                          jumpFrom = 0.0f;
            float                          jumpSpeed = 888.65f;
            float                          jumpBlend = 0.283f;
            float                          jumpUntil = 0.45f;
            float                          jumpDirX = 0.0f, jumpDirY = 1.0f;
            // 4.11.0 落地滑行：空中钩爪位移途中落地后，把拉拽最后一帧的水平速度接成衰减冲量，
            //   覆盖「拉拽结束 → 空中动作收招」的空档（动作根位移全 0，否则原地卡住）。
            bool                           slide = false;
            bool                           wasAir = false, landed = false;
            Clock::time_point              slideStart{};
            float                          slideVX = 0.0f, slideVY = 0.0f;  // Havok 单位/s（4.11.1：最近 0.2 s 峰值）
            float                          slideFrom = 0.0f;                // 单位/s，日志用
            Clock::time_point              slidePeakAt{};                    // 峰值采样时刻
            float                          slideTime = 0.50f;               // 4.11.2：本发滑行时长（随初速缩放）
            float                          travel = 0.0f;                   // 4.11.2：本发水平行程，补足冲量的判据
        };

        State              g_state;
        std::mutex         g_lock;
        std::atomic<bool>  g_active{ false };
        // 4.8.0：由空中 / 起跳状态物理模拟钩子维护的「是否离地」标志。
        //   不读 bInJumpState（0.4.1 实测 BfcoJumpStop 会清掉再置位，注入阶段会闪烁），
        //   这个标志每个物理步都由实际状态更新，供 HookAim 判定空中施放。
        std::atomic<bool>  g_airborne{ false };
        std::atomic<bool>  g_airDiagLogged{ false };   // 每次拉拽只打一条空中速度来源日志
        // 4.11.1：自本发施放以来是否落地过（不要求拉拽已 active，覆盖「落地早于出膛 / Begin」）
        std::atomic<bool>  g_castLanded{ false };

        using SetLinearVelocityFn = void (*)(RE::bhkCharacterController*, const RE::hkVector4&);
        using SimulateFn = void (*)(RE::bhkCharacterState*, RE::bhkCharacterController*);
        SetLinearVelocityFn g_origProxy = nullptr;
        SetLinearVelocityFn g_origRigid = nullptr;
        SimulateFn          g_origGround = nullptr;
        SimulateFn          g_origInAir = nullptr;
        SimulateFn          g_origJumping = nullptr;

        float Seconds(Clock::time_point a_from)
        {
            return std::chrono::duration<float>(Clock::now() - a_from).count();
        }

        void EndLocked(const char* a_why)
        {
            if (!g_state.active) {
                return;
            }
            const auto serial = g_state.serial;
            const auto elapsed = Seconds(g_state.start);
            // 4.11.0/4.11.1：只接管「空中施放 + 落地过」这一发；4.11.2 加时长缩放与极短行程补足。
            const float last = std::sqrt(g_state.slideVX * g_state.slideVX + g_state.slideVY * g_state.slideVY) * kUnitsPerHavok;
            const bool  okCast = Settings::landSlide && g_state.wasAir && g_state.landed && !g_state.slide && !g_state.jump;
            float vx = g_state.slideVX, vy = g_state.slideVY;   // Havok 单位/s
            float v0 = last;                                     // 单位/s
            bool  floored = false;
            // 4.11.2：朝下扎地 / 极短行程时几乎没有速度可衔接，补一个最小启动速度；
            //   方向优先取拉拽末速度，零矢量时用拉拽目标方向、再兜底玩家朝向；只写水平速度。
            if (okCast && Settings::landSlideFloor && v0 < Settings::landSlideFloorSpeed &&
                g_state.travel < Settings::landSlideFloorTravel) {
                RE::NiPoint3 dir{ vx, vy, 0.0f };
                const float n = dir.Length();
                if (n > 1e-6f) {
                    dir = dir / n;
                } else {
                    auto* player = RE::PlayerCharacter::GetSingleton();
                    const auto pos = player ? player->GetPosition() : RE::NiPoint3{};
                    RE::NiPoint3 d{ g_state.target.x - pos.x, g_state.target.y - pos.y, 0.0f };
                    const float dn = d.Length();
                    if (dn > 1e-6f) {
                        dir = d / dn;
                    } else if (player) {
                        const float yaw = player->GetAngleZ();
                        dir = { std::sin(yaw), std::cos(yaw), 0.0f };
                    } else {
                        dir = { 0.0f, 1.0f, 0.0f };
                    }
                }
                vx = dir.x * Settings::landSlideFloorSpeed / kUnitsPerHavok;
                vy = dir.y * Settings::landSlideFloorSpeed / kUnitsPerHavok;
                v0 = Settings::landSlideFloorSpeed;
                floored = true;
            }
            if (okCast && v0 >= Settings::landSlideMinSpeed) {
                // 4.11.2：低速发短促滑行，避免把 0.5 s 的强制速度写入变成操作发黏
                g_state.slideTime = Settings::landSlideTime * std::clamp(v0 / kSlideScaleRef, kSlideMinScale, 1.0f);
                g_state.slideVX = vx;
                g_state.slideVY = vy;
                g_state.slide = true;
                g_state.slideStart = Clock::now();
                g_state.slideFrom = v0;
                g_state.lastLog = g_state.slideStart;
                if (Settings::hookLog) {
                    logger::info("[拉拽 #{}] 落地滑行：从 {:.0f} 单位/s 线性衰减（{:.2f} s）{}，衔接 {}",
                        serial, v0, g_state.slideTime, floored ? "（补足）" : "", a_why);
                }
                return;   // 保持 g_active=true，由 Apply 的 slide 分支继续写水平速度
            }
            g_state.active = false;
            g_active.store(false, std::memory_order_relaxed);
            if (Settings::hookLog) {
                logger::info("[拉拽 #{}] 结束：{}（剪辑开始后 {:.2f} s）", serial, a_why, elapsed);
            }
        }
    }

    void Begin(RE::PlayerCharacter* a_player, const HookAim::Shot& a_shot, bool a_castAirborne)
    {
        if (!Settings::pullEnabled || !a_player || !a_shot.serial) {
            return;
        }
        // 4.8.0 定稿：钩爪没命中场景或目标时不位移（地面同样生效）。
        //   人仍按原有跳跃 / 重力惯性运动，只是不被钩爪拉，不是定格。
        if (!a_shot.hit) {
            if (Settings::hookLog) {
                logger::info("[拉拽 #{}] 未命中（停在空中）：不位移，保留原物理惯性", a_shot.serial);
            }
            return;
        }
        auto* cc = a_player->GetCharController();
        if (!cc) {
            return;
        }
        g_airDiagLogged.store(false, std::memory_order_relaxed);

        const auto pos = a_player->GetPosition();
        const auto anchor = a_shot.anchor;
        float dx = anchor.x - pos.x;
        float dy = anchor.y - pos.y;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len < 1.0f) {
            if (Settings::hookLog) {
                logger::info("[拉拽 #{}] 钩点水平距离 {:.0f}，不拉", a_shot.serial, len);
            }
            return;
        }
        const float ux = dx / len, uy = dy / len;
        // 4.8.1：钩点水平距离小于停距时（空中朝下看、钩点几乎在脚下），原本「钩点 − 100」
        //   会把目标算到角色身后、把人反向拉走。这里把停距缩到水平距离的一半，
        //   保证始终是朝钩点方向的小幅水平位移，不会倒退。
        const float stop = (std::min)(Settings::pullStopBefore, len * 0.5f);
        RE::NiPoint3 target{ anchor.x - ux * stop, anchor.y - uy * stop, pos.z };
        const float tx = target.x - pos.x, ty = target.y - pos.y;
        const float travel = std::sqrt(tx * tx + ty * ty);
        // 钩爪飞到锚点后再开始拉（近处墙 0.45 s，远处地面约 0.6 s），不早于 fPullStart；
        // 未命中 / 飞得太久时按 0.90 s 封顶，避免钩爪还在飞、人已经该被拉走
        const float hitAt = a_shot.hit ? a_shot.launch + a_shot.tEnd + 0.02f : Settings::pullStart;
        const float startAt = (std::max)(Settings::pullStart, (std::min)(hitAt, 0.90f));
        // 用时按行程估算（短距离快拉、长距离不超过动作的前冲段），再由 fPullEnd 封顶
        const float travelTime = std::clamp(travel / Settings::pullSpeedNominal, Settings::pullMinTime, Settings::pullMaxTime);
        const float endAt = (std::max)(startAt + 0.1f, (std::min)(Settings::pullEnd, startAt + travelTime));

        {
            std::lock_guard l(g_lock);
            if (g_state.active && g_state.serial == a_shot.serial) {
                return;
            }
            g_state = State{};
            g_state.active = true;
            g_state.serial = a_shot.serial;
            // 4.11.1：施放瞬间（ResolveTarget）的 airborne，不在出膛帧才采 IsInAir()；
            //   landed 同时读「自本发施放以来落地过」全局标志，覆盖落地早于 Begin 的情形。
            g_state.wasAir = a_castAirborne;
            g_state.landed = g_castLanded.load(std::memory_order_relaxed);
            g_state.start = a_shot.start;
            g_state.target = target;
            g_state.controller = cc;
            g_state.startAt = startAt;
            g_state.endAt = endAt;
            g_state.speedMax = Settings::pullSpeedMax;
            g_state.arrive = Settings::pullArrive;
            g_state.travel = travel;   // 4.11.2：补足冲量只用于极短行程（朝下扎地）
            g_state.lastLog = Clock::now();
        }
        g_active.store(true, std::memory_order_relaxed);
        Carry::Cancel("钩爪拉拽接管");   // 4.9.1：拉拽期间水平速度只由 HookPull 写
        if (Settings::hookLog) {
            logger::info("[拉拽 #{}] 开始：钩点 ({:.0f}, {:.0f}, {:.0f})，{}；目标 ({:.0f}, {:.0f}, {:.0f})，水平行程 {:.0f}，"
                         "剪辑 {:.2f}~{:.2f} s，最大 {:.0f} 单位/s",
                a_shot.serial, anchor.x, anchor.y, anchor.z, a_shot.hit ? "命中" : "未命中（空中钩点）",
                target.x, target.y, target.z, travel, startAt, endAt, Settings::pullSpeedMax);
        }
    }

    void End(const char* a_why)
    {
        std::lock_guard l(g_lock);
        EndLocked(a_why);
    }

    namespace
    {
        bool Jumping()
        {
            std::lock_guard l(g_lock);
            return g_state.active && g_state.jump;
        }

        // 4.11.0：滑行期间忽略动作自身的 attackStop，避免刚接管就被收招事件清掉
        bool Sliding()
        {
            std::lock_guard l(g_lock);
            return g_state.active && g_state.slide;
        }

        // 4.1.0：NWS_HookJumpGo 时进入钩爪跳水平交接。即使自拉已提前到达目标（active=false），
        // 也从当前控制器水平速度开始过渡，保证钩爪跳始终有前冲。
        bool BeginJump()
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* cc = player ? player->GetCharController() : nullptr;
            if (!player || !cc) {
                return false;
            }
            RE::hkVector4 v;
            cc->GetLinearVelocityImpl(v);
            const float hx = v.quad.m128_f32[0], hy = v.quad.m128_f32[1];
            const float from = std::sqrt(hx * hx + hy * hy) * kUnitsPerHavok;
            const float yaw = player->GetAngleZ();
            const auto now = Clock::now();
            std::uint32_t serial = 0;
            bool dirFromTarget = false;
            float dirDevDeg = 0.0f;
            {
                std::lock_guard l(g_lock);
                // 4.12.2：记录交接前的拉拽状态（下面会把 active 置 true / State{} 会清 target）
                const bool hadPull = g_state.active;
                const RE::NiPoint3 pullTarget = g_state.target;
                if (!g_state.active) {
                    serial = HookAim::CurrentSerial();
                    g_state = State{};
                    g_state.serial = serial;
                    g_state.start = now;
                } else {
                    serial = g_state.serial;
                }
                g_state.controller = cc;
                g_state.active = true;
                g_state.slide = false;   // 4.11.0：钩爪跳交接优先于落地滑行
                g_state.jump = true;
                g_state.jumpStart = now;
                g_state.jumpFrom = from;
                g_state.jumpSpeed = Settings::jumpForwardSpeed;
                g_state.jumpBlend = Settings::jumpBlendTime;
                g_state.jumpUntil = Settings::jumpHandoffTime;
                // 4.12.2：空中钩爪命中派生钩爪跳时，交接方向对齐钩点前 100 的目标点，
                //   避免角色沿 GO 时刻 yaw 冲、钩索却指向 3D 判定钩点的斜拖；速度曲线与 0.45 s 时长不变。
                float dx = std::sin(yaw), dy = std::cos(yaw);
                if (Settings::jumpDeriveDirection && hadPull && g_state.wasAir) {
                    const auto p = player->GetPosition();
                    const float tx = pullTarget.x - p.x, ty = pullTarget.y - p.y;
                    const float n = std::sqrt(tx * tx + ty * ty);
                    if (n > 1e-3f) {
                        dx = tx / n;
                        dy = ty / n;
                        dirFromTarget = true;
                    }
                }
                g_state.jumpDirX = dx;
                g_state.jumpDirY = dy;
                const float dot = dx * std::sin(yaw) + dy * std::cos(yaw);
                dirDevDeg = std::acos(std::clamp(dot, -1.0f, 1.0f)) * 57.29578f;
                g_state.lastLog = now;
            }
            g_active.store(true, std::memory_order_relaxed);
            Carry::Cancel("钩爪跳交接接管");   // 4.9.1
            if (Settings::hookLog) {
                logger::info("[拉拽 #{}] 钩爪跳交接：{:.0f} → {:.0f} 单位/s（{:.3f} s），保持到 {:.2f} s，方向 {}（与朝向差 {:.1f}°）",
                    serial, from, Settings::jumpForwardSpeed, Settings::jumpBlendTime, Settings::jumpHandoffTime,
                    dirFromTarget ? "钩点" : "玩家朝向", dirDevDeg);
            }
            return true;
        }
    }

    void Apply(RE::bhkCharacterController* a_cc, RE::hkVector4& a_io)
    {
        if (!g_active.load(std::memory_order_relaxed)) {
            return;
        }

        std::uint32_t serial = 0;
        Clock::time_point start{};
        RE::NiPoint3 target{};
        float startAt = 0.0f, endAt = 0.0f, speedMax = 0.0f, arrive = 0.0f;
        Clock::time_point lastLog{};
        bool jump = false;
        Clock::time_point jumpStart{};
        float jumpFrom = 0.0f, jumpSpeed = 0.0f, jumpBlend = 0.0f, jumpUntil = 0.0f;
        float jumpDirX = 0.0f, jumpDirY = 0.0f;
        bool slide = false;
        Clock::time_point slideStart{};
        float slideVX = 0.0f, slideVY = 0.0f, slideFrom = 0.0f, slideTime = 0.50f;
        {
            std::lock_guard l(g_lock);
            if (!g_state.active || g_state.controller != a_cc) {
                return;
            }
            serial = g_state.serial;
            start = g_state.start;
            target = g_state.target;
            startAt = g_state.startAt;
            endAt = g_state.endAt;
            speedMax = g_state.speedMax;
            arrive = g_state.arrive;
            lastLog = g_state.lastLog;
            jump = g_state.jump;
            jumpStart = g_state.jumpStart;
            jumpFrom = g_state.jumpFrom;
            jumpSpeed = g_state.jumpSpeed;
            jumpBlend = g_state.jumpBlend;
            jumpUntil = g_state.jumpUntil;
            jumpDirX = g_state.jumpDirX;
            jumpDirY = g_state.jumpDirY;
            slide = g_state.slide;
            slideStart = g_state.slideStart;
            slideVX = g_state.slideVX;
            slideVY = g_state.slideVY;
            slideFrom = g_state.slideFrom;
            slideTime = g_state.slideTime;
        }

        const auto now = Clock::now();
        float* q = a_io.quad.m128_f32;

        if (jump) {
            const float jt = std::chrono::duration<float>(now - jumpStart).count();
            if (jt >= jumpUntil) {
                End("钩爪跳交接完成");
                return;
            }
            const float u = std::clamp(jt / jumpBlend, 0.0f, 1.0f);
            const float speed = jumpFrom + (jumpSpeed - jumpFrom) * u * u * (3.0f - 2.0f * u);
            q[0] = jumpDirX * speed / kUnitsPerHavok;
            q[1] = jumpDirY * speed / kUnitsPerHavok;
            if (Settings::hookLog && std::chrono::duration<float>(now - lastLog).count() >= 0.2f) {
                {
                    std::lock_guard l(g_lock);
                    if (g_state.active && g_state.serial == serial) {
                        g_state.lastLog = now;
                    }
                }
                logger::info("[拉拽 #{}] 钩爪跳交接 {:.2f} s：水平 {:.0f} 单位/s（引擎竖直 {:.0f}）", serial, jt, speed,
                    q[2] * kUnitsPerHavok);
            }
            return;
        }

        // 4.11.0 落地滑行：从拉拽最后一帧速度线性衰减到 0，只写水平速度（竖直仍交给引擎）。
        if (slide) {
            const float st = std::chrono::duration<float>(now - slideStart).count();
            if (st >= slideTime) {   // 4.11.2：本发时长随初速缩放，低速发短促滑行
                End("落地滑行结束");
                return;
            }
            const float k = 1.0f - st / (std::max)(slideTime, 0.01f);
            q[0] = slideVX * k;
            q[1] = slideVY * k;
            if (Settings::hookLog && std::chrono::duration<float>(now - lastLog).count() >= 0.2f) {
                {
                    std::lock_guard l(g_lock);
                    if (g_state.active && g_state.serial == serial) {
                        g_state.lastLog = now;
                    }
                }
                logger::info("[拉拽 #{}] 落地滑行 {:.2f} s：水平 {:.0f} 单位/s（引擎竖直 {:.0f}）", serial, st,
                    slideFrom * k, q[2] * kUnitsPerHavok);
            }
            return;
        }

        const float t = std::chrono::duration<float>(now - start).count();
        if (t >= endAt) {
            End("到达时间");
            return;
        }

        if (t < startAt) {   // 钩爪还在飞 / 未命中判定前：清掉动作根位移残留（动作 HKX 已清零，双保险）
            q[0] = 0.0f;
            q[1] = 0.0f;
            return;
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            End("玩家不存在");
            return;
        }
        const auto pos = player->GetPosition();
        const float dx = target.x - pos.x;
        const float dy = target.y - pos.y;
        const float dist = std::sqrt(dx * dx + dy * dy);
        if (dist <= arrive) {
            End("到达目标");
            return;
        }

        const float remaining = (std::max)(endAt - t, 0.02f);
        const float speed = (std::min)(speedMax, dist / remaining);
        if (speed < 1.0f) {
            End("速度过低");
            return;
        }
        const float ux = dx / dist, uy = dy / dist;
        q[0] = ux * speed / kUnitsPerHavok;
        q[1] = uy * speed / kUnitsPerHavok;
        // 4.11.1：缓存最近 0.2 s 内的峰值水平速度，避免接近目标时临门减速让滑行「滑不动」
        {
            std::lock_guard l(g_lock);
            if (g_state.active && g_state.serial == serial && !g_state.slide) {
                const float vx = q[0], vy = q[1];
                const float sp2 = vx * vx + vy * vy;
                const float pk2 = g_state.slideVX * g_state.slideVX + g_state.slideVY * g_state.slideVY;
                if (sp2 >= pk2 || std::chrono::duration<float>(now - g_state.slidePeakAt).count() >= 0.2f) {
                    g_state.slideVX = vx;
                    g_state.slideVY = vy;
                    g_state.slidePeakAt = now;
                }
            }
        }

        if (Settings::hookLog && std::chrono::duration<float>(now - lastLog).count() >= 0.25f) {
            std::lock_guard l(g_lock);
            if (g_state.active && g_state.serial == serial) {
                g_state.lastLog = now;
            }
            logger::info("[拉拽 #{}] {:.2f} s：距目标 {:.0f}，写入 {:.0f} 单位/s（引擎竖直 {:.0f}）", serial, t, dist, speed,
                q[2] * kUnitsPerHavok);
        }
    }

    namespace
    {
        class GraphSink : public RE::BSTEventSink<RE::BSAnimationGraphEvent>
        {
        public:
            static GraphSink* Get()
            {
                static GraphSink s;
                return &s;
            }

            RE::BSEventNotifyControl ProcessEvent(const RE::BSAnimationGraphEvent* a_event,
                RE::BSTEventSource<RE::BSAnimationGraphEvent>*) override
            {
                if (!a_event || !a_event->tag.c_str()) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                auto* player = RE::PlayerCharacter::GetSingleton();
                if (!player || a_event->holder != player) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                const std::string_view tag = a_event->tag.c_str();
                if (tag == "NWS_HookJumpGo"sv) {   // 4.1.0：进入钩爪跳水平交接，不结束拉拽
                    if (Settings::jumpHandoff && Settings::pullEnabled) {
                        if (!BeginJump()) {
                            End("钩爪跳交接失败");
                        }
                    } else {
                        End("NWS_HookJumpGo");
                    }
                    return RE::BSEventNotifyControl::kContinue;
                }
                if (!g_active.load(std::memory_order_relaxed)) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                if (tag == "NWS_HookPullStart"sv) {
                    return RE::BSEventNotifyControl::kContinue;   // 剪辑开始
                }
                // 钩爪跳剪辑自身在 0.10 s 会发 attackStop；交接期间忽略它，由 fJumpHandoffTime 结束
                if (Jumping() && tag == "attackStop"sv) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                // 4.11.0：滑行期间同样忽略动作自身的 attackStop，由 fLandSlideTime 自然结束
                if (Sliding() && tag == "attackStop"sv) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                for (const auto& e : Settings::pullEndEvents) {
                    if (tag == e) {
                        End(e.c_str());
                        break;
                    }
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };

        void ProxyHook(RE::bhkCharacterController* a_this, const RE::hkVector4& a_vel)
        {
            RE::hkVector4 v;
            v.quad = a_vel.quad;
            Apply(a_this, v);
            g_origProxy(a_this, v);
        }

        void RigidHook(RE::bhkCharacterController* a_this, const RE::hkVector4& a_vel)
        {
            RE::hkVector4 v;
            v.quad = a_vel.quad;
            Apply(a_this, v);
            g_origRigid(a_this, v);
        }

        // 4.8.0：空中 / 起跳状态的物理模拟钩子。
        //   Carry::Install() 先挂了同一个槽 8，write_vfunc 返回的是它的 thunk，链式调用保留钩爪跳惯性 / 打桩冲量；
        //   本钩子只更新「是否离地」标志并做水平速度兜底，不动竖直速度（重力照常）。
        void AirHookCommon(RE::bhkCharacterController* a_cc, const char* a_state)
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player || player->GetCharController() != a_cc) {
                return;
            }
            const bool wasAir = g_airborne.exchange(true, std::memory_order_relaxed);
            if (!wasAir && Settings::airDiag && Settings::hookLog) {
                logger::info("[空中] 进入{}状态（物理步），钩爪自拉只写水平速度", a_state);
            }
            if (!g_active.load(std::memory_order_relaxed)) {
                return;
            }
            RE::hkVector4 v;
            v.quad = a_cc->outVelocity.quad;
            Apply(a_cc, v);
            a_cc->outVelocity.quad = v.quad;
            if (Settings::airDiag && Settings::hookLog &&
                !g_airDiagLogged.exchange(true, std::memory_order_relaxed)) {
                logger::info("[空中] {}状态水平速度由 HookPull 写入（Carry 惯性 / 引擎竖直保留）", a_state);
            }
        }

        void InAirHook(RE::bhkCharacterState* a_this, RE::bhkCharacterController* a_cc)
        {
            g_origInAir(a_this, a_cc);
            AirHookCommon(a_cc, "空中");
        }

        void JumpingHook(RE::bhkCharacterState* a_this, RE::bhkCharacterController* a_cc)
        {
            g_origJumping(a_this, a_cc);
            AirHookCommon(a_cc, "起跳");
        }

        // 兜底：地面状态算完本步速度后再写一次（同 Carry 挂空中 / 起跳状态的位置）。
        // 若 SetLinearVelocityImpl 被别的系统随后覆盖，这一写能保证本步仍按拉拽速度移动。
        void GroundHook(RE::bhkCharacterState* a_this, RE::bhkCharacterController* a_cc)
        {
            g_origGround(a_this, a_cc);
            auto* player = RE::PlayerCharacter::GetSingleton();
            bool landed = false;
            if (player && player->GetCharController() == a_cc) {
                landed = g_airborne.exchange(false, std::memory_order_relaxed);
                if (landed && Settings::airDiag && Settings::hookLog) {
                    logger::info("[空中] 落地：回到地面状态（离地标志清除）");
                }
            }
            if (landed) {
                // 4.11.1：不要求 g_state.active —— 落地早于出膛 / Begin 时也要记下
                g_castLanded.store(true, std::memory_order_relaxed);
                HookAttackGuard::OnLanding();   // 4.11.4：保护「落地立刻再射」不被攻击守卫仲裁
                std::lock_guard l(g_lock);
                if (g_state.active && !g_state.jump) {
                    g_state.landed = true;   // 拉拽活跃期间落地（4.11.0 原有路径）
                }
            }
            if (!g_active.load(std::memory_order_relaxed)) {
                return;
            }
            if (!player || player->GetCharController() != a_cc) {
                return;
            }
            RE::hkVector4 v;
            v.quad = a_cc->outVelocity.quad;
            Apply(a_cc, v);
            a_cc->outVelocity.quad = v.quad;
        }
    }

    void Install()
    {
        if (!Settings::pullEnabled) {
            logger::info("[拉拽] 未启用（[Hook] bPull=0）");
            return;
        }
        // 同 Knockback-SKSE：bhkCharProxyController 的 bhkCharacterController 是第二个 vtable；
        // bhkCharRigidBodyController（玩家）的 bhkCharacterController 是第一个。
        REL::Relocation<std::uintptr_t> proxyVtbl{ RE::VTABLE_bhkCharProxyController[1] };
        REL::Relocation<std::uintptr_t> rigidVtbl{ RE::VTABLE_bhkCharRigidBodyController[0] };
        g_origProxy = reinterpret_cast<SetLinearVelocityFn>(proxyVtbl.write_vfunc(kSetLinearVelocitySlot, ProxyHook));
        g_origRigid = reinterpret_cast<SetLinearVelocityFn>(rigidVtbl.write_vfunc(kSetLinearVelocitySlot, RigidHook));
        REL::Relocation<std::uintptr_t> groundVtbl{ RE::VTABLE_bhkCharacterStateOnGround[0] };
        g_origGround = reinterpret_cast<SimulateFn>(groundVtbl.write_vfunc(0x8, GroundHook));
        // 4.8.0：空中 / 起跳状态也挂槽 8（链式调用 Carry 的 thunk，保留惯性逻辑）
        REL::Relocation<std::uintptr_t> inAirVtbl{ RE::VTABLE_bhkCharacterStateInAir[0] };
        g_origInAir = reinterpret_cast<SimulateFn>(inAirVtbl.write_vfunc(0x8, InAirHook));
        REL::Relocation<std::uintptr_t> jumpingVtbl{ RE::VTABLE_bhkCharacterStateJumping[0] };
        g_origJumping = reinterpret_cast<SimulateFn>(jumpingVtbl.write_vfunc(0x8, JumpingHook));
        logger::info("[拉拽] 已挂接 SetLinearVelocityImpl（槽 {:X}）与地面 / 空中 / 起跳状态物理模拟（槽 8）", kSetLinearVelocitySlot);
    }

    bool IsInAir()
    {
        return g_airborne.load(std::memory_order_relaxed);
    }

    void OnCast()
    {
        g_castLanded.store(false, std::memory_order_relaxed);
    }

    void OnGameLoaded()
    {
        End("读档");
        g_castLanded.store(false, std::memory_order_relaxed);
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            player->AddAnimationGraphEventSink(GraphSink::Get());
        }
    }
}
