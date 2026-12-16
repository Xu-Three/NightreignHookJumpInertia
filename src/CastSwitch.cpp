#include "CastSwitch.h"
#include "HookAim.h"
#include "HookFacing.h"
#include "HookPull.h"
#include "Settings.h"

// 两招共用冲刺重击入口。在本次动作效果真正通过之后，移除上一招的选片标记和手臂模型。
// 不能在装备令牌时处理，收刀、点数不足和冷却拒绝都必须让旧动作继续。
namespace CastSwitch
{
    namespace
    {
        using Result = RE::BSEventNotifyControl;
        using Id = RE::FormID;
        std::array<Id, 4> triggers{};
        std::array<Id, 1> jump{};
        std::array<Id, 5> pile{};
        using Clock = std::chrono::steady_clock;
        std::mutex gate;
        Clock::time_point ready{}, takeoff{};
        std::array<Id, 9> hook{};
        std::atomic<std::uint64_t> epoch{};
        std::atomic<bool> airPile{};

        template<std::size_t N>
        void Resolve(RE::TESDataHandler* data, std::array<Id, N>& out, const std::array<Id, N>& local)
        {
            for (std::size_t i = 0; i < N; ++i) {
                auto* effect = data->LookupForm<RE::EffectSetting>(local[i], Settings::plugin);
                if (effect) out[i] = effect->GetFormID();
                else logger::warn("[换招] 缺少动作效果 {:03X}", local[i]);
            }
        }

        // 只比较由本插件解析的完整表单号，绝不按低位或通用关键字驱散。
        std::size_t Clear(RE::PlayerCharacter* player, const auto& previous)
        {
            auto* target = player->AsMagicTarget();
            auto* list = target ? target->GetActiveEffectList() : nullptr;
            if (!list) return 0;
            std::vector<RE::ActiveEffect*> old;
            for (auto* ae : *list) {
                auto* base = ae ? ae->GetBaseObject() : nullptr;
                if (base && base->GetFormID() && std::find(previous.begin(), previous.end(), base->GetFormID()) != previous.end()) {
                    old.push_back(ae);
                }
            }
            // 和起手驱散 B55 相同，驱散期间不保留列表迭代器。
            for (auto* ae : old) ae->Dispel(true);
            return old.size();
        }

        struct Sink final : RE::BSTEventSink<RE::TESMagicEffectApplyEvent>
        {
            Result ProcessEvent(const RE::TESMagicEffectApplyEvent* e, RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override
            {
                if (!e || !e->magicEffect) return Result::kContinue;
                const auto it = std::find(triggers.begin(), triggers.end(), e->magicEffect);
                const bool rising = e->magicEffect == jump[0];
                if ((!rising && it == triggers.end()) || e->target.get() != RE::PlayerCharacter::GetSingleton()) return Result::kContinue;
                // 起手还在融合时 BFCO 会把下一招推迟约一秒。钩爪跳的起跳交接还要等退出融合结束。
                // B3A 只记时间，不让它夺走刚成功的桩柱或取消排队中的收纳任务。
                if (rising || it == triggers.begin()) {
                    std::lock_guard lock(gate);
                    const auto now = Clock::now();
                    // 决定 801 / 802 / 803 时，钩爪跳的图变量尚未稳定，早按后退可能选到蓄力。
                    // 只延后这次起跳的分支选择。普通钩爪仍立即选招，机械与动作再按 ready 交接。
                    takeoff = rising ? now + 330ms : Clock::time_point{};
                    // 起跳剪辑 0.45 s，退出融合 0.10 s；再留少量帧间余量。
                    ready = now + (rising ? 610ms : 260ms);
                    if (rising) return Result::kContinue;
                }
                const auto ticket = ++epoch;
                const auto kind = it - triggers.begin();
                // 817 只给 OAR 选片用。钩爪交接会让击发晚于它的 1 秒有效期。
                // 先记本次实际放行的 803，即使关闭上冲或击发前落地也不会丢失分支。
                airPile = kind == 3;
                if (auto* tasks = SKSE::GetTaskInterface()) {
                    tasks->AddTask([ticket, kind]() {
                        auto* player = RE::PlayerCharacter::GetSingleton();
                        if (!player || ticket != epoch.load()) return;
                        const auto count = kind == 0 ? Clear(player, pile) : Clear(player, hook);
                        if (!count) return;
                        if (kind != 0) {
                            HookAim::YieldToPile();
                            HookFacing::YieldToPile();
                            // 空中桩柱保留钩爪跳已交接的水平惯性。
                            if (kind != 3) HookPull::End("桩柱接管");
                        }
                        if (Settings::hookLog) logger::info("[换招] {}接管，收起上一招 {} 个效果", kind ? "桩柱" : "钩爪", count);
                    });
                }
                return Result::kContinue;
            }
        };
        Sink sink;
    }

    void Reset()
    {
        ++epoch;
        airPile = false;
        std::lock_guard lock(gate);
        ready = takeoff = {};
    }

    void ConfirmAirBlast()
    {
        airPile = true;
    }

    bool TakeAirPile()
    {
        return airPile.exchange(false);
    }

    float TakeoffDelay()
    {
        std::lock_guard lock(gate);
        if (takeoff == Clock::time_point{}) return 0.f;
        const auto now = Clock::now();
        // 钩爪跳在起跳和交回下落时各有一段图变量不稳定。早按仍在 330 ms 选招。
        // 后一段等到原定的 610 ms 开播点，避免身在空中却要求 5 点蓄力。
        const auto until = now < takeoff ? takeoff : ready;
        return (std::max)(0.f, std::chrono::duration<float>(until - now).count());
    }

    float OpeningDelay()
    {
        std::lock_guard lock(gate);
        return (std::max)(0.f, std::chrono::duration<float>(ready - Clock::now()).count());
    }

    void Install()
    {
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* holder = RE::ScriptEventSourceHolder::GetSingleton();
        if (!data || !holder) return;
        Resolve(data, jump, { 0xB3A });
        Resolve(data, triggers, { Settings::markerID, 0x801, 0x802, 0x803 });
        Resolve(data, pile, { 0x808, 0x809, 0x80A, 0x80B, 0x817 });
        Resolve(data, hook, { Settings::markerID, 0xB09, 0xB0A, 0xB20, 0xB50, 0xB53, 0xB55, 0xB6E, 0xB6F });
        holder->AddEventSink<RE::TESMagicEffectApplyEvent>(&sink);
    }
}
