// 追踪者技艺（NightreignWylderSkills）SKSE 插件。
// 4.9.1：起手流畅度——地面施放的 5 个起手停止事件由插件在 B08 施加后的主线程任务里同帧发出（原 Papyrus 逐个发约 221 ms），
//        同时驱散上一发空中标记残留；剪辑开始兜底 0.45 → 0.8 s 且真实事件晚到可重新对齐；拉拽开始结束残留惯性；前置自检。
// 3.7.0：原独立补丁 NightreignHookJumpInertia 0.2.2（钩爪跳惯性 Carry、空中打桩爆炸冲量 Blast）并入，
//        新增钩爪射击命中判定（HookAim）与钩索两端贴合（HookRope）。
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
#include "HookContact.h"
#include "HookFacing.h"
#include "HookPuppet.h"
#include "HookSkin.h"
#include "PileLight.h"
#include "CastTiming.h"
#include "CastSwitch.h"
#include "HookPull.h"
#include "Settings.h"

namespace
{
    constexpr auto kVersion = "5.1.3";   // 与 version.txt / xmake.lua 同步

    // 4.9.1：前置框架自检。缺任何一个都会让钩爪 / 桩柱的某段链路静默失效，以前只能靠人工比对日志。
    //   只记日志，不改变行为（TDM 另由 HookFacing / HookAim 取接口时记录）。
    void CheckDependencies()
    {
        struct Dep
        {
            const char* dll;
            const char* use;
        };
        static constexpr Dep kDeps[] = {
            { "OpenAnimationReplacer.dll", "OAR：把冲刺重击换成自拉 / 空中 / 拉人 / 打桩动作" },
            { "BFCO.dll", "BFCO：冲刺重击状态、连招派生窗口" },
            { "PayloadInterpreter.dll", "Payload Interpreter：机械特效、派生窗口、扣点冷却注释" },
            { "AnimationInjector.dll", "Animation Injector：钩爪跳" },
            { "TrueDirectionalMovement.dll", "TDM：锁朝向、锁定目标" },
            { "Precision.dll", "Precision：钩爪 / 打桩命中判定" },
        };
        int missing = 0;
        for (const auto& d : kDeps) {
            if (GetModuleHandleA(d.dll)) {
                logger::info("[前置] {} 已加载（{}）", d.dll, d.use);
            } else {
                ++missing;
                logger::warn("[前置] {} 未加载 —— {} 将不工作", d.dll, d.use);
            }
        }
        logger::info("[前置] 自检完成：缺失 {} 个", missing);
    }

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
        spdlog::flush_on(spdlog::level::warn);
    }

    void OnMessage(SKSE::MessagingInterface::Message* a_msg)
    {
        switch (a_msg->type) {
        case SKSE::MessagingInterface::kPostLoad:
            HookFacing::OnPostLoad();
            break;
        case SKSE::MessagingInterface::kDataLoaded:
            CheckDependencies();
            if (Settings::enabled) {
                Carry::OnDataLoaded();
            }
            CastTiming::Install();
            CastSwitch::Install();
            HookContact::Install();
            HookAim::OnDataLoaded();
            HookFacing::OnDataLoaded();
            break;
        case SKSE::MessagingInterface::kPreLoadGame:
            CastSwitch::Reset();
            HookContact::Reset();
            HookSkin::Reset();
            PileLight::Reset();
            break;
        case SKSE::MessagingInterface::kPostLoadGame:
        case SKSE::MessagingInterface::kNewGame:
            HookSkin::Reset();
            PileLight::Reset();
            if (Settings::enabled) {
                Carry::OnGameLoaded();
            }
            HookAim::OnGameLoaded();
            CastTiming::OnLoad();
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
    if (auto* papyrus = SKSE::GetPapyrusInterface(); !papyrus || !papyrus->Register(CastTiming::Register))
        logger::error("[施放] 未能注册桩柱起手接口");
    SKSE::AllocTrampoline(64);
    if (Settings::enabled) {
        Carry::Install();
    }
    HookPull::Install();   // 4.0.0：SetLinearVelocityImpl 拉拽（需要在 Settings::Load 之后）
    // 4.6.0：帧钩子还驱动 HookAim::Tick（出膛回调 / 平滑牵引），开启拉目标时也必须挂上
    if (Settings::hookPuppet || Settings::lockFacing || Settings::pullEnabled || Settings::targetPull || Settings::pileLight || Settings::castTiming) {
        HookPuppet::Install();
    }
    SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
    return true;
}
