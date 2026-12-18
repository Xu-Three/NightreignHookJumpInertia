#include "HookHotkey.h"
#include "CastSwitch.h"
#include "HookAim.h"
#include "HookPull.h"
#include "HookSight.h"
#include "Settings.h"
#include <utility>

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
            RE::SpellItem* direct{};
            RE::TESIdleForm* idle{};
            RE::EffectSetting* marker{};
        } forms;

        // 只在本线程快捷施法期间接收一次 B08。装备入口和后续施放都不能继承这次请求。
        struct Delivery
        {
            bool open{};
            std::uint32_t serial{};
        };
        thread_local Delivery delivery;

        bool Matches(RE::SpellItem* fast)
        {
            if (!fast || !forms.idle || !forms.marker || fast->effects.size() != 4 ||
                forms.fire->effects.size() != 5) return false;
            for (unsigned i = 0; i < 4; ++i) {
                const auto* a = fast->effects[i];
                const auto* b = forms.fire->effects[i];
                if (!a || !b || !a->baseEffect || a->baseEffect != b->baseEffect) return false;
            }
            return fast->effects[3]->baseEffect == forms.marker;
        }

        struct Hold
        {
            int code = -1;
            int slot = -1;
            Clock::time_point start{};
            bool aiming{};
            bool free{};
            std::uint32_t prior{};
            Clock::time_point released{};
            HookAim::Shot sight{};
            unsigned wait{};
            bool switching{}, sprint{};
        } hold;

        std::atomic<bool> interrupt{};
        int suppressed = -1;
        Clock::time_point last{};
        std::uint32_t branched{};
        struct PaymentDue
        {
            std::uint32_t serial{};
            RE::SpellItem* spell{};
        } pendingCost;

        // 仅持有引擎模型库的两个原型。读档时替换，不引用玩家骨架、控制器或活动特效。
        RE::NiPointer<RE::NiNode> launcher, grapple;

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
            const bool aiming = hold.aiming && !hold.wait;
            hold = {};
            if (aiming) HookSight::Reset();
            if (Settings::hookLog) logger::info("[预瞄] 取消，{}", why);
        }

        const RE::BGSAttackData* PreviousAttack(Player* player)
        {
            auto* process = player->GetActorRuntimeData().currentProcess;
            return process && process->high ? process->high->attackData.get() : nullptr;
        }

        void Fire(Player* player, bool resumed = false)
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
            // 旧攻击的 attackStop 可能晚于新剪辑开播，误关派生窗。同为冲刺重击时还会吞掉起手。
            // 只在松键后交接。此时不支付，也不再更新准心，等退出时复查本次按键与施放条件。
            if (!resumed) {
                hold.released = now;
                if (hold.aiming) hold.sight = HookSight::End();
            }
            const bool chain = pay == forms.second && hold.prior && now - last < 3200ms;
            auto* previous = forms.direct && (pay == forms.first || pay == forms.second) ? PreviousAttack(player) : nullptr;
            if (!resumed && (chain || previous)) {
                hold.wait = 1;
                // 钩爪和冲刺重击共用攻击记录。只有上一钩真正派生后，才把连发中的同名记录当重击。
                // 窗口已过或两钩间夹了普攻时仍检查当前攻击，不依赖付费与否。
                const bool power = previous && previous->event == std::string_view("attackPowerStart_Sprint");
                hold.switching = previous && !(chain && power && branched != hold.prior);
                const bool instant = hold.switching && !CastSwitch::PileActive(player);
                // 冲刺轻击退出中也会重播普通重击，实跑和钩爪派生后都可复现。
                hold.sprint = instant && (power || previous->event == std::string_view("attackStartSprint"));
                player->NotifyAnimationGraph(RE::BSFixedString(instant ? "PowerAttackStop" : "attackStop"));
                if (instant) player->NotifyAnimationGraph(RE::BSFixedString("IdleStop"));
                return;
            }
            auto h = std::exchange(hold, Hold{});
            if (Settings::hookLog) logger::info("[预瞄] 松开槽 {}，按住 {} ms，{}，{}",
                h.slot + 1, std::chrono::duration_cast<std::chrono::milliseconds>(h.released - h.start).count(),
                h.aiming ? "瞄准" : "快发", pay == forms.second ? "追加" : pay == forms.first ? "首发" : "拒绝");
            auto cast = [&](RE::SpellItem* spell) {
                caster->CastSpellImmediate(spell, false, player, 1.f, false, 0.f, player);
            };
            if (pay == forms.first || pay == forms.second) {
                last = now;
                cast(forms.art);
                HookAim::SightNext(std::move(h.sight));
                // 普通首发快起，交接和追加保留 B01。引擎接收 PlayIdle 并不保证切换了攻击。
                const bool direct = forms.direct && !resumed && pay == forms.first && !HookPull::IsInAir();
                if (forms.direct) {
                    delivery = { true, 0 };
                    cast(direct ? forms.direct : forms.fire);
                    const auto serial = delivery.serial;
                    delivery = {};
                    if (serial) {
                        if (Settings::hookLog && h.switching) {
                            if (h.sprint) logger::info("[换招起手 #{}] 冲刺攻击已退出，等待 {} ms", serial,
                                std::chrono::duration_cast<std::chrono::milliseconds>(now - h.released).count());
                            else logger::info("[换招起手 #{}] 旧攻击已退出，等待 {} 帧", serial, h.wait - 1);
                        }
                        pendingCost = { serial, pay };
                        HookAim::ResolveHotkey(serial, direct);
                    } else logger::warn("[预瞄] 未同步收到地面标记，本次不重复施法");
                    return;
                }
                cast(forms.fire);
            }
            cast(pay);
        }

        // 仅 BFCO 快捷键。主线程确认开播后再扣首发点数或消费追加机会，动画线程不施法。
        // 延迟标记、超时撤销、被其他招替换或读档均不得给下一发补扣。
        void PayStarted()
        {
            if (!pendingCost.serial) return;
            if (pendingCost.serial != HookAim::CurrentSerial()) {
                pendingCost = {};
                return;
            }
            HookAim::Shot shot;
            if (!HookAim::Get(shot) || shot.serial != pendingCost.serial || shot.fallback) return;
            auto* player = Player::GetSingleton();
            auto* caster = player ? player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant) : nullptr;
            if (!caster) return;
            auto* spell = pendingCost.spell;
            pendingCost = {};
            caster->CastSpellImmediate(spell, false, player, 1.f, false, 0.f, player);
            if (Settings::hookLog) logger::info("[{}结算 #{}] 已开播", spell == forms.first ? "首发" : "追加", shot.serial);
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
                if (hold.code == code && !hold.wait) Fire(player);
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
    void Branched(std::uint32_t serial) { branched = serial; }

    void Tick()
    {
        PayStarted();
        if (hold.code < 0) return;
        auto* player = Player::GetSingleton();
        if (interrupt || !Ready(player) || hold.prior != HookAim::CurrentSerial() || HookPull::IsInAir())
            return Cancel("中断");
        if (hold.wait) {
            if (++hold.wait < 3) return;
            if (hold.switching && PreviousAttack(player)) {
                if (hold.wait >= 7) Cancel("旧攻击未退出");
                return;
            }
            if (hold.sprint) {
                // 两种冲刺攻击共享进入重击的过渡。仅在这两种攻击切钩时让出选片时间。
                const auto gap = Clock::now() - hold.released;
                if (gap < 240ms) return;
                if (gap > 420ms) return Cancel("冲刺交接超时");
            }
            return Fire(player, true);
        }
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
        branched = 0;
        pendingCost = {};
        launcher = {};
        grapple = {};
        suppressed = -1;
        HookSight::Reset();
    }

    void PrepareModels()
    {
        if (!forms.token || !Settings::hookPuppet) return;
        // 每次短按临时读取会阻塞输入帧。利用读档阶段准备，长按、取消和连发共用。
        const auto before = Clock::now();
        const RE::BSModelDB::DBTraits::ArgsType args{};
        RE::BSModelDB::Demand("RuneMagic\\NWSHookLauncherGround.nif", launcher, args);
        RE::BSModelDB::Demand("RuneMagic\\NWSHookGrappleGround.nif", grapple, args);
        if (Settings::hookLog) logger::info("[预瞄] 预读机械 {}/{}，耗时 {:.2f} ms", !!launcher, !!grapple,
            std::chrono::duration<float, std::milli>(Clock::now() - before).count());
    }

    bool BindStart(std::uint32_t serial)
    {
        if (!delivery.open) return false;
        delivery = { false, serial };
        return true;
    }

    void Start(std::uint32_t serial)
    {
        auto* player = Player::GetSingleton();
        auto* process = player ? player->GetActorRuntimeData().currentProcess : nullptr;
        auto* mt = player ? player->AsMagicTarget() : nullptr;
        const bool allowed = forms.direct && process && mt && mt->HasMagicEffect(forms.marker) &&
            Ready(player) && forms.idle->CheckConditions(player, nullptr, false);
        const bool ok = allowed && HookAim::IsPending(serial) && process->PlayIdle(player, forms.idle, nullptr);
        if (Settings::hookLog || !ok) logger::info("[原生起手 #{}] 条件 {} 请求 {}", serial, allowed, ok);
    }

    void Load(RE::TESDataHandler* data, bool bfco)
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
            return;
        }
        if (!bfco || !GetModuleHandleA("BFCO.dll")) return;
        forms.idle = data->LookupForm<RE::TESIdleForm>(0xD7D, "EldenSkyrim_RimSkills.esp");
        forms.marker = data->LookupForm<RE::EffectSetting>(Settings::markerID, Settings::plugin);
        auto* fast = spell(0xBA4);
        if (Matches(fast)) forms.direct = fast;
        logger::info("[预瞄] BFCO 地面原生起手 {}", !!forms.direct);
    }
}
