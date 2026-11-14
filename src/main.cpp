#include "Carry.h"
#include "Settings.h"

namespace
{
    void SetupLog()
    {
        auto folder = SKSE::log::log_directory();
        if (!folder) {
            return;
        }
        auto path = *folder / "NightreignHookJumpInertia.log";
        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.string(), true);
        auto log = std::make_shared<spdlog::logger>("log", std::move(sink));
        spdlog::set_default_logger(std::move(log));
        spdlog::set_level(spdlog::level::info);
        spdlog::flush_on(spdlog::level::info);
    }

    void OnMessage(SKSE::MessagingInterface::Message* a_msg)
    {
        switch (a_msg->type) {
        case SKSE::MessagingInterface::kDataLoaded:
            Carry::OnDataLoaded();
            break;
        case SKSE::MessagingInterface::kPostLoadGame:
        case SKSE::MessagingInterface::kNewGame:
            Carry::OnGameLoaded();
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
    logger::info("追踪者钩爪跳惯性补丁 0.2.2 加载");
    Settings::Load();
    if (!Settings::enabled) {
        logger::info("设置中已禁用");
        return true;
    }
    Carry::Install();
    SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
    return true;
}
