#include "HookControls.h"
#include "HookHotkey.h"
#include "HookPull.h"
#include "HookContact.h"
#include "HookFacing.h"
#include "Settings.h"

namespace HookControls
{
    namespace
    {
        using HookAim::Clock;
        using Player = RE::PlayerCharacter;
        using Device = RE::INPUT_DEVICE;
        struct Window
        {
            std::uint32_t serial{};
            bool locked{}, enemy{}, opened{}, ready{};
            Clock::time_point from{};
        };
        Window window;
        std::atomic<bool> opened{}, closed{}, takeover{}, aborted{};
        bool attached{}, bfco{};
        int powerKey = -1, evadeKey = -1;
        int consuming = -1;
        RE::EffectSetting* marker{};
        struct Attack
        {
            std::uint32_t serial{};
            bool power{};
            Clock::time_point at{};
            RE::TESIdleForm* idle{};
            RE::FormID weapon{};
            unsigned frames{};
            bool sent{};
        } attack;

        void Attached(bool value)
        {
            if (attached == value) return;
            auto* p = Player::GetSingleton();
            if (!p) return;
            if (p->SetGraphVariableInt(RE::BSFixedString("NWS_HookAttached"), value ? 1 : 0)) {
                attached = value;
                if (Settings::hookLog) logger::info("[钩爪跳] 本发许可 {}", value);
            }
        }

        bool Request(Player* player, int code, std::string_view action)
        {
            const bool power = code == powerKey && powerKey >= 0;
            auto* controls = RE::ControlMap::GetSingleton();
            const bool light = action == "Right Attack/Block" || (action.empty() && controls && code < 512 &&
                controls->GetMappedKey("Right Attack/Block", code < 256 ? Device::kKeyboard : Device::kMouse)
                    == static_cast<unsigned>(code < 256 ? code : code - 256));
            if (Settings::castTiming && window.serial && player && (power || light)) {
                logger::info("[派生判据 #{}] 重击 {} 开窗 {} 关闭 {} 可用 {} 空中 {} B20 {}",
                    window.serial, power, window.opened, closed.load(), HookHotkey::Ready(player),
                    HookPull::IsInAir(), marker && player->AsMagicTarget()->HasMagicEffect(marker));
                spdlog::default_logger()->flush();
            }
            if (!bfco || !window.serial || !window.opened || closed || attack.serial ||
                (!power && !light) ||
                HookAim::CurrentSerial() != window.serial || !HookHotkey::Ready(player) ||
                HookPull::IsInAir() || !marker || !player->AsMagicTarget()->HasMagicEffect(marker)) return false;
            auto* object = player->GetEquippedObject(false);
            auto* weapon = object ? object->As<RE::TESObjectWEAP>() : nullptr;
            if (!weapon || !weapon->IsMelee()) return false;
            if (power && player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kStamina) <= 0.f)
                return false;

            // 和普通冲刺使用同一 ATKE。图事件只切动作，走游戏攻击入口才能一并设置攻击资料。
            const bool two = weapon->IsTwoHandedSword() || weapon->IsTwoHandedAxe();
            const RE::FormID form = !power ? (two ? 0x1038BF : 0xF0A3E) :
                bfco ? 0xEC3CC : weapon->IsTwoHandedSword() ? 0xEC3CF :
                weapon->IsTwoHandedAxe() ? 0xEC3CE : 0xEC3CC;
            auto* idle = RE::TESForm::LookupByID<RE::TESIdleForm>(form);
            if (!idle || idle->animEventName.empty() || !player->GetActorRuntimeData().currentProcess)
                return false;

            // 先让动作图处理停止事件。同帧发攻击会与旧重击竞争，轻击被丢弃。
            const auto request = Attack{ window.serial, power, Clock::now(), idle, weapon->GetFormID() };
            ClearWindow();
            attack = request;
            aborted = takeover = false;
            consuming = code;
            if (Settings::hookLog) logger::info("[冲刺派生 #{}] {}，键 {}，武器 {:08X}",
                attack.serial, power ? "重击" : "轻击", code, weapon->GetFormID());
            player->NotifyAnimationGraph(RE::BSFixedString("attackStop"));
            return true;
        }

        bool Process(Player* player, RE::ButtonEvent* key)
        {
            const auto device = key->GetDevice();
            if (device != Device::kKeyboard && device != Device::kMouse && device != Device::kGamepad) return false;
            const auto id = key->GetIDCode();
            const int code = static_cast<int>(id) + (device == Device::kKeyboard ? 0 : device == Device::kMouse ? 256 : 512);
            if (consuming == code && !key->IsDown()) {
                if (!key->IsPressed()) consuming = -1;
                return true;
            }
            if (consuming == code) consuming = -1;
            const auto* eventName = key->QUserEvent().c_str();
            std::string_view action = eventName ? eventName : "";
            if (action.empty() && key->IsDown()) {
                if (auto* map = RE::ControlMap::GetSingleton()) action = map->GetUserEventName(id, device);
            }
            const bool evade = evadeKey >= 0 && code == evadeKey;
            if (Settings::castTiming && key->IsDown() && player &&
                (action.starts_with("Hotkey") || (window.serial && (code == powerKey || action == "Right Attack/Block")))) {
                logger::info("[输入判据] 快捷槽 {} 可用 {} 空中 {} 本发 {}", action.starts_with("Hotkey"),
                             HookHotkey::Ready(player), HookPull::IsInAir(), window.serial);
            }
            if (HookHotkey::Button(player, key, code, action, evade || code == powerKey)) return true;
            if (!key->IsDown()) return false;
            if (evade || action == "Ready Weapon") closed = true;
            if (attack.serial && (evade || action == "Ready Weapon" || action == "Jump" ||
                action == "Left Attack/Block" || action.starts_with("Hotkey"))) aborted = true;
            return Request(player, code, action);
        }

        struct Sink final : RE::BSTEventSink<RE::InputEvent*>
        {
            RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* list,
                RE::BSTEventSource<RE::InputEvent*>*) override
            {
                if (!list || !*list) return RE::BSEventNotifyControl::kContinue;
                auto* player = Player::GetSingleton();
                if (Settings::castTiming) {
                    static bool confirmed = false;
                    if (!confirmed && player && player->AsActorState()->IsWeaponDrawn()) {
                        confirmed = true;
                        logger::info("[输入判据] 已收到游戏事件队列");
                        spdlog::default_logger()->flush();
                    }
                }
                for (auto* e = *list; e; e = e->next) {
                    auto* key = e->AsButtonEvent();
                    if (!key || !Process(player, key)) continue;
                    // 只清掉本键映射，保留队列中的其他按键、镜头和事件所有权。
                    key->SetUserEvent(RE::BSFixedString());
                    key->device = Device::kKeyboard;
                    key->SetIDCode(0);
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        } sink;

        void UpdateAttack()
        {
            if (!attack.serial) return;
            if (aborted || attack.serial != HookAim::CurrentSerial() || Clock::now() - attack.at > 350ms) {
                if (Settings::hookLog) logger::info("[冲刺派生 #{}] 未收到接管，放弃", attack.serial);
                attack = {};
            } else if (!attack.sent) {
                auto* player = Player::GetSingleton();
                auto* weapon = player ? player->GetEquippedObject(false) : nullptr;
                auto* process = player ? player->GetActorRuntimeData().currentProcess : nullptr;
                if (!process || !weapon || weapon->GetFormID() != attack.weapon ||
                    !HookHotkey::Ready(player) || HookPull::IsInAir() ||
                    !player->AsMagicTarget()->HasMagicEffect(marker) ||
                    HookContact::Interrupted(attack.serial)) {
                    attack = {};
                    return;
                }
                if (++attack.frames < 2) return;
                attack.sent = true;
                takeover = false;
                const auto action = attack.power ? RE::DEFAULT_OBJECT::kActionRightPowerAttack :
                                                   RE::DEFAULT_OBJECT::kActionRightAttack;
                const bool ok = process->SetupSpecialIdle(player, action, attack.idle, true, false, nullptr);
                if (Settings::hookLog) logger::info("[冲刺派生 #{}] {} 攻击请求 {}",
                    attack.serial, attack.idle->animEventName.c_str(), ok);
            } else if (takeover.exchange(false)) {
                HookPull::End("冲刺派生");
                HookFacing::YieldToAttack();
                if (Settings::hookLog) logger::info("[冲刺派生 #{}] 进入攻击，耗时 {} ms", attack.serial,
                    std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - attack.at).count());
                attack = {};
            }
        }
    }

    void Install(RE::TESDataHandler* data)
    {
        HookHotkey::Load(data);
        bfco = data->LookupModByName("SCSI-ACTbfco-Main.esp") != nullptr;
        marker = data->LookupForm<RE::EffectSetting>(0xB20, Settings::plugin);
        logger::info("[钩爪] BFCO {}，派生标记 {}", bfco, !!marker);
    }

    void Listen()
    {
        // 存档就绪后登记，此时引擎与动作框架都已构造各自的按键监听。
        auto* input = RE::BSInputDeviceManager::GetSingleton();
        if (input) input->PrependEventSink(&sink);
        logger::info("[钩爪] 原生按键监听 {}", !!input);
    }

    void ClearWindow()
    {
        window = {};
        closed = opened = false;
        Attached(false);
    }

    void Ground(std::uint32_t serial, bool locked, bool enemy)
    {
        window = { serial, locked, enemy, false, false, Clock::now() };
    }

    // 动画线程只发信号。图变量、菜单与输入在主线程处理。
    void Event(std::string_view tag)
    {
        if (tag == "NWS_HookBranchOpen") opened = true;
        if (tag == "Bfco_AttackStartFX" || tag == "BFCO_AttackNorStart" || tag == "weaponSwing")
            takeover = true;
        const bool cancel = tag == "staggerStart" || tag.find("StaggerInitiateOpen") != tag.npos ||
            tag == "TKDodgeForward" || tag == "TKDodgeBack" || tag == "TKDodgeLeft" || tag == "TKDodgeRight" ||
            tag == "weaponSheathe" || tag == "JumpFall" || tag == "NWS_HookJumpGo";
        if (cancel) {
            aborted = true;
            HookHotkey::Interrupt();
        }
        if (cancel || tag == "NWS_HookBranchClose" || tag == "attackStop" ||
            tag == "ADTF_Reapply_attackStart" || tag == "ADTF_Reapply_attackPowerStartInPlace")
            closed = true;
    }

    void Tick()
    {
        HookHotkey::Tick();
        UpdateAttack();
        if (!window.serial) return;
        HookAim::Shot shot;
        if (closed || !HookAim::Get(shot) || shot.serial != window.serial ||
            HookContact::Interrupted(shot.serial) || Clock::now() - window.from > 3200ms) return ClearWindow();
        if (!window.ready && !window.enemy && shot.hit &&
            (!window.locked || HookContact::Confirmed(window.serial))) {
            Attached(true);
            window.ready = attached;
        }
        if (!window.opened && opened.exchange(false)) {
            window.opened = true;
            if (Settings::hookLog) logger::info("[冲刺派生 #{}] 已开窗，跳跃许可 {}", window.serial, attached);
        }
    }

    void Reset()
    {
        window = {};
        attack = {};
        opened = closed = takeover = aborted = false;
        attached = false;
        consuming = -1;
        HookHotkey::Reset();
        powerKey = static_cast<int>(GetPrivateProfileIntA("Controls", "iKeyAttackPowerNUM", -1,
            "Data\\MCM\\Settings\\SCSI-ACTbfco-Main.ini"));
        evadeKey = static_cast<int>(GetPrivateProfileIntA("Main", "DodgeHotkey", -1,
            "Data\\SKSE\\Plugins\\TK Dodge RE.ini"));
        if (Settings::hookLog) logger::info("[钩爪] 侧键 {}，闪避 {}", powerKey, evadeKey);
    }
}
