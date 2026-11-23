#pragma once

// 设置：Data\SKSE\Plugins\NightreignWylderSkills.ini（缺省值见下；[General] 共用、[Inertia] 钩爪跳惯性 / 空中打桩、[Hook] 钩爪射击）
// 3.7.0：原独立补丁 NightreignHookJumpInertia 0.2.2 并入追踪者技艺，惯性部分的键名不变（只是换了段名）。
namespace Settings
{
    inline std::string plugin = "NightreignWylderSkills.esp";

    // ---- [Inertia] 钩爪跳滞空攻击保持惯性（Carry.h）----
    inline bool        enabled = true;
    inline RE::FormID  airMarkID = 0xB3A;   // 追踪者技艺：钩爪跳空中标记 MGEF（起跳段施放、落地段移除）
    inline float       holdTime = 0.25f;    // 出招后完整保持惯性的时间（秒）
    inline float       carryTime = 0.9f;    // 出招后多久完全交给攻击动作自身位移（秒，> holdTime）
    inline float       minSpeed = 300.0f;   // 出招瞬间水平速度低于此值（单位/s）不处理
    inline bool        clampRise = true;    // 保持期间竖直速度不超过出招瞬间的上升速度（防其他插件把人抛高）
    inline bool        debugLog = true;     // 每次出招记录 0.1 / 0.3 / 0.6 s 的水平速度
    // 空中袭击桩柱爆炸冲量（Blast.h）
    inline bool        pileBlast = true;
    inline std::string blastEvent = "NWS_PileBlast";
    inline std::string blastPayload = "$NWS_PileFireAir";
    inline float       blastLead = 0.033f;
    inline float       blastRiseHeight = 80.0f;
    inline float       blastRiseTime = 0.667f;
    inline float       blastZHold = 0.15f;
    inline float       gravity = 9.81f;
    inline float       blastBackPeak = 790.0f;
    inline float       blastBackRamp = 0.3f;
    inline float       blastBackDecay = 0.32f;
    inline float       blastBackKeep = 250.0f;
    inline float       blastMaxTime = 4.0f;
    inline std::vector<std::string> endEvents{ "JumpLand", "JumpLandDirectional", "attackStop" };

    // ---- [Hook] 钩爪射击（HookAim.h / HookRope.h）----
    inline bool       hookAim = true;          // 施放时射线判定命中 / 未命中，写 GLOB aimGlobalID（OAR 按它选自拉 / 未命中动作）
    inline bool       hookRope = true;         // 每帧把钩索两端对到真实发射器口 / 钩爪头
    inline RE::FormID markerID = 0xB08;        // 钩爪射击动作标记 MGEF（施放热键时由触发法术施加）
    inline RE::FormID aimGlobalID = 0xB42;     // GLOB NWS_HookAim：0 未判定（没有本插件）/ 1 命中 / 2 未命中
    // 射线：起点 = 角色位置 + 右 / 前 / 上偏移；方向 = 指向设计钩点（角色前方 anchorAhead、右 anchorRight、高 anchorUp），
    //       长度 = 起点到设计钩点距离 × rayOvershoot（下坡时地面略低于设计钩点也能打到）
    inline float originRight = 12.0f, originAhead = 40.0f, originUp = 110.0f;
    inline float anchorRight = 12.5f, anchorAhead = 1475.0f, anchorUp = 9.5f;
    inline float rayOvershoot = 1.25f;
    inline float minHitDistance = 0.0f;        // 命中点水平距离小于此值仍算未命中（0 = 不限）
    inline float activeTime = 3.0f;            // 标记施加后逐帧处理钩索的时长（秒）
    inline float headBlendRadius = 400.0f;     // 钩爪头离发射器口这么近以内时，按距离把它平移到真实发射器口一侧（出膛 / 交接不脱节）
    inline bool  hookLog = true;               // 每次施放记录判定结果与钩索端点偏差

    void Load();
}
