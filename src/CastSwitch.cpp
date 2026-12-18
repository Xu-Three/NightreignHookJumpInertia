#include "CastSwitch.h"
#include "HookAim.h"
#include "HookContact.h"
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

        RE::EffectSetting* pileMarker{};
        RE::EffectSetting* cooldown{};

        // 810 的 808/817 会随输入重新计算条件。HasMagicEffect 在条件不满足时
        // 也能命中休眠中的标记，须检查玩家身上这一批的真实生效状态。
        enum class PileEntry { denied, ground, air };
        PileEntry CheckPile(RE::PlayerCharacter* player, bool cleanup = false)
        {
            auto* target = player ? player->AsMagicTarget() : nullptr;
            auto* list = target ? target->GetActiveEffectList() : nullptr;
            if (!list || !pileMarker || !cooldown) return PileEntry::denied;
            using Flag = RE::ActiveEffect::Flag;
            bool active = false, cooling = false, air = false;
            std::vector<RE::ActiveEffect*> fresh;
            for (auto* effect : *list) {
                if (!effect || effect->flags.any(Flag::kDispelled)) continue;
                auto* base = effect->GetBaseObject();
                if (!base) continue;
                const bool inactive = effect->flags.any(Flag::kInactive);
                if (base == pileMarker && !inactive) active = true;
                if (base == cooldown && !inactive) cooling = true;
                if (effect->elapsedSeconds > .3f) continue;
                const bool marker = base->GetFormID() == pile.back();
                if (marker && !inactive) air = true;
                if (cleanup && ((base == pileMarker && inactive) || marker)) fresh.push_back(effect);
            }
            if (active && !cooling) return air ? PileEntry::air : PileEntry::ground;
            // 松开后退键后，原本因点数不足而休眠的标记会误替换下一招跳跃攻击。
            // 只在拒绝时撤下刚生成的选片标记，不驱散钩爪和付费产生的冷却。
            for (auto* effect : fresh) effect->Dispel(true);
            if (cleanup && Settings::pileLog) logger::info(
                "[换招] 拒绝桩柱 标记={} 冷却={} 已清理={}", active, cooling, fresh.size());
            return PileEntry::denied;
        }

        // 事件只提交请求。帧回调只暂缓当下可用的切换键，不写已保存的控制状态。
        enum class View { none, hook, pile };
        std::atomic<View> requested{ View::none };
        constexpr auto switchPOV = RE::ControlMap::UEFlag::kPOVSwitch;
        struct ViewHold
        {
            RE::ControlMap* owner{};   // 只验证身份，访问时重新取当前对象
            View skill{};
            float elapsed{};
            bool attacking{};
        } hold;

        void ReleaseView()
        {
            if (!hold.owner) return;
            auto* map = RE::ControlMap::GetSingleton();
            if (map && map == hold.owner && !map->IsPOVSwitchControlsEnabled()) {
                map->ToggleControls(switchPOV, true, false);
            }
            if (Settings::pileLog) logger::info("[视角] 交还{}切换键 {:.3f}s", hold.skill == View::hook ? "钩爪" : "桩柱", hold.elapsed);
            hold = {};
        }

        bool Finished(RE::PlayerCharacter* player)
        {
            // 同一帧收到的起手停止事件不能算打断。蓄力和普通均以真实击发为准。
            // 拔刀已由令牌核对。在切换动作的帧上，角色状态快照可能与正在播放的动作不一致。
            if (hold.elapsed > 3.5f || player->IsDead()) return true;
            if (hold.skill == View::pile) {
                if (hold.elapsed < .35f) return false;
                if (player->IsAttacking()) hold.attacking = true;
                else if (hold.attacking) return true;
                return false;
            }
            HookAim::Shot shot;
            if (!HookAim::Get(shot)) return false;
            const auto t = std::chrono::duration<float>(Clock::now() - shot.start).count();
            return HookContact::Interrupted(shot.serial) || (shot.fired && t >= shot.back && OpeningDelay() <= 0.f);
        }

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
                requested = kind == 0 ? View::hook : View::pile;
                // 施法通知不能证明空中剪辑真的播出，普通施放也可能收到 803。
                // 这里只撤销旧信号，由本次剪辑的 NWS_PileBlast 单独置位。
                airPile = false;
                if (auto* tasks = SKSE::GetTaskInterface()) {
                    tasks->AddTask([ticket, kind]() {
                        auto* player = RE::PlayerCharacter::GetSingleton();
                        if (!player || ticket != epoch.load()) return;
                        const auto entry = kind ? CheckPile(player, true) : PileEntry::denied;
                        if (kind && entry == PileEntry::denied) return;
                        const auto count = kind == 0 ? Clear(player, pile) : Clear(player, hook);
                        if (!count) return;
                        if (kind != 0) {
                            HookAim::YieldToPile();
                            HookFacing::YieldToPile();
                            // 同一施放可能连收 801、802、803。只有本发实际生效的 817 保留跳跃惯性。
                            if (entry != PileEntry::air) HookPull::End("桩柱接管");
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
        requested = View::none;
        ReleaseView();
        airPile = false;
        std::lock_guard lock(gate);
        ready = takeoff = {};
    }

    bool PileActive(RE::PlayerCharacter* player)
    {
        auto* target = player ? player->AsMagicTarget() : nullptr;
        auto* list = target ? target->GetActiveEffectList() : nullptr;
        if (!list) return false;
        using Flag = RE::ActiveEffect::Flag;
        for (auto* effect : *list) {
            if (!effect || effect->flags.any(Flag::kDispelled) || effect->flags.any(Flag::kInactive)) continue;
            auto* base = effect->GetBaseObject();
            if (base && base->GetFormID() && std::find(pile.begin(), pile.end(), base->GetFormID()) != pile.end())
                return true;
        }
        return false;
    }

    void TickView()
    {
        const auto next = requested.exchange(View::none);
        if (!hold.owner && next == View::none) return;

        auto* ui = RE::UI::GetSingleton();
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* camera = RE::PlayerCamera::GetSingleton();
        auto* map = RE::ControlMap::GetSingleton();
        if (!player || !ui || !map || !camera || !camera->IsInThirdPerson() ||
            ui->IsMenuOpen(RE::MainMenu::MENU_NAME) || (hold.owner && hold.owner != map)) return ReleaseView();
        if (next == View::hook || (next == View::pile && CheckPile(player) != PileEntry::denied)) {
            if (!hold.owner && !map->IsPOVSwitchControlsEnabled()) return;
            hold = { map, next };
            if (map->IsPOVSwitchControlsEnabled()) map->ToggleControls(switchPOV, false, false);
            if (Settings::pileLog) logger::info("[视角] 起手 {} 仍接受切换={}",
                next == View::hook ? "钩爪" : "桩柱", map->IsPOVSwitchControlsEnabled());
        }
        if (!hold.owner || ui->GameIsPaused()) return;
        const float dt = RE::GetSecondsSinceLastFrame();
        if (std::isfinite(dt) && dt > 0.f) hold.elapsed += dt;
        if (Finished(player)) ReleaseView();
    }

    void ConfirmAirBlast()
    {
        airPile = true;
    }

    bool TakeAirPile()
    {
        if (hold.skill == View::pile) ReleaseView();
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
        pileMarker = data->LookupForm<RE::EffectSetting>(0x808, Settings::plugin);
        cooldown = data->LookupForm<RE::EffectSetting>(0x8A0, Settings::plugin);
        Resolve(data, jump, { 0xB3A });
        Resolve(data, triggers, { Settings::markerID, 0x801, 0x802, 0x803 });
        Resolve(data, pile, { 0x808, 0x809, 0x80A, 0x80B, 0x817 });
        Resolve(data, hook, { Settings::markerID, 0xB09, 0xB0A, 0xB20, 0xB50, 0xB53, 0xB55, 0xB6E, 0xB6F });
        holder->AddEventSink<RE::TESMagicEffectApplyEvent>(&sink);
    }
}
