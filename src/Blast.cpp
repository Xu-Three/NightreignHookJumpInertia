#include "Blast.h"
#include "Settings.h"

namespace Blast
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        constexpr float kHavokToUnits = 69.99125f;

        struct State
        {
            std::atomic<bool> active{ false };
            std::mutex        lock;
            float             dirX = 0.0f, dirY = 0.0f;   // 世界坐标的后撤方向（单位向量）
            Clock::time_point start{};                    // τ = 0（爆炸上冲开始 = 击发注释时刻 − blastLead）
            Clock::time_point lastApply{};                // 最近一次在空中 / 起跳状态写速度的时刻（0.2.2：断档 = 已落地）
            int               logged = 0;
            std::uint32_t     serial = 0;
        };
        State g_state;

        float Tau()
        {
            return std::chrono::duration<float>(Clock::now() - g_state.start).count();
        }

        // 竖直速度（单位/s）：上升段 = d/dτ [H·(1 − (1 − u)²)]，之后重力下落
        float RiseSpeed(float a_tau)
        {
            const float T = Settings::blastRiseTime;
            if (a_tau < T) {
                const float u = a_tau / T;
                return Settings::blastRiseHeight * 2.0f * (1.0f - u) / T;
            }
            return -Settings::gravity * kHavokToUnits * (a_tau - T);
        }

        // 水平后撤速度（单位/s）：smoothstep 升到峰值，再指数衰减到 blastBackKeep 并一直保持到落地（0.2.2；0.2.0 衰减到 0）
        float BackSpeed(float a_tau)
        {
            const float r = Settings::blastBackRamp;
            if (a_tau < r) {
                const float u = (std::max)(a_tau, 0.0f) / r;
                return Settings::blastBackPeak * u * u * (3.0f - 2.0f * u);
            }
            const float keep = (std::min)(Settings::blastBackKeep, Settings::blastBackPeak);
            return keep + (Settings::blastBackPeak - keep) * std::exp(-(a_tau - r) / Settings::blastBackDecay);
        }

        void EndLocked(const char* a_why)
        {
            if (g_state.active.exchange(false) && Settings::debugLog) {
                logger::info("#{} 爆炸冲量结束：{}（τ = {:.2f} s）", g_state.serial, a_why, Tau());
            }
        }
    }

    bool Active() { return g_state.active.load(std::memory_order_relaxed); }

    void Begin(RE::PlayerCharacter* a_player, std::uint32_t a_serial, float a_lead)
    {
        auto* cc = a_player ? a_player->GetCharController() : nullptr;
        if (!cc) {
            return;
        }
        // 0.2.2：爆炸前已落地（钩爪跳 / 低处跳起后施放，0.667 s 内就着地）也照样炸飞——0.2.1 这时直接放弃，实测 3 次里 2 次如此。
        //   地面状态下本补丁的物理钩子不运行；追踪者技艺剪辑同一时刻的 Apply Impulse 竖直冲量会把角色送回起跳 / 空中状态，之后由本补丁接管。
        const bool grounded = cc->context.currentState == RE::hkpCharacterStateType::kOnGround;
        const float a = a_player->GetAngleZ();
        std::lock_guard l(g_state.lock);
        g_state.dirX = -std::sin(a);
        g_state.dirY = -std::cos(a);
        g_state.start = Clock::now() - std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(a_lead));
        g_state.logged = 0;
        g_state.lastApply = Clock::now();
        g_state.serial = a_serial;
        g_state.active = true;
        if (Settings::debugLog) {
            logger::info("#{} 空中打桩爆炸：朝向 {:.1f}°，后撤峰值 {:.0f} /s → 保持 {:.0f}，上升 {:.0f}，爆炸时{}", a_serial, a * 57.29578f,
                Settings::blastBackPeak, Settings::blastBackKeep, Settings::blastRiseHeight, grounded ? "已在地面" : "在空中");
        }
    }

    void End(const char* a_why)
    {
        if (!Active()) return;
        std::lock_guard l(g_state.lock);
        EndLocked(a_why);
    }

    bool Apply(RE::bhkCharacterController* a_cc)
    {
        if (!a_cc || !Active()) return false;
        // 在同一个物理步内完成读写，旧冲量的超时不能撤销新冲量。
        std::lock_guard l(g_state.lock);
        if (!g_state.active) return false;
        const float dx = g_state.dirX, dy = g_state.dirY;
        const float tau = Tau();
        const auto now = Clock::now();
        const float gap = std::chrono::duration<float>(now - g_state.lastApply).count();
        g_state.lastApply = now;
        if (tau > Settings::blastMaxTime) {
            EndLocked("超时");
            return false;
        }
        if (tau > 0.3f && gap > 0.12f) {   // 已有一段时间不在空中 / 起跳状态 = 落地了（地面状态不进本钩子）
            EndLocked("落地");
            return false;
        }
        const float back = BackSpeed(tau);
        float o[4];
        _mm_storeu_ps(o, a_cc->outVelocity.quad);
        const float k = back / kHavokToUnits;
        o[0] = dx * k;
        o[1] = dy * k;
        const bool ownZ = tau < Settings::blastRiseTime + Settings::blastZHold;
        if (ownZ) {
            o[2] = RiseSpeed(tau) / kHavokToUnits;
        }
        a_cc->outVelocity.quad = _mm_setr_ps(o[0], o[1], o[2], o[3]);
        static constexpr float kMarks[] = { 0.1f, 0.4f, 0.8f, 1.2f };
        const int logged = g_state.logged;
        if (Settings::debugLog && logged < 4 && tau >= kMarks[logged]) {
            ++g_state.logged;
            logger::info("#{} 爆炸 τ = {:.2f} s：后撤 {:.0f} /s，竖直 {:.0f} /s（{}）", g_state.serial, tau, back,
                o[2] * kHavokToUnits, ownZ ? "本补丁写入" : "物理");
        }
        return true;
    }
}
