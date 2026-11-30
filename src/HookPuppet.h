#pragma once

// 钩爪射击：逐帧驱动木偶钩爪头 / 钩索（3.8.0，取代 3.7.0 的 HookRope）。
//   3.7.0 实测（日志 [钩索] 发射器口偏差 54~100、截图分段悬浮）：NIF 关键帧烘好的飞行钩爪 / 钩索由序列控制器每帧改写，
//   插件在其上修正，两边打架。3.8.0 起钩爪 NIF 里只留插件驱动的木偶节点（无控制器）：
//     NWS_PHead（原点 = 拴绳端、+Y = 钩尖）、NWS_PRope00~55（每节 32，沿 +Y）；
//   参照节点都在发射器 NIF（挂真实前臂，跟真手走）：NWS_RopeRoot（发射器口）、NWS_LaunchPt / NWS_HandoverPt（出膛 / 交接位姿），
//   以及要在飞行期间隐藏的收纳钩爪头 NWS_HookHeadRest。
//   时间轴（HookAim::Shot，剪辑 0 s 起）：出膛前隐藏 → 出膛：从 NWS_LaunchPt 沿模拟轨迹飞（起点偏差按飞行进度线性归零）、
//     钩尖朝速度方向 → 钩住停在钩点 → 松钩：三次 Hermite 拽到 NWS_HandoverPt（末速度 = 交接点自身速度），朝向 smoothstep 转过去 →
//     交接时刻隐藏，发射器 NIF 的收纳钩爪头 / 收纳钩索接着播源动画。钩索 = 发射器口 → 钩爪头的直线。
//   写法同 Leash Framework（N 网 187303，只参考写法）：主循环调用点 SE 35565 + 0x748 算好写入，+0x56D 原样再写一次；
//   同时写局部与世界变换（局部 = 父节点世界⁻¹ × 目标，引擎若重算也得到同一结果），逐级刷新包围体。
//   4.2.1 Phase 0：保留源包蒙皮（NWS_HookMount 下 Mechanical_02__Body / Born00~73 / BoneEnd），插件把骨链
//     摆成发射器口 → 钩爪头直线，验证源蒙皮能否连续跟骨；bSkinHook=0 或找不到源骨时退回 3.8.0 木偶。
namespace HookPuppet
{
    void Install();
}
