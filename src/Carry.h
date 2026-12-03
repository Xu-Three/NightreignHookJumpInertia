#pragma once

// 钩爪跳滞空攻击保持惯性：
//   出招（BFCO 跳跃攻击进入时行为图发出 BfcoJumpStop）且身上有追踪者技艺的钩爪跳空中标记时，记下当时的水平速度 v0；
//   之后每个物理步在原版空中状态计算完速度后，把水平速度改成 v0 与原版结果的混合：
//     holdTime 内完全保持 v0，之后到 carryTime 平滑交给原版（= 攻击动作自身位移），竖直速度不动（可限制上升）。
//   原因（追踪者技艺 3.3.5 实测）：BFCO 跳跃攻击里引擎的空中移动约 0.15 s 内把水平速度收敛到攻击剪辑根位移速度（100~300 /s），
//   钩爪跳惯性（约 900~2000 /s）被清掉，看起来像出招后垂直落地。Papyrus 补冲量间隔不稳会卡顿，所以在物理步里逐帧处理。
namespace Carry
{
    void Install();          // SKSE 加载时：挂空中 / 起跳状态的 SimulateStatePhysics 虚函数
    void OnDataLoaded();     // 查找钩爪跳空中标记
    void OnGameLoaded();     // 读档 / 新游戏：给玩家挂动画事件监听
    // 4.9.1：钩爪拉拽 / 钩爪跳交接开始时结束残留的惯性保持。空中物理钩子是链式的（HookPull 在 Carry 之后写），
    //   拉拽期间本来就以 HookPull 为准；这里防的是拉拽提前结束后 Carry 仍按旧速度把人带偏。
    void Cancel(const char* a_why);
}
