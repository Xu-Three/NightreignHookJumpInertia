# 追踪者技艺 · NightreignWylderSkills

[![构建与离线回归](https://github.com/Xu-Three/NightreignWylderSkills/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/Xu-Three/NightreignWylderSkills/actions/workflows/build.yml)

本仓库维护《上古卷轴 5》追踪者技艺的 SKSE 主插件 **`NightreignWylderSkills.dll`**，支持钩爪射击（Claw Shot）和袭击桩柱（Onslaught Stake）。主插件版本见 [version.txt](version.txt)。

## 使用范围

- 构建面向 Skyrim SE 1.5.97、SKSE64 和匹配的 Address Library。需要配套 Mod 的 ESP、脚本、动作、模型、钩索曲线和配置。单个 DLL 无法独立提供这套技能。
- 动作与判定依赖 OAR、BFCO、Payload Interpreter、Animation Injector、True Directional Movement、Precision 及配套的 EldenSkyrim 数据。DLL 按 [启动检查](src/main.cpp) 记录缺失的框架。
- 旧独立补丁 `NightreignHookJumpInertia.dll` 应保持禁用，避免重复处理惯性。主插件位置为配套 Mod 下的 `SKSE\Plugins\NightreignWylderSkills.dll`。
- [INI 样例](NightreignWylderSkills.ini) 用于查阅配置。保留玩家已有设置，按需合并单项并重启游戏。诊断日志在文档目录的 `My Games\Skyrim Special Edition\SKSE\NightreignWylderSkills.log`。

## 钩爪射击

6.2.0 的地面快捷键在松手时发动。按住约 155 毫秒显示[落点准心](src/HookSight.cpp)。BFCO 地面首发在没有旧攻击时由[快捷键处理](src/HookHotkey.cpp)直接请求动作，确认开播后才结算消耗和冷却。追加、攻击中切招及空中施放沿用各自的入口。

地面自由钩按飞行时间调整自拉。近点从开播约 0.335 秒开始加速，远点逐步过渡到 0.45 秒，且至少等爪头到点后 20 毫秒。红标不产生位移。锁定时只对去程实际碰到的锁定目标执行牵引或自拉，回程只造成伤害。

| 阶段 | 代码及约束 |
| --- | --- |
| 施放 | [HookAim](src/HookAim.cpp) 在动作标记生效时分配序号。[HookCast](src/HookCast.h) 使连发、读档和换招前的迟到任务失效。[HookTarget](src/HookTarget.cpp) 在主线程检查目标、质量、格挡和离地状态。[HookFacing](src/HookFacing.cpp) 按同一发归还偏航控制。 |
| 出膛 | [HookTrajectory](src/HookTrajectory.cpp) 优先取锁定钩点。场景瞄准由 [HookWorld](src/HookWorld.cpp) 从镜头取瞄点，再从发射器查遮挡。[HookAirProbe](src/HookAirProbe.cpp) 从远到近找合格的地面点，未命中再按配置探测下落段。 |
| 接触 | [HookContact](src/HookContact.cpp) 区分爪头去程和回程。锁定时，[HookDrag](src/HookDrag.cpp) 等去程命中本发目标才牵引或启动自拉。目标在牵引途中脱离时停止追拉。 |
| 位移 | [HookPull](src/HookPull.cpp) 负责物理步与控制器交接。[HookMotion](src/HookMotion.h) 只计算水平分量。未命中时保留原有惯性。 |
| 表现 | [HookPuppet](src/HookPuppet.cpp) 用本发轨迹驱动爪头。[HookRope](src/HookRope.cpp) 和 [HookSkin](src/HookSkin.cpp) 处理钩索形变与连续绳。切换模型时重新读取节点。 |

钩爪跳惯性和空中桩柱冲量由 [Carry](src/Carry.cpp) 和 [Blast](src/Blast.cpp) 处理。桩柱取点、动态灯光、招式切换和施放计时分别见 [PileOrigin](src/PileOrigin.cpp)、[PileLight](src/PileLight.cpp)、[CastSwitch](src/CastSwitch.cpp)、[CastTiming](src/CastTiming.cpp)。

## 袭击桩柱的初爆和铺火

请配套使用 6.2.0 的 ESP、动作和配置。当前 ESP 通过 `0x8C5` 直接触发初爆，并保留旧存档所需的记录。只有缺少该记录的旧 ESP 才沿用左手施法路径。

- [PileOrigin](src/PileOrigin.cpp) 校正桩口。[PileImpact](src/PileImpact.cpp) 让物理和火焰共享一次原生范围、遮挡与距离判定。物理只在相应的武器增益判定中读取击发时的主手，火焰按单个敌人的效果实例计算。
- [PilePower](src/PilePower.h) 在击发时读取等级。默认基础为 40 加等级减一，普通和空中两段各占一半，蓄力每段为基础的 75%，地火每秒为基础的 12.5%。可通过 [PileDamage 配置](NightreignWylderSkills.ini) 调整。
- [PileContact](src/PileContact.cpp) 将 Precision 的 0.01 倍近战命中限定在真实桩头上，每发最多一个敌人。范围爆炸不会再创建一圈近战碰撞。
- [PileWorld](src/PileWorld.cpp) 读取场景碰撞。[PileSurface](src/PileSurface.cpp) 选择静态落点和朝向，空中先找脚下地面。[PileFire](src/PileFire.cpp) 管理十秒火场。同一发的多片火焰共享每个敌人的一秒间隔。
- [几何测试](tests/test_surface.cpp) 覆盖地面、墙面、斜坡、台阶、遮挡和空中落点。[数值测试](tests/test_power.cpp) 覆盖等级、配置与不同帧率。动作接触、实际伤害与经验还需配套套件进行游戏内验证。

### 旧配置迁移

- 连续绳用 `bContinuousRope`，绳腹惯性用 `fRopeInertia`。旧键 `bSkinHook` 没有控制当前连续绳。
- 派生跳的机械序列与提前收回由 `bJumpDeriveArt` 一起控制。旧键 `bJumpDeriveRelease` 曾只影响日志，已有文件保留该键也不会改变动作。
- 需要 BFCO 派生接管时，在 `sUnlockEvents` 和 `sPullEndEvents` 两处同时保留 `ADTF_Reapply_attackStart` 与 `ADTF_Reapply_attackPowerStartInPlace`。两处各有其他事件，按样例分别合并。

## 构建与验证

[工作流](.github/workflows/build.yml) 在 `main` 推送或手动触发时运行。使用 Windows x64、MSVC、xmake 和固定提交的 [CommonLibSSE-NG](https://github.com/alandtse/CommonLibVR/tree/8c4025b01fac2bea1bbe73a3a9da7b4fde338343)。可复用经校验的第三方静态库及配套符号，主插件始终从当前源码编译。

1. [配置检查](tests/check.py) 对照版本文件、构建版本、日志版本、INI 与 [Settings](src/Settings.cpp) 的实际读取项。
2. [离线回归](tests/regression.cpp) 编译插件的轨迹、选点、配置、施放与位移代码，以模拟相机、地面和配置输入检查边界条件。[场景测试](tests/test_scene.cpp) 分别用临时生成的弧线和无曲线时的直线复核发射器选择、收绳与模型切换。[接触测试](tests/test_contact.cpp) 重放去程、回程、连发和中断。[惯性测试](tests/test_velocity.cpp) 固定时钟，检查保持、交接、取消和超时。模拟测试不加载游戏，实际动画、物理回执、帧率及手感仍需实机验证。
3. 工作流自动覆盖公开的 [ci-results 分支](https://github.com/Xu-Three/NightreignWylderSkills/tree/ci-results)。`status.txt` 的首项为 `success` 或 `failure`，第二项为完整源码提交号。`build.log` 保留日志末尾至多 60,000 字节。仅成功时包含主 DLL 及可用的 PDB。核对成功状态和目标提交号后再取件。构建成功不代表已正式发布或安装。

公开提交仅包含插件源码、构建与回归检查、配置样例和说明。请勿提交凭据、私人配置、游戏资源、存档、实机日志或录制文件。

## 来源

- [True Directional Movement 接口](src/TrueDirectionalMovementAPI.h) 和 [Precision 接口](src/PrecisionAPI.h) 来自 Ersh，分别保留原接口说明和许可声明。
- 构建模板参考 MaskPlague 的 Attack Animation Fling Fix NG。场景节点和帧回调参考 [Leash Framework](https://github.com/asdasdduck/Skyrim-Leash-Framework) 的做法。
- 早期方案调研包括 Xyn's Simple Rope Arrow、Pull Mastery、Elden Rope。各次试验与回退记录可在提交历史中查询。
