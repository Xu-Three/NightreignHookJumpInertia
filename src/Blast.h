#pragma once

// 0.2.0 空中袭击桩柱的爆炸冲量（用户：爆炸后的上冲和后撤应该平滑，像钩爪跳滞空派生那样保持惯性，而不是后撤约一秒就垂直落地）。
//   触发（0.2.1）：空中打桩剪辑 0.667 s 的注解事件 NWS_PileBlast（追踪者技艺 3.4.2 起，经 Animation Injector EventRegistry 登记），且人在空中。
//   0.2.0 用 0.70 s 的击发注释 PIE.$NWS_PileFireAir，实测监听一次都没收到（PIE 事件没传到本插件），保留作兜底。
//   之后每个物理步改写速度（世界坐标，方向 = 击发时朝向的正后方）：
//     竖直：τ ∈ [0, riseTime] 按 80 单位的减速上升（同追踪者技艺 air_lift.lift：h = H·(1 − (1 − u)²)），
//           之后按重力 g 自然下落，直到 τ = riseTime + zHold（盖过 ESP 剪辑里 Apply Impulse 最后一个竖直冲量），再交给物理；
//     水平：smoothstep 在 backRamp 内升到 backPeak，之后按时间常数 backDecay 指数衰减——平地着地（τ ≈ 1.23 s）时后撤约 491（同地面普通版），
//           在高处使用时一直带着衰减的后撤惯性直到落地，不会中途垂直下落。
//   结束：落地（不再进入空中状态）、水平速度 < 30、τ > maxTime、或落地事件。
//   没有本补丁时追踪者技艺自身的 Apply Impulse 注释（3.4.0 / 3.4.1）照常工作；有本补丁时两者同时写速度，以本补丁在物理步里的写入为准。
namespace Blast
{
    bool Active();
    void Begin(RE::PlayerCharacter* a_player, std::uint32_t a_serial, float a_lead);   // a_lead：信号比上冲开始晚的秒数
    bool Apply(RE::bhkCharacterController* a_cc);   // 返回 true = 本步已由爆炸冲量接管
    void End(const char* a_why);
}
