# 追踪者技艺 SKSE 插件（NightreignWylderSkills.dll）

追踪者技艺（`NightreignWylderSkills`）自带的 SKSE 插件，3.7.0 起随本 Mod 一起发布（不随环战技更新）。
原独立补丁“追踪者钩爪跳惯性补丁”（`NightreignHookJumpInertia` 0.2.2）并入本插件，旧补丁需在 MO2 中禁用 / 删除
（同时加载时本插件会在日志里警告）。

- 主 DLL 的版本取自当前提交的 [`xmake.lua`](xmake.lua) 中的 `set_version`。套件和其他插件可以独立升版。
- 插件安装目标为配套 Mod 的 `SKSE\Plugins\NightreignWylderSkills.dll`。保留已有的用户 INI，PDB 供调试使用。
- 前置：SKSE64、Address Library（SE 1.5.97）。日志：`文档\My Games\Skyrim Special Edition\SKSE\NightreignWylderSkills.log`。
- 模块：
  | 模块 | 作用 |
  | --- | --- |
  | `HookAim`（3.7.0~4.6.0） | 钩爪轨迹：动作标记 MGEF B08 施加时只记施放时间；4.2.0 起从镜头前方打 `fAimRange`（默认 3000）射线取瞄点（镜头不可用回退固定前方），再从真实发射器口到瞄点打 **1 次** 射线取锚点（`bhkWorld::PickObject`，玩家碰撞组 + LOS 层）；钩爪视觉按“发射器 → 锚点”两点直线飞。**不再跑 240 Hz 逐段射线**（3.8.0 的卡顿来源），整个瞄准只花 2 次射线，且发生在动作起播之后，不阻塞热键 → 出动作。4.5.0 加 TDM 锁定目标 / Mass 分流；**4.6.0**：出膛回调改由 `HookAim::Tick()` 在主循环按剪辑时间轴独立触发（不再依赖 `HookPuppet` 是否收集到 ARTO 木偶），目标状态按施放序号缓存；`OnTargetHit` 改为 `fDragDuration` 秒的逐帧平滑牵引，钩索锚点每帧跟随目标 |
  | `HookPuppet`（3.8.0，取代 3.7.0 `HookRope`；4.2.1/4.2.2 加源蒙皮） | 主循环两个调用点（SE 35565 + 0x748 / + 0x56D，同 Leash Framework 的 FrameHook）。3.8.0 木偶：逐帧摆放钩爪 NIF 里无控制器的 `NWS_PHead` / `NWS_PRope00~55`，从 `NWS_LaunchPt` 出膛、沿轨迹飞、松钩后拽到 `NWS_HandoverPt`。4.2.1 Phase 0：`bSkinHook=1` 时收集源蒙皮 `Body / Born00~73 / BoneEnd`，出膛到松钩把骨链摆成发射器口到钩爪头的直线；4.2.2 改为从源骨架根 `MechanicalSpace_02` 收集（外层 `NWS_HookMount` 仅诊断），并输出 `场景收集` / `源蒙皮驱动开始` 日志；找不到源骨自动退回木偶 |
  | `HookFacing`（3.9.2 / 4.2.0） | 钩爪射击锁朝向：施放时用 TDM 模组接口 `IVTDM2::RequestYawControl` 拿偏航控制权（TDM 期间不按输入转身），自拉剪辑开始后 2.0 s / 钩爪跳 / 受击 / 3 s 兜底释放；`TDM_LockRotation` 图变量实测锁不住。4.2.0 起 `FaceYaw` 在出膛帧用 `SetPlayerYaw` 把角色转向镜头锚点（不用 `Actor::SetHeading`） |
  | `HookPull`（4.0.0 / 4.1.0） | C 方案原型：自拉动作根位移清零，插件挂 `bhkCharProxyController` / `bhkCharRigidBodyController` 的 `SetLinearVelocityImpl`（槽 0x07），并在地面状态 `SimulateStatePhysics`（槽 8）后补写一次；在钩爪命中后 ~ 剪辑 1.90 s 内按实际命中点闭环驱动玩家水平速度（目标 = 钩点 − 100）。4.1.0 起 `NWS_HookJumpGo` 进入 `JumpHandoff`：当前水平速度 0.283 s smoothstep 到 888.65，保持到起跳段结束（0.45 s），解决起跳入场 0.1 s 停顿与 7 档速度不匹配；只水平拉，坡地 / 高台后续再做 |
  | `Carry` / `Blast` | 原补丁 0.2.2：钩爪跳滞空攻击保持惯性、空中袭击桩柱爆炸冲量（下文） |
- 参考（N 网调研 2026-11-24）：Leash Framework（N 网 187303，源码 github.com/asdasdduck/Skyrim-Leash-Framework，无许可证，只参考写法不复制代码）——
  主循环调用点、按名字找节点、写世界变换后刷新包围体；Xyn's Simple Rope Arrow（77707，本整合包已装）——绳为 Beam 投射物、位移用 TranslateToRef（本项目不用）；
  Pull Mastery（35134）/ Elden Rope（121797，基于 Xyn）均为 Papyrus 平移。没有现成的“射线判定 + 钩索两端贴合”SKSE 插件。

## 编译与部署流程

[Xu-Three/NightreignHookJumpInertia](https://github.com/Xu-Three/NightreignHookJumpInertia) 是追踪者主插件的**公开构建仓库**。仓库名沿用旧补丁名，当前构建目标为 `NightreignWylderSkills.dll`。此处只维护插件编译所需的源码和配置及配套说明。请勿提交凭据、本机配置、游戏资源、存档或录制文件。

1. [构建工作流](.github/workflows/build.yml) 在推送至 `main` 时运行，也支持手动触发。仅修改说明且跳过构建的提交不会刷新产物。
2. 工作流自动覆盖公开的 [ci-results 分支](https://github.com/Xu-Three/NightreignHookJumpInertia/tree/ci-results)。该分支包含 `status.txt` 和 `build.log`（最多保留日志末尾 60,000 字节）。成功时另含 DLL 和可用的 PDB 调试符号。此分支仅保留最近一次回写结果。
3. 取用产物时，确认 `status.txt` 为 `success` 且后面的完整提交号与目标构建一致，再核对版本、校验和及 SKSE 导出。配套的 ESP、脚本与配置需由对应版本的 Mod 提供。

---
以下为原独立补丁（0.1.0~0.2.2）的说明，3.7.0 起 ini 段名改为 `[Inertia]`，键名与默认值不变。

## 为什么需要

追踪者技艺 3.3.5 实测（`src\NightreignWylderSkills\README.md`「滞空攻击垂直落地诊断（3.3.5）」）：BFCO 跳跃攻击中，
引擎的空中移动约 0.15~0.3 s 内把水平速度收敛到攻击剪辑自身根位移速度（100~300 /s），钩爪跳惯性（900~2000 /s）被清掉。
Papyrus 定时补冲量间隔不稳，会卡顿、滑步（3.3.3 撤回）；按动作包复制 89 个跳跃攻击剪辑维护成本高。所以在物理步里逐帧处理。

## 做法

1. 动画事件监听（玩家）：收到 `BfcoJumpStop`（BFCO 跳跃攻击进入）且身上有钩爪跳空中标记 → 记下当时水平速度 `v0`（低于 `fMinSpeed` 不处理）。
2. 挂 `bhkCharacterStateInAir` / `bhkCharacterStateJumping` 的 `SimulateStatePhysics`（虚函数 8，同 AMR 挂地面状态的方式）：
   原版算完本步速度后，水平速度 = `v0 × (1 − w) + 原版 × w`；`fHoldTime` 内 w = 0，之后到 `fCarryTime` 按 smoothstep 升到 1。竖直速度不动，
   `bClampRise` 时不超过出招瞬间的上升速度（Attack Animation Fling Fix NG 的竖直 × 5 等不会再把人抛高）。
3. 结束：交接完成、或 `sEndEvents`（默认 `JumpLand / JumpLandDirectional / attackStop`）、或读档。

## 0.2.0 空中袭击桩柱爆炸冲量

用户（2026-11-14）：空中打桩爆炸后的上冲和后撤应与钩爪跳滞空派生一样平滑保持惯性；没有补丁时（追踪者技艺 3.4.1 的 Apply Impulse 注释）后撤约一秒就垂直落地，
直接在本补丁里加上。

- 触发（0.2.1）：空中打桩剪辑 0.667 s 的注解事件 `NWS_PileBlast`（追踪者技艺 3.4.2 起写入剪辑，并在 Animation Injector `<EventRegistry>` 登记进行为图事件表），且角色控制器不在地面状态。
  0.2.0 用 0.70 s 的击发注释 `PIE.$NWS_PileFireAir`：实测（日志 2026-11-14 22:22~22:26，空中打桩 2 次）一次都没收到 `PIE` 事件——推测被先处理它的监听截停，保留作兜底。
  当时看到的后撤是追踪者技艺 3.4.1 自带的冲量（0.667~1.867 s 固定时长，按平地着地设计）加上钩爪跳惯性的前冲保持。
- 每个物理步改写速度（`Blast.cpp`，方向 = 击发时朝向正后方）：竖直在 0.667 s 内按 80 单位减速上升（同追踪者技艺 `air_lift.lift`），之后按重力下落、0.15 s 后交还物理；
  水平 0.3 s 内 smoothstep 升到 790 /s，再按 0.6 s 时间常数指数衰减——平地着地（约 1.23 s）时后撤约 491（同地面普通版），高处使用时后撤惯性一直保持到落地。
- 优先于钩爪跳惯性：爆炸期间钩爪跳惯性停止。结束：落地、后撤速度 < 30、3 s、或落地事件。
- 追踪者技艺 ESP 里的 Apply Impulse 注释保留（没有本补丁时的表现）；两者同时写速度时以本补丁在物理步里的写入为准。

- 0.2.2（用户实测 0.2.1 “依然没有生效”，日志 2026-11-14 23:13~23:14）：信号收到了，但 3 次里 2 次 `角色在地面，不处理`（钩爪跳 / 低处起跳后施放，
  0.667 s 内已着地）；唯一生效的一次后撤按 0.6 s 时间常数衰减到 0（τ 1.2 s 时只剩 176 /s，2.27 s 结束），看起来就是“一段时间后惯性消失”。
  改为：不再因在地面放弃（追踪者技艺剪辑同刻的 Apply Impulse 竖直冲量会把角色送回空中，之后接管）；后撤衰减到 `fBlastBackKeep` 250 /s 后一直保持，
  落地判定 = 0.12 s 没有进入空中 / 起跳状态的物理模拟；衰减时间常数 0.32 s，平地着地时后撤仍约 491。

## 文件

| 文件 | 说明 |
| --- | --- |
| `xmake.lua` | 构建配置（commonlibsse-ng.plugin 规则；关闭 VR 支持） |
| `src/main.cpp` | 插件入口、日志、SKSE 消息 |
| `src/Settings.*` | ini 读取 |
| `src/Carry.*` | 事件监听、物理钩子、钩爪跳惯性 |
| `src/Blast.*` | 0.2.0 空中打桩爆炸冲量 |
| `src/HookAim.*` | 3.7.0 钩爪射击命中判定；4.5.0 TDM 目标分流；4.6.0 出膛 `Tick` / 按发缓存目标 / 平滑牵引（`HookAim.cpp` 680+ 行，文件头写明未拆分原因） |
| `src/HookPull.*` | 4.0.0 C 方案插件拉拽原型 + 4.1.0 钩爪跳水平交接（SetLinearVelocityImpl 槽 0x07） |
| `src/HookFacing.*`、`src/TrueDirectionalMovementAPI.h` | 3.9.2 锁朝向（TDM 接口头文件为原作者提供，GPL-3.0 + Modding Exception） |
| `src/HookPuppet.*` | 3.8.0 木偶钩爪 / 钩索驱动（取代 3.7.0 的 `HookRope`）；4.2.1/4.2.2 Phase 0 源蒙皮骨链 |
| `NightreignWylderSkills.ini` | 默认设置（部署到 `SKSE\Plugins\`；`[General]` / `[Hook]` / `[Inertia]`） |
| `.github/workflows/build.yml` | 云端编译 |

日志：`文档\My Games\Skyrim Special Edition\SKSE\NightreignWylderSkills.log`（`[Inertia] bDebugLog=1` 时每次出招记录 0.1 / 0.3 / 0.6 s 的水平速度；
`[Hook] bLog=1` 时每次钩爪射击记录准心方向、飞行时间、钩点距离与分档、剪辑开始延迟、出膛点估计误差、松钩时与交接点的距离；
4.0.0 起另有 `[拉拽 #n]`：开始时的钩点 / 目标 / 行程 / 时间窗，以及每 0.25 s 的距目标与写入速度；
4.1.0 起还有 `[拉拽 #n] 钩爪跳交接`：起跳时的当前速度、过渡到 888.65 的参数与 0.2 s 间隔的实际水平速度；
4.2.1 Phase 0 起有 `[钩爪 #n] 源蒙皮松钩`：骨链根数、发射器口到钩头距离与末端坐标；
4.2.2 加 `场景收集` 与 `源蒙皮驱动开始`，用于判断插件是否拿到源骨 / 发射器口；
4.6.0 起另有 `[牵引 #n]`：开始 / 完成 / 被新发接管，以及每 0.1 s 的期望与实际坐标偏差（判断 AI / 寻路是否把目标抢回））。

## 4.16.0 袭击桩柱动态红光

原钩爪跳仓库继续构建同一个 `NightreignWylderSkills.dll`。配合 SurfaceHeat 红温版的地面、蓄力和空中三个模型，插件在第三人称玩家模型上查找 `NWS_PileMount`，读取上下钳口的材质自发光倍率，在两者之间放置一盏原生无阴影点光源。模型消失、热度归零、切换区域或读档时撤灯。没有配套网格或材质数据时跳过。无需另装灯光 DLL 或切换 ENB / Community Shaders 专版，实际亮度取决于环境、预设和场景中的其他光源。

可选配置位于 `SKSE\Plugins\NightreignWylderSkills.ini`，旧配置缺省时自动采用以下值。修改后重启游戏。

```ini
[PileHeatLight]
bEnabled=1
fIntensity=1.15
fRadiusScale=1.0
bLog=0
```

关闭灯光用 `bEnabled=0`，模型红温仍保留。亮度范围 0 到 3，半径倍率范围 0.25 到 2，标准体型基础半径为 72 游戏单位。`bLog=1` 会在 SKSE 日志中记录每次点亮和撤灯时测得的峰值。

## 4.17.0 合并桩柱地面起手事件并加入施放计时

使用配套 ESP 及 NWSPileFastIdle、NWSPileNative 脚本。地面和蓄力桩柱的八次停止在同一次原生调用完成，保留 PlayIdle 和机械效果顺序。[Performance] bFastPile=0 恢复逐项停止，bCastTiming=1 记录装备、效果、攻击注解与机械效果间隔。缺失项记 -1，攻击注解可能受其他攻击干扰，不代表屏幕显示时刻。

## 4.18.0 合并钩索包围盒刷新与连续绳短期复用

保留主帧和晚帧，在每轮内自下而上刷新不同节点。相同区域内一份已卸下的绳模型最多复用三秒。回卷逐帧日志改为收纳时汇总。[Performance] bBatchBounds 和 bReuseTube 默认均为 1，设为 0 可分别关闭。

## 4.19.0 精简三套桩柱模型的备用序列

三个桩柱模型仅登记 mBegin、mLoop、mEnd，保留红温和火花。完整美术源文件保留。4.19.0 包含前两版的施放和钩索优化，需使用配套 ESP 与脚本。原生接口为 NWSPileNative 的全局 Bool Function SendStops(Actor target)。

## 4.19.1 钩爪射击共享冷却

钩爪射击首发消耗 1 点，冷却 8 秒。冷却期间可免费追加一次，追加不重置计时，过期不保留。B58 是唯一冷却，B59 仅标记本轮免费机会。配套 ESP、NWSHookItem 脚本与 STB 配置需同时更新。
