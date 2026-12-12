#pragma once

// 设置：Data\SKSE\Plugins\NightreignWylderSkills.ini（缺省值见下；[General] 共用、[Inertia] 钩爪跳惯性 / 空中打桩、[Hook] 钩爪射击）
// 3.7.0：原独立补丁 NightreignHookJumpInertia 0.2.2 并入追踪者技艺，惯性部分的键名不变（只是换了段名）。
namespace Settings
{
    // 袭击桩柱红温点光源，与钩索开关独立。
    inline bool batchBounds = true;
    inline bool reuseTube = true;
    inline bool fastPile = true;
    inline bool castTiming = false;
    inline bool pileLight = true;
    inline bool pileLog = false;
    inline float pileIntensity = 1.15f;
    inline float pileRadiusScale = 1.0f;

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

    // ---- [Hook] 钩爪射击（HookAim.h / HookPuppet.h）----
    // 3.9.0（用户：恢复 3.6.x 的发射方式——朝角色前方直接发射，飞到最远后下落，角色总是自拉；不要准心、转身、未命中分支）：
    //   插件只负责视觉：按角色朝向模拟钩爪轨迹（直线 → 急速下落，逐段射线，落点 = 碰到的地面 / 物体），逐帧摆木偶钩爪与钩索。
    //   3.8.0 的准心 / 转身（SetHeading 导致连续使用被拉回旧起点，3.8.1 移到主线程后用户实测 bFaceAnchor=0 才好）/ 分档 / 未命中全部撤下。
    inline float      ropeInertia = 1.0f;       // 0 还原 4.14.0，最大 1.5
    inline bool       hookSkin = true;         // 独立连续绳失败时沿用双节池
    inline bool       hookPuppet = true;       // 逐帧驱动木偶钩爪头 / 钩索（NWS_PHead / NWS_PRope00~55）
    inline RE::FormID markerID = 0xB08;        // 钩爪射击动作标记 MGEF
    inline float mouthRight = 12.0f, mouthAhead = 40.0f, mouthUp = 110.0f;   // 估计的出膛点（相对角色：右 / 前 / 上）
    inline float aimAhead = 1475.0f, aimRight = 12.5f, aimUp = 9.5f;          // 镜头不可用时的回退设计钩点（3.6.x 的世界钩点）
    // 4.2.0：镜头准心锚点。从镜头沿前方打射线（从角色胸口附近起算，避免打到镜头与角色之间的东西），
    //   命中点 = 锚点；没命中取最远点。出膛帧用 TDM SetPlayerYaw 转向锚点，插件按锚点拉。
    inline bool  aimCamera = true;
    inline float aimRange = 3000.0f;
    inline bool  aimTurn = true;
    inline float speed = 7000.0f;              // 钩爪飞行速度（单位/s；2.7.0 设计约 7974）
    inline float range = 1100.0f;              // 不受重力的直线距离
    inline float dropGravity = 35000.0f;       // 超过直线距离后的“急速下落”重力（单位/s²）
    inline float dropKeep = 0.3f;              // 下落段水平速度衰减到的比例
    inline float dropDecay = 0.08f;            // 衰减用时（秒）
    inline float maxDropTime = 0.4f;           // 下落最多这么久（没碰到东西就停在空中，照常拽回）
    // 4.4.0：轻量强制下落（恢复 3.9.x「钩爪必须扎到实体」的行为，但不带回 240 Hz 逐段射线）。
    inline bool  forceDrop = true;
    inline float dropStepTime = 0.06f;     // 下落段每个阶梯步长（秒）
    inline int   dropSteps = 6;            // 最多几个阶梯（总射线数 <= 1 + dropSteps）
    inline float dropMaxFall = 600.0f;     // 最大累计下落高度，超出即放弃
    inline float maxAimPitch = 45.0f;      // 准心初始方向最大仰角（度）
    // 4.5.0：TDM 锁定目标与质量分流（1.3.0 规则，环战技前置）。
    inline bool       targetPull = true;
    inline float      targetMassLimit = 2.0f;    // ActorValue 36 Mass <= 2 拉目标，否则自拉
    inline float      targetMaxRange = 1600.0f;  // 锁定目标最大距离
    inline float      targetZOffset = 40.0f;     // 钩点在目标位置上方多少
    inline float      pullStopGap = 120.0f;      // 目标停在玩家身前的水平距离
    inline RE::FormID pullMarkSpell = 0xB51;     // 本插件：拉目标标记 SPEL
    inline RE::FormID dragSpell = 0xB907;        // EldenSkyrim.esp RimImpact_Drag
    // 4.6.0：重目标的钩点处理与拉目标的平滑牵引
    inline bool  heavySnap = false;       // Mass > 阈值时是否仍把钩点取目标身上（0 = 走场景射线，保持 3.9.2 自拉手感）
    inline float dragDuration = 0.30f;    // 拉目标平滑牵引用时（秒；0 = 退回 4.5.x 的单次 SetPosition）
    // 4.7.0 方案 A / 钩爪命中判定（路径 1 只带破防，不带伤害）
    inline RE::FormID lockMarkSpell = 0xB54;       // 本插件：锁定但不拉拽自拉标记 SPEL
    inline RE::FormID breakAttackSpell = 0x00D71;  // EldenSkyrim.esp AttackBlockBroken（Self，施放给玩家）
    inline RE::FormID blockBrokenSpell = 0x00B910; // EldenSkyrim.esp RimImpact_BlockBroken（Touch，施放给目标）
    inline bool  breakOnHit = true;                // 钩爪到达锚点时施放破防（无伤害）
    // 4.8.0 空中施放
    inline RE::FormID airCastSpell = 0xB56;        // 本插件：空中施放标记 SPEL（SKSE 只在物理离地时挂）
    // 4.12.3：派生钩爪跳专用机械特效 SPEL（B70 → ARTO B88/B89，提前时刻序列 JUMP_PULL）
    inline RE::FormID artJumpSpell = 0xB70;
    // 4.12.4：收起机械特效 SPEL（B3E，Dispel with Keywords = kw_art），派生帧先驱散常规 B09/B0A
    inline RE::FormID artOffSpell = 0xB3E;
    inline bool  airDiag = true;                   // 空中诊断日志（离地状态 / 水平速度来源 / 落地时刻）
    // 4.8.1：0 = 空中命中判定走 3D（可扎到下方地面），1 = 回退 4.8.0 的强制水平判定
    inline bool  airFlatAim = false;
    // 4.10.9 A+B：空中多点向下探测（4.10.8 D2 的单点 ForceDrop 保留为兜底）。
    //   4.8.1 排除空中 ForceDrop → 平视跳起时 !hit 早退 → 原地射出收回；4.10.8 只在 800 一处下坠，
    //   实机日志显示「脚下有地、前方是悬崖」仍 MISS，且近距命中把位移压到 163~517。
    //   现沿水平方向多点向下射线，选最远的可扎实体落点，钩索按 3D 轨迹下坠；角色位移仍纯水平。
    inline bool  airDownProbe = true;          // 空中多点向下探测（0 = 回落到 4.10.8 单点 ForceDrop）
    inline float airDropStart = 1100.0f;       // 最大探测 / 下坠起点水平距离
    inline int   airProbeSteps = 4;            // 向下探测点数（d = airDropStart * i / steps）
    inline float airDropMaxFall = 1600.0f;     // 兜底 ForceDrop 的空中最大累计下落（地面仍用 fDropMaxFall=600）
    inline float airDownProbeRange = 2600.0f;  // 向下射线长度，也是自适应上限（6 阶梯理论最大 2646）
    // 动作时间轴（秒，自拉剪辑 0 s 起）：出膛 / 松钩（开始拽回）/ 交给发射器收纳
    // 4.10.0 热修十二：默认值与源码 / 部署两份 ini 的 fPullLaunch 一致（0.20 → 0.12）；
    //   运行时 ini 已覆盖，DLL 不需重编译；改此处只保证无 ini / 新装时行为一致。
    inline float pullLaunch = 0.12f, pullRelease = 1.18f, pullBack = 1.25f;
    inline std::string pullStartEvent = "NWS_HookPullStart";   // 自拉剪辑 0 s 注解
    // 4.9.1：0.45 → 0.8。12-04 实测「施放 → 剪辑开始」18 发 0.363~0.447 s，另 4 发真实事件在 0.47~0.58 s 才到，
    //   却已按 0.45 s 兜底、真实事件被丢弃，此后出膛 / 拉拽 / 转向比动画早约 0.13 s。兜底后真实事件到达仍会重新对齐。
    inline float startFallback = 0.8f;         // 施放后这么久还没收到剪辑开始事件，就按此延迟对齐
    // 4.9.1：起手停止事件改由插件在 B08 施加后的主线程任务里同帧发出（原 NWSHookStart 逐个 SendAnimationEvent，
    //   每次与帧同步约 44 ms、5 个中位 221 ms）。只在地面分支发，空中分支由 B57 NWSHookAirStart 负责。
    inline std::vector<std::string> startStopEvents{ "TKDodgeStop", "attackStop", "IdleStop", "blockStop", "blockHitStop" };
    inline RE::FormID airCastMarkID = 0xB55;   // 空中施放标记 MGEF（地面分支时驱散上一发残留）
    inline RE::FormID cooldown1ID = 0xB58, cooldown2ID = 0xB59;   // 共享冷却与免费追加标记（检测旧令牌）
    inline bool  hookLog = true;
    // 3.9.2 锁朝向（HookFacing.h）：施放时向 TDM 要偏航控制权，自拉剪辑开始后 lockUntil 秒释放
    inline bool  lockFacing = true;
    inline float lockUntil = 2.0f;
    inline float lockMax = 3.0f;
    // Bfco_AttackStartFX / preHitFrame / weaponSwing 是自拉动作自身（冲刺重击）发出的，不是派生攻击信号；
    // 放进解锁 / 结束列表会在 0.23~0.33 s 把拉拽和锁朝向提前结束（4.0.0 实测）。只保留专用事件与受击。
    inline std::vector<std::string> unlockEvents{ "NWS_HookJumpGo", "staggerStart" };
    // 4.0.0 C 方案原型（HookPull.h）：动作根位移清零，插件按钩爪锚点驱动玩家。
    //   bPull=1 时自拉距离 = 钩点水平距离 − fPullStopBefore（不再是固定 1375）；只做水平拉拽。
    inline bool  pullEnabled = true;
    inline float pullStart = 0.45f;          // 剪辑开始后多久开始拉（钩爪出膛 + 命中）
    inline float pullEnd = 1.90f;            // 剪辑开始后多久到达（之后交给动作收招）
    inline float pullSpeedMax = 1800.0f;     // 最大拉拽速度（单位/s）
    inline float pullSpeedNominal = 1000.0f; // 按行程估算拉拽用时的名义速度（单位/s）
    inline float pullMinTime = 0.35f;        // 短距离最少拉多久（秒）
    inline float pullMaxTime = 1.45f;        // 长距离最多拉多久（秒）
    inline float pullStopBefore = 100.0f;    // 停在钩点前多少单位（同源动作“钩点 − 100”）
    inline float pullArrive = 5.0f;          // 距目标小于此值视为到达
    // 4.1.0：钩爪跳水平交接。NWS_HookJumpGo 后不再结束拉拽，而是把水平速度从当前值 smoothstep 到
    //   源跳跃前冲 888.65，保持到起跳段结束（0.45 s），消除注动动作入场 0.1 s 的空档与 7 档速度不匹配。
    inline bool  jumpHandoff = true;
    inline float jumpBlendTime = 0.283f;
    inline float jumpHandoffTime = 0.45f;
    inline float jumpForwardSpeed = 888.65f;
    inline std::vector<std::string> pullEndEvents{ "staggerStart", "attackStop" };
    // 4.11.0：空中钩爪位移途中提前落地时，把拉拽最后一帧的水平速度接成向前衰减的滑行冲量。
    //   只写水平速度、竖直仍交给引擎；覆盖「拉拽结束 → 空中动作收招（根位移全 0）」的空档。
    inline bool  landSlide = true;
    inline float landSlideTime = 0.50f;      // 线性衰减到 0 的用时（秒）
    inline float landSlideMinSpeed = 50.0f;  // 落地时拉拽速度低于此值不接管（单位/s；4.11.2 从 200 下调到钳制下限）
    // 4.11.2：极短行程（朝下扎地）补足最小启动速度，避免收招段完全没有速度可衔接
    inline bool  landSlideFloor = true;
    inline float landSlideFloorSpeed = 250.0f;   // 补足的启动速度（单位/s）
    inline float landSlideFloorTravel = 100.0f;  // 行程小于此值才允许补足（单位）
    // 4.11.4：攻击键与热键在近间隔内争抢 BFCO 跳跃攻击状态时的跨来源互斥
    inline bool  attackGuard = true;
    inline float attackGuardTime = 0.60f;        // 施放前多久内的 BfcoJumpStop 算冲突（秒）
    inline float attackGuardLanding = 0.15f;    // 落地后多久内不仲裁（秒，防地面发误挂 B55）
    inline std::string attackGuardStop = "attackStop";  // 冲突时同帧发的停止事件
    // 4.12.0：空中钩爪接触实体时自动派生钩爪跳（贴原作）。插件在出膛帧按实际 3D 判定命中发
    //   NWS_HookAirJumpGo；起跳段 0 s 的 NWS_HookJumpGo 注解触发 BeginJump 的沿朝向惯性交接。
    inline bool  airJumpDerive = true;
    // 4.12.1：派生钩爪跳时把 Shot::release/back 提前到派生同帧（视觉松钩跟上已提前的收回音）
    inline bool  jumpDeriveRelease = true;
    // 4.12.2：派生钩爪跳的交接方向对齐 g_state.target（钩点前 100），避免钩索斜拖；速度曲线与时长不变
    inline bool  jumpDeriveDirection = true;
    // 4.12.3：派生钩爪跳专用机械序列（NIF 的 mBegin 从施放帧起播；下面两值须与 hook_ids.JUMP_RELEASE/JUMP_BACK 一致）
    inline bool  jumpDeriveArt = true;
    inline float jumpArtRelease = 0.65f, jumpArtBack = 0.70f;

    void Load();
}
