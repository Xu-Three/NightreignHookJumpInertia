# 追踪者钩爪跳惯性补丁（NightreignHookJumpInertia）

追踪者技艺（`NightreignWylderSkills`）的**可选补丁**：一个独立的 SKSE 插件。钩爪跳滞空时出 BFCO 跳跃攻击，
先保持钩爪跳的水平惯性，再平滑交给攻击动作自身的位移，而不是出招后马上垂直落地。

- 版本：0.2.2（空中打桩：爆炸前已落地也照样炸飞；后撤衰减到 250 /s 后一直保持到落地；2026-11-14 云端编译成功（6f2385d）、已部署，未实机）
- 部署目录：`mods\追踪者钩爪跳惯性补丁-Nightreign Hook Jump Inertia\`（`SKSE\Plugins\NightreignHookJumpInertia.dll` + `.ini`）。
  MO2 中启用即生效，禁用即恢复原表现；不需要改 ESP，也不需要追踪者技艺重新构建。
- 前置：SKSE64、Address Library（SE 1.5.97 已有）、追踪者技艺（读取其钩爪跳空中标记 `NightreignWylderSkills.esp:000B3A`；没有该插件时不工作）。
- 编译：本机没有 C++ 工具链，用 GitHub Actions 云端编译（`.github/workflows/build.yml`，xmake + CommonLibSSE-NG，
  CommonLib 提交与 Attack Animation Fling Fix NG 0.1.8 相同）。构建结果写回仓库 `ci-results` 分支。

## 编译与部署流程

1. 源码以本目录为准；推送用独立本地仓库 `.tools\ci-repos\NightreignHookJumpInertia`（复制本目录内容后提交，远端 `github.com/Xu-Three/NightreignHookJumpInertia`，私有）。
   推送 / 查询用本机 git 凭据管理器的登录（GitHub 连接器无权创建或访问该仓库）。
2. 推送 `main` 后 GitHub Actions 自动构建（约 30 分钟，大部分时间在编 CommonLibSSE-NG）；`.tools\ci-repos\ci_wait.sh` 等待完成并下载任务日志。
3. `git fetch origin ci-results` 后运行 `python scripts\hook-jump-inertia\deploy.py`：校验状态与提交号、DLL 导出，部署 DLL / PDB，ini 不存在时才复制（保留调参）。
- 构建记录：0.1.0 第一次（b6dc31d）失败——在 bash 里运行 xmake 平台被识别成 msys，directxmath / directxtk 不支持；改用 cmd 并指定 `-p windows -a x64`（47664e4）后成功，
  DLL 532992 字节，导出 `SKSEPlugin_Load / Query / Version`，本插件源码无编译警告。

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
| `NightreignHookJumpInertia.ini` | 默认设置（部署到 `SKSE\Plugins\`） |
| `.github/workflows/build.yml` | 云端编译 |

日志：`文档\My Games\Skyrim Special Edition\SKSE\NightreignHookJumpInertia.log`（`bDebugLog=1` 时每次出招记录 0.1 / 0.3 / 0.6 s 的水平速度）。
