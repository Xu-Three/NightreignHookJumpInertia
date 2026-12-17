// 用可变效果列表和延迟任务，在无游戏进程时核对真正的 CastSwitch.cpp。
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <mutex>
using namespace std::literals;
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace Settings {
    unsigned markerID=0xB08;
    std::string plugin="NightreignWylderSkills.esp";
    bool hookLog=false,pileLog=false;
}
namespace logger {void warn(auto...){assert(false);} void info(auto...){}}
namespace HookAim {
    int count{}; void YieldToPile(){++count;}
    struct Shot{std::chrono::steady_clock::time_point start{};unsigned serial{};bool fired{};float back{};};
    bool Get(Shot&){return false;}
}
namespace HookContact {bool Interrupted(unsigned){return false;}}
namespace CastSwitch {float OpeningDelay();}
namespace HookFacing {int count{}; void YieldToPile(){++count;}}
namespace HookPull {int count{}; void End(const char*){++count;}}
namespace SKSE {
    std::vector<std::function<void()>> pending;
    struct Tasks {void AddTask(auto cb){pending.emplace_back(cb);}};
    Tasks* GetTaskInterface(){static Tasks t;return &t;}
    void Run(){for(auto& cb : pending)cb();pending.clear();}
}
namespace RE {
    using FormID=unsigned;
    constexpr FormID mod=0xFE230000;
    struct EffectSetting {FormID id;FormID GetFormID(){return id;}};
    struct ActiveEffect;
    std::vector<ActiveEffect*> list;
    struct ActiveEffect {
        EffectSetting base;
        enum class Flag{kInactive,kDispelled};
        struct Flags{
            bool inactive{},dispelled{};
            bool any(Flag f){return f==Flag::kInactive?inactive:dispelled;}
        } flags;
        float elapsedSeconds{};
        EffectSetting* GetBaseObject();
        void Dispel(bool now){assert(now && std::erase(list,this)==1);}
    };
    struct PlayerCharacter {
        bool IsDead(){return false;}
        bool IsAttacking(){return false;}
        static PlayerCharacter* GetSingleton(){static PlayerCharacter player;return &player;}
        auto* AsMagicTarget(){return this;}
        auto* GetActiveEffectList(){return &list;}
    };
    struct ControlMap {
        enum class UEFlag{kPOVSwitch};
        bool enabled=true;
        static ControlMap* GetSingleton(){static ControlMap c;return &c;}
        bool IsPOVSwitchControlsEnabled(){return enabled;}
        void ToggleControls(UEFlag,bool on,bool){enabled=on;}
    };
    struct PlayerCamera {
        static PlayerCamera* GetSingleton(){static PlayerCamera c;return &c;}
        bool IsInThirdPerson(){return true;}
    };
    struct MainMenu{static constexpr auto MENU_NAME="main";};
    struct UI {
        static UI* GetSingleton(){static UI ui;return &ui;}
        bool IsMenuOpen(const char*){return false;}
        bool GameIsPaused(){return false;}
    };
    float GetSecondsSinceLastFrame(){return .016f;}
    struct TESDataHandler {
        static TESDataHandler* GetSingleton(){static TESDataHandler h;return &h;}
        template<class T> T* LookupForm(FormID id,const std::string& file){
            assert(file==Settings::plugin);
            static std::map<FormID,T> base;
            base[id].id=mod+id;
            return &base[id];
        }
    };
    EffectSetting* ActiveEffect::GetBaseObject(){
        return TESDataHandler::GetSingleton()->LookupForm<EffectSetting>(base.id-mod,Settings::plugin);
    }
    struct ScriptEventSourceHolder {
        static ScriptEventSourceHolder* GetSingleton(){static ScriptEventSourceHolder h;return &h;}
        template<class T>void AddEventSink(auto*){}
    };
    struct Ref {PlayerCharacter* ptr;auto get()const{return ptr;}};
    struct TESMagicEffectApplyEvent {Ref target;FormID magicEffect;};
    enum class BSEventNotifyControl {kContinue};
    template<class T>struct BSTEventSource{};
    template<class T>struct BSTEventSink{virtual BSEventNotifyControl ProcessEvent(const T*,BSTEventSource<T>*)=0;};
}
#include "switch_impl.inl"

int main(){
    using namespace RE;
    using namespace CastSwitch;
    Install();
    auto fire=[](unsigned id, PlayerCharacter* target=PlayerCharacter::GetSingleton()){
        TESMagicEffectApplyEvent e{{target},id};
        assert(sink.ProcessEvent(&e,nullptr)==BSEventNotifyControl::kContinue);
    };
    PlayerCharacter other;
    sink.ProcessEvent(nullptr,nullptr);
    fire(mod+0x801,&other);
    fire(mod+0xB08,nullptr);
    fire(mod+0x8A9); fire(mod+0xB5A); fire(mod+0x807); fire(mod+0xB07);
    fire(0xFE500801); fire(0);
    assert(SKSE::pending.empty() && OpeningDelay()==0 && TakeoffDelay()==0);
    fire(mod+0xB08);
    assert(OpeningDelay()>0 && OpeningDelay()<=.26f && TakeoffDelay()==0);
    fire(mod+0xB3A);
    assert(SKSE::pending.size()==1 && OpeningDelay()>.33f && OpeningDelay()<=.61f);
    assert(TakeoffDelay()>0 && TakeoffDelay()<=.33f && TakeoffDelay()<OpeningDelay());
    // 分别在交回下落的 535、556 ms 复现两次 8A8。取同一开播点的剩余时间。
    for(int elapsed:{535,556,610,880}){
        const auto now=Clock::now();
        takeoff=now+330ms-std::chrono::milliseconds(elapsed);
        ready=now+610ms-std::chrono::milliseconds(elapsed);
        float delay=TakeoffDelay();
        if(elapsed<610)assert(delay>0 && delay<=.076f && delay>=OpeningDelay());
        else assert(delay==0);
    }
    fire(mod+0xB08);
    assert(TakeoffDelay()==0 && OpeningDelay()>0);
    fire(mod+0xB3A);
    Reset(); SKSE::Run();
    assert(OpeningDelay()==0 && TakeoffDelay()==0);

    // 同低位异插件、冷却两档、钩爪跳、爆炸和地火记录都不属于待收起的效果。
    std::vector<ActiveEffect> keep;
    for(auto id:{0xB58u,0xB59u,0xB3Au,0x8F0u,0x8ADu,0xB5Fu})keep.push_back({{mod+id}});
    keep.push_back({0xFE500808u}); keep.push_back({0xFE500B08u});
    std::vector<ActiveEffect*> same{nullptr};
    for(auto& ae:keep)same.push_back(&ae);
    ActiveEffect a{mod+0xB08},b{mod+0x808};
    list={&a,&b};
    fire(a.base.id); Reset(); SKSE::Run();
    assert(list.size()==2);
    fire(a.base.id); fire(mod+0x801);
    assert(list.size()==2);
    SKSE::Run();
    assert(list.size()==1 && list.front()==&b && HookAim::count==1);
    list={&a,&b};
    fire(mod+0x802); fire(a.base.id); SKSE::Run();
    assert(list.size()==1 && list.front()==&a && HookAim::count==1);
    ActiveEffect air{mod+0x817},cd{mod+0x8A0};
    int lock=1,stop=1;
    for(auto trigger:triggers){
        for(auto selected:{false,true}){
            list=same;
            if(trigger!=mod+0xB08)list.push_back(&b);
            if(trigger==mod+0x803)list.push_back(&air);
            const auto expected=list;
            std::vector<ActiveEffect> old;
            if(selected){
                if(trigger==mod+0xB08){for(auto id:pile)old.push_back({{id}});}
                else {for(auto id:hook)old.push_back({{id}});}
                old.push_back(old.front());
                for(auto& ae:old)list.push_back(&ae);
                if(trigger!=mod+0xB08)++lock;
                if(trigger==mod+0x801 || trigger==mod+0x802)++stop;
            }
            fire(trigger); SKSE::Run();
            assert(list==expected && HookAim::count==lock && HookFacing::count==lock && HookPull::count==stop);
        }
    }
    auto cast=[&](){
        for(unsigned id:{0x801,0x802,0x803}) fire(mod+id);
        SKSE::Run();
    };
    for(int i=0;i<4;++i){
        list={&a,&b,&air};
        air.flags={i==1,i==2};air.elapsedSeconds=i==3?.6f:0.f;
        cast();
        ++lock;if(i)++stop;
        assert(HookAim::count==lock && HookPull::count==stop);
        TickView();assert(!ControlMap::GetSingleton()->enabled);
        ConfirmAirBlast();assert(TakeAirPile() && !TakeAirPile() && ControlMap::GetSingleton()->enabled);
    }
    air.flags={};air.elapsedSeconds=0.f;
    b.flags.inactive=true;list={&a,&b,&air};cast();
    assert(list.size()==1 && list.front()==&a && HookAim::count==lock);
    b.flags.inactive=false;list={&a,&b,&air,&cd};cast();
    assert(list.size()==3 && list.front()==&a && list.back()==&cd && HookPull::count==stop);
    TickView();assert(ControlMap::GetSingleton()->enabled);
    std::puts("SWITCH_PASS triggers=4 reload=ok ordering=ok costs=preserved");
}
