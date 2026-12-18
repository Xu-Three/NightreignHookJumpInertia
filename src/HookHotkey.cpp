#include "HookHotkey.h"
#include "HookAim.h"
#include "HookPull.h"
#include "HookSight.h"
#include "Settings.h"

namespace HookHotkey
{
    namespace
    {
        using HookAim::Clock;
        using Player = RE::PlayerCharacter;
        struct Forms
        {
            RE::TESObjectARMO* token{};
            RE::AlchemyItem* cost{};
            RE::EffectSetting *cooldown{}, *opportunity{};
            RE::SpellItem *art{}, *fire{}, *first{}, *second{}, *empty{}, *blocked{};
        } forms;

        struct Hold
        {
            int code = -1;
            int slot = -1;
            Clock::time_point start{};
            bool aiming{};
            bool free{};
            std::uint32_t prior{};
        } hold;

        std::atomic<bool> interrupt{};
        int suppressed = -1;
        Clock::time_point last{};
        unsigned waitFrames{};

        // 只保留引擎模型库的原型。按下不挂特效、不取玩家骨架、不启动机械动画。
        // 首帧从主循环预读，不在按键队列做磁盘访问。松开给正常挂接留出时间。
        struct Models
        {
            RE::NiPointer<RE::NiNode> launcher, grapple;
            Clock::time_point until{};
            bool tried{};

            void Prepare()
            {
                if (tried || !Settings::hookPuppet) return;
                tried = true;
                const auto before = Clock::now();
                const RE::BSModelDB::DBTraits::ArgsType args{};
                RE::BSModelDB::Demand("RuneMagic\\NWSHookLauncherGround.nif", launcher, args);
                RE::BSModelDB::Demand("RuneMagic\\NWSHookGrappleGround.nif", grapple, args);
                if (Settings::hookLog) logger::info("[预瞄] 预读机械 {}/{}，耗时 {:.2f} ms", !!launcher, !!grapple,
                    std::chrono::duration<float, std::milli>(Clock::now() - before).count());
            }
        } models;

        bool Valid(int slot, Player* player)
        {
            if (slot < 0 || slot >= 8 || !forms.token) return false;
            auto* spells = RE::MagicFavorites::GetSingleton();
            if (spells && static_cast<std::uint32_t>(slot) < spells->hotkeys.size() && spells->hotkeys[slot])
                return spells->hotkeys[slot] == forms.token;
            auto* inv = player->GetInventoryChanges(true);
            if (!inv || !inv->entryList) return false;
            for (auto* entry : *inv->entryList) {
                if (!entry || entry->object != forms.token || !entry->extraLists) continue;
                for (auto* list : *entry->extraLists) {
                    auto* h = list ? list->GetByType<RE::ExtraHotkey>() : nullptr;
                    if (h && static_cast<int>(*h->hotkey) == slot) return true;
                }
            }
            return false;
        }

        int Slot(RE::ButtonEvent* key, std::string_view action)
        {
            if (action.size() == 7 && action.starts_with("Hotkey") && action[6] >= '1' && action[6] <= '8')
                return action[6] - '1';
            auto* map = RE::ControlMap::GetSingleton();
            if (!map || key->GetIDCode() >= 255) return -1;
            constexpr std::array names{ "Hotkey1", "Hotkey2", "Hotkey3", "Hotkey4", "Hotkey5", "Hotkey6", "Hotkey7", "Hotkey8" };
            for (int i = 0; i < 8; ++i)
                if (map->GetMappedKey(names[i], key->GetDevice()) == key->GetIDCode()) return i;
            return -1;
        }

        RE::SpellItem* Payment(Player* player)
        {
            auto* mt = player->AsMagicTarget();
            if (!mt) return nullptr;
            if (mt->HasMagicEffect(forms.cooldown))
                return mt->HasMagicEffect(forms.opportunity) ? forms.second : forms.blocked;
            auto* inv = player->GetInventoryChanges(true);
            if (!inv || inv->GetCount(forms.cost, [](const RE::InventoryEntryData*) { return true; }) < 1)
                return forms.empty;
            return forms.first;
        }

        void Cancel(const char* why)
        {
            if (hold.code < 0) return;
            waitFrames = 0;
            const bool aiming = hold.aiming;
            models = {};
            hold = {};
            if (aiming) HookSight::Reset();
            if (Settings::hookLog) logger::info("[预瞄] 取消，{}", why);
        }

        void Fire(Player* player)
        {
            if (!Ready(player) || interrupt || !Valid(hold.slot, player) || hold.prior != HookAim::CurrentSerial())
                return Cancel("状态改变");
            const auto now = Clock::now();
            auto* pay = Payment(player);
            // 预瞄从免费机会开始时，过期不自动改成付费首发。
            if (!pay || (hold.free && pay != forms.second) || now - last < 500ms)
                return Cancel("追加过期或连按");
            auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant);
            if (!caster) return Cancel("施法器不可用");
            // 追加与第一发同为冲刺重击。先退出旧状态，否则 PlayIdle 会被同一状态吞掉。
            if (pay == forms.second && !waitFrames && hold.prior && now - last < 3200ms) {
                waitFrames = 1;
                player->NotifyAnimationGraph(RE::BSFixedString("attackStop"));
                return;
            }
            waitFrames = 0;
            models.until = now + 350ms;
            const auto h = hold;
            hold = {};
            auto sight = h.aiming ? HookSight::End() : HookAim::Shot{};
            if (Settings::hookLog) logger::info("[预瞄] 松开槽 {}，按住 {} ms，{}，{}",
                h.slot + 1, std::chrono::duration_cast<std::chrono::milliseconds>(now - h.start).count(),
                h.aiming ? "瞄准" : "快发", pay == forms.second ? "追加" : pay == forms.first ? "首发" : "拒绝");
            auto cast = [&](RE::SpellItem* spell) {
                caster->CastSpellImmediate(spell, false, player, 1.f, false, 0.f, player);
            };
            if (pay == forms.first || pay == forms.second) {
                last = now;
                cast(forms.art);
                HookAim::SightNext(std::move(sight));
                cast(forms.fire);
                HookAim::ResolveHotkey(h.prior);
            }
            cast(pay);
        }
    }

    bool Ready(Player* player)
    {
        auto* camera = RE::PlayerCamera::GetSingleton();
        auto* map = RE::ControlMap::GetSingleton();
        auto* ui = RE::UI::GetSingleton();
        // 1.5.97 与较新运行库的 ActorState 位置不同。通过 CommonLib 的版本适配入口读取。
        const auto* state = player ? player->AsActorState() : nullptr;
        return state && state->GetWeaponState() == RE::WEAPON_STATE::kDrawn && !player->IsDead() && !player->IsStaggering() &&
            !player->IsInKillMove() && !state->IsSwimming() && !player->IsOnMount() &&
            camera && camera->IsInThirdPerson() && map && map->IsFightingControlsEnabled() &&
            ui && !ui->GameIsPaused() && !ui->IsItemMenuOpen() && !ui->IsModalMenuOpen() &&
            !ui->IsMenuOpen(RE::Console::MENU_NAME) && !ui->IsMenuOpen(RE::FavoritesMenu::MENU_NAME);
    }

    bool Button(Player* player, RE::ButtonEvent* key, int code, std::string_view action, bool cancel)
    {
        if (code == suppressed && !key->IsDown()) {
            if (!key->IsPressed()) {
                suppressed = -1;
                if (hold.code == code) Fire(player);
            }
            return true;
        }
        if (!key->IsDown() || !forms.token) return false;
        if (code == suppressed) suppressed = -1;
        if (hold.code >= 0 && (cancel || action == "Ready Weapon" || action == "Jump" ||
                action == "Left Attack/Block" || action == "Right Attack/Block" || action.starts_with("Hotkey")))
            Cancel("换动作");
        if (hold.code >= 0 || HookPull::IsInAir() || !player) return false;
        const int slot = Slot(key, action);
        if (slot < 0) return false;
        const bool ready = Ready(player);
        const bool bound = ready && Valid(slot, player);
        if (Settings::castTiming) {
            auto* ui = RE::UI::GetSingleton();
            auto* map = RE::ControlMap::GetSingleton();
            auto* cam = RE::PlayerCamera::GetSingleton();
            logger::info("[快捷判据] 槽 {} 拔刀 {} 三人称 {} 战斗键 {} 菜单 {}/{}/{} 可用 {} 咒物 {}",
                slot + 1, player->AsActorState()->IsWeaponDrawn(), cam && cam->IsInThirdPerson(), map && map->IsFightingControlsEnabled(),
                ui && ui->GameIsPaused(), ui && ui->IsItemMenuOpen(), ui && ui->IsModalMenuOpen(), ready, bound);
            spdlog::default_logger()->flush();
        }
        if (!bound) return false;
        auto* pay = Payment(player);
        // 无可用次数、缺点和空中沿用令牌即时处理，保持原提示和空中输入时机。
        if (pay != forms.first && pay != forms.second) {
            if (Settings::castTiming) logger::info("[快捷判据] 走令牌，点数不足 {} 冷却 {}", pay == forms.empty, pay == forms.blocked);
            return false;
        }
        interrupt = false;
        hold = { code, slot, Clock::now(), false, pay == forms.second, HookAim::CurrentSerial() };
        suppressed = code;
        HookSight::Prepare();
        if (Settings::hookLog) logger::info("[预瞄] 按下槽 {} 键 {}", slot + 1, code);
        return true;
    }

    void Interrupt() { interrupt = true; }

    void Tick()
    {
        if (hold.code < 0) {
            if (models.tried && Clock::now() >= models.until) models = {};
            return;
        }
        auto* player = Player::GetSingleton();
        if (interrupt || !Ready(player) || hold.prior != HookAim::CurrentSerial() || HookPull::IsInAir())
            return Cancel("中断");
        if (waitFrames) {
            if (++waitFrames >= 3) Fire(player);
            return;
        }
        models.Prepare();
        const auto elapsed = Clock::now() - hold.start;
        if (elapsed < 155ms) return;
        if (!hold.aiming) {
            hold.aiming = true;
            HookSight::Start();
        }
        HookSight::Draw(player);
    }

    void Reset()
    {
        interrupt = false;
        hold = {};
        last = {};
        models = {};
        waitFrames = 0;
        suppressed = -1;
        HookSight::Reset();
    }

    void Load(RE::TESDataHandler* data)
    {
        auto spell = [&](RE::FormID id) { return data->LookupForm<RE::SpellItem>(id, Settings::plugin); };
        forms = { data->LookupForm<RE::TESObjectARMO>(0xB00, Settings::plugin),
            data->LookupForm<RE::AlchemyItem>(0xB68, "EldenSkyrim.esp"),
            data->LookupForm<RE::EffectSetting>(Settings::cooldown1ID, Settings::plugin),
            data->LookupForm<RE::EffectSetting>(Settings::cooldown2ID, Settings::plugin),
            spell(0xB14), spell(0xB10), spell(0xB5D), spell(0xB5E), spell(0xB64), spell(0xB5C) };
        if (!forms.token || !forms.cost || !forms.cooldown || !forms.opportunity || !forms.art ||
            !forms.fire || !forms.first || !forms.second || !forms.empty || !forms.blocked) {
            forms = {};
            logger::warn("[预瞄] 记录不全，保留原始快捷键");
        }
    }
}
