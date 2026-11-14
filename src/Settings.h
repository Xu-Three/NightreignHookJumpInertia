#pragma once

// 设置：Data\SKSE\Plugins\NightreignHookJumpInertia.ini（缺省值见 Settings.cpp）
namespace Settings
{
    inline bool        enabled = true;
    inline std::string plugin = "NightreignWylderSkills.esp";
    inline RE::FormID  airMarkID = 0xB3A;   // 追踪者技艺：钩爪跳空中标记 MGEF（起跳段施放、落地段移除）
    inline float       holdTime = 0.25f;    // 出招后完整保持惯性的时间（秒）
    inline float       carryTime = 0.9f;    // 出招后多久完全交给攻击动作自身位移（秒，> holdTime）
    inline float       minSpeed = 300.0f;   // 出招瞬间水平速度低于此值（单位/s）不处理
    inline bool        clampRise = true;    // 保持期间竖直速度不超过出招瞬间的上升速度（防其他插件把人抛高）
    inline bool        debugLog = true;     // 每次出招记录 0.1 / 0.3 / 0.6 s 的水平速度
    // 0.2.0 空中袭击桩柱爆炸冲量（Blast.h）
    inline bool        pileBlast = true;
    inline std::string blastEvent = "NWS_PileBlast";        // 0.2.1：空中打桩剪辑 0.667 s 的注解事件（爆炸上冲开始）
    inline std::string blastPayload = "$NWS_PileFireAir";   // 0.2.0 兜底：0.70 s 击发注释的 payload
    inline float       blastLead = 0.033f;        // 击发注释比爆炸上冲开始（0.667 s）晚多少秒
    inline float       blastRiseHeight = 80.0f;   // 上升高度（单位）
    inline float       blastRiseTime = 0.667f;    // 上升用时（秒）
    inline float       blastZHold = 0.15f;        // 上升结束后继续由本补丁按重力写竖直速度的时间（秒）
    inline float       gravity = 9.81f;           // Havok m/s²
    inline float       blastBackPeak = 790.0f;    // 后撤峰值速度（单位/s）
    inline float       blastBackRamp = 0.3f;      // 升到峰值用时（秒）
    inline float       blastBackDecay = 0.32f;    // 之后衰减到保持速度的时间常数（秒）；平地着地（τ ≈ 1.15 s）时后撤约 491
    inline float       blastBackKeep = 250.0f;    // 0.2.2：衰减后一直保持到落地的后撤速度（单位/s）
    inline float       blastMaxTime = 4.0f;
    inline std::vector<std::string> endEvents{ "JumpLand", "JumpLandDirectional", "attackStop" };

    void Load();
}
