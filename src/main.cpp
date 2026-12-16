// 追踪者技艺 SKSE 插件入口。加载时检查依赖，读档前清理跨帧状态。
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
    constexpr auto kVersion = "5.1.5";   // 与 version.txt / xmake.lua 同步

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
            break;
        case SKSE::MessagingInterface::kPreLoadGame:
            CastSwitch::Reset();
            HookAim::Reset();
            HookPull::Reset();
            HookPuppet::Reset();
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
            HookPull::Reset();
            HookPuppet::Reset();
            HookAim::OnGameLoaded();
            CastTiming::OnLoad();
            HookFacing::OnGameLoaded();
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
    HookPull::Install();
    // 关闭木偶后，出膛、牵引、朝向和灯光仍依赖主循环。
    if (Settings::hookPuppet || Settings::lockFacing || Settings::pullEnabled || Settings::targetPull || Settings::pileLight || Settings::castTiming) {
        HookPuppet::Install();
    }
    SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
    return true;
}
