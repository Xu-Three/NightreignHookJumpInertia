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

    // ---- [Hook] 钩爪射击（HookAim.h / HookPuppet.h，3.8.0）----
    inline bool       hookAim = true;          // 施放时按准心模拟抛射物，写 GLOB aimGlobalID（1 命中 / 2 落空或太近）与 tierGlobalID
    inline bool       hookPuppet = true;       // 逐帧驱动木偶钩爪头 / 钩索（NWS_PHead / NWS_PRope00~55）
    inline RE::FormID markerID = 0xB08;        // 钩爪射击动作标记 MGEF
    inline RE::FormID aimGlobalID = 0xB42;     // GLOB NWS_HookAim
    inline RE::FormID tierGlobalID = 0xB46;    // GLOB NWS_HookTier（1~5 缩放档，6 = 原动作）
    inline float mouthRight = 12.0f, mouthAhead = 40.0f, mouthUp = 110.0f;   // 估计的出膛点（相对角色：右 / 前 / 上）
    inline float aimRange = 3000.0f;           // 准心射线长度（从角色附近起算）
    inline float speed = 7000.0f;              // 钩爪飞行速度（单位/s；2.7.0 设计约 7974）
    inline float range = 1400.0f;              // 不受重力的直线距离（= 绳长上限的主体）
    inline float dropGravity = 35000.0f;       // 超过直线距离后的“急速下落”重力（单位/s²）
    inline float dropKeep = 0.3f;              // 下落段水平速度衰减到的比例
    inline float dropDecay = 0.08f;            // 衰减用时（秒）
    inline float maxDropDepth = 600.0f;        // 下落超过这么深还没碰到东西 = 落空（悬崖 / 水面外）
    inline float maxDropTime = 0.3f;
    inline float anchorAhead = 100.0f;         // 自拉停在钩点前多远（前冲 = 水平距离 − 此值）
    inline float minPull = 200.0f;             // 前冲小于此值按落空处理（原地收回）
    inline float fullTravel = 1375.0f;         // 原自拉动作前冲
    inline std::vector<float> tiers{ 300.0f, 500.0f, 700.0f, 900.0f, 1100.0f };   // 档 1~5 的前冲
    inline bool  faceAnchor = true;            // 施放时转身朝钩点（并锁 TDM 转向）
    // 动作时间轴（秒，动作剪辑 0 s 起算）：出膛 / 松钩（开始拽回）/ 交给发射器收纳
    inline float pullLaunch = 0.20f, pullRelease = 1.18f, pullBack = 1.25f;
    inline float missLaunch = 0.20f, missRelease = 0.45f, missBack = 0.80f;
    inline std::string pullStartEvent = "NWS_HookPullStart";   // 自拉剪辑 0 s 注解
    inline std::string missStartEvent = "NWS_HookMissStart";   // 未命中剪辑 0 s 注解
    inline float startFallback = 0.45f;        // 施放后这么久还没收到剪辑开始事件，就按此延迟对齐
    inline bool  hookLog = true;

    void Load();
}
