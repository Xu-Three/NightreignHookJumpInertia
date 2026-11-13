# 追踪者钩爪跳惯性补丁（NightreignHookJumpInertia）

追踪者技艺（`NightreignWylderSkills`）的**可选补丁**：一个独立的 SKSE 插件。钩爪跳滞空时出 BFCO 跳跃攻击，
先保持钩爪跳的水平惯性，再平滑交给攻击动作自身的位移，而不是出招后马上垂直落地。

- 版本：0.1.0（未编译 / 未实机）
- 部署目录：`mods\追踪者钩爪跳惯性补丁-Nightreign Hook Jump Inertia\`（`SKSE\Plugins\NightreignHookJumpInertia.dll` + `.ini`）。
  MO2 中启用即生效，禁用即恢复原表现；不需要改 ESP，也不需要追踪者技艺重新构建。
- 前置：SKSE64、Address Library（SE 1.5.97 已有）、追踪者技艺（读取其钩爪跳空中标记 `NightreignWylderSkills.esp:000B3A`；没有该插件时不工作）。
- 编译：本机没有 C++ 工具链，用 GitHub Actions 云端编译（`.github/workflows/build.yml`，xmake + CommonLibSSE-NG，
  CommonLib 提交与 Attack Animation Fling Fix NG 0.1.8 相同）。构建结果写回仓库 `ci-results` 分支。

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

## 文件

| 文件 | 说明 |
| --- | --- |
| `xmake.lua` | 构建配置（commonlibsse-ng.plugin 规则；关闭 VR 支持） |
| `src/main.cpp` | 插件入口、日志、SKSE 消息 |
| `src/Settings.*` | ini 读取 |
| `src/Carry.*` | 事件监听与物理钩子 |
| `NightreignHookJumpInertia.ini` | 默认设置（部署到 `SKSE\Plugins\`） |
| `.github/workflows/build.yml` | 云端编译 |

日志：`文档\My Games\Skyrim Special Edition\SKSE\NightreignHookJumpInertia.log`（`bDebugLog=1` 时每次出招记录 0.1 / 0.3 / 0.6 s 的水平速度）。
