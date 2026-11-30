// 追踪者技艺（NightreignWylderSkills）SKSE 插件。
// 3.7.0：原独立补丁 NightreignHookJumpInertia 0.2.2（钩爪跳惯性 Carry、空中打桩爆炸冲量 Blast）并入，
//        新增钩爪射击命中判定（HookAim）与钩索两端贴合（HookRope）。
// 4.2.1：源蒙皮骨链 Phase 0——HookPuppet 收集源包 02_GrapplingHook 的 Born00~73 + BoneEnd，出膛到松钩期间
//        把骨链摆成发射器口到钩爪头直线；找不到源骨时退回木偶。
// 4.2.0：镜头准心锚点——HookAim::Trace 从镜头前方打射线取锚点，出膛帧用 TDM SetPlayerYaw 转向锚点；
//        插件仍按锚点拉，角色朝向只影响动画。
// 4.1.0：钩爪跳水平交接——NWS_HookJumpGo 后 HookPull 不结束，把水平速度从当前自拉速度 smoothstep 到 888.65，
//        保持到起跳段结束；HookJumpRise 根位移清零，单段动作，删除 7 档。
// 4.0.0：C 方案原型——自拉动作根位移清零，插件（HookPull）按钩爪实际命中点驱动玩家位移；
//        前冲距离不再固定 1375，打在近处墙上只拉近处。动作、施放链、木偶钩爪 / 钩索不变。
// 3.9.2：锁朝向改用 TDM 模组接口 RequestYawControl（HookFacing）；TDM_LockRotation 图变量实测锁不住。
// 3.9.1：钩爪轨迹改在出膛那一帧按（已锁住的）角色朝向、从真实出膛点计算，修钩爪方向与位移方向偏差。
// 3.9.0：撤回准心 / 转身 / 分档 / 未命中，钩爪按角色朝向直接发射（直线后下落），只保留木偶钩爪 / 钩索驱动。
// 3.8.1：施放判定（含转身 SetHeading / 写图变量）从效果施加事件挪到主线程任务（连续使用后角色被拉回旧起点）。
// 3.8.0：钩爪朝准心发射 + 抛射物模拟（HookAim），飞行钩爪 / 钩索改由插件驱动木偶节点（HookPuppet，取代 HookRope）。
#include "Carry.h"
#include "HookAim.h"
#include "HookFacing.h"
#include "HookPuppet.h"
#include "HookPull.h"
#include "Settings.h"

namespace
{
    constexpr auto kVersion = "4.2.1";

    void SetupLog()
    {
        auto folder = SKSE::log::log_directory();
        if (!folder) {
            return;
        }
        auto path = *folder / "NightreignWylderSkills.log";
        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.string(), true);
        auto log = std::make_shared<spdlog::logger>("log", std::move(sink));
        spdlog::set_default_logger(std::move(log));
        spdlog::set_level(spdlog::level::info);
        spdlog::flush_on(spdlog::level::info);
    }

    void OnMessage(SKSE::MessagingInterface::Message* a_msg)
    {
        switch (a_msg->type) {
        case SKSE::MessagingInterface::kPostLoad:
            HookFacing::OnPostLoad();
            break;
        case SKSE::MessagingInterface::kDataLoaded:
            if (Settings::enabled) {
                Carry::OnDataLoaded();
            }
            HookAim::OnDataLoaded();
            HookFacing::OnDataLoaded();
            break;
        case SKSE::MessagingInterface::kPostLoadGame:
        case SKSE::MessagingInterface::kNewGame:
            if (Settings::enabled) {
                Carry::OnGameLoaded();
            }
            HookAim::OnGameLoaded();
            HookFacing::OnGameLoaded();
            HookPull::OnGameLoaded();
            break;
        default:
            break;
        }
    }
}

extern "C" DLLEXPORT bool SKSEPlugin_Load(const SKSE::LoadInterface* a_skse)
{
    SKSE::Init(a_skse);
    SetupLog();
    logger::info("追踪者技艺 SKSE 插件 {} 加载", kVersion);
    if (GetModuleHandleA("NightreignHookJumpInertia.dll")) {
        logger::warn("旧版独立补丁 NightreignHookJumpInertia.dll 仍在加载：钩爪跳惯性会被处理两次，请在 MO2 中禁用“追踪者钩爪跳惯性补丁”");
    }
    Settings::Load();
    SKSE::AllocTrampoline(64);
    if (Settings::enabled) {
        Carry::Install();
    }
    HookPull::Install();   // 4.0.0：SetLinearVelocityImpl 拉拽（需要在 Settings::Load 之后）
    if (Settings::hookPuppet || Settings::skinHook || Settings::lockFacing || Settings::pullEnabled) {   // 主循环帧钩子同时驱动木偶 / 源蒙皮 / 锁朝向 / 触发 Trace
        HookPuppet::Install();
    }
    SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
    return true;
}
