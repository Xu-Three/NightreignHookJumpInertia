#include <cassert>
#include <chrono>
#include <string>
#include <string_view>
#include <vector>
#include <mutex>
#include <cstdint>
#include <array>
#include <cstdio>
using namespace std::literals;
namespace Settings {bool fastPile=true,castTiming=false,pileLog=false;unsigned airMarkID=0xB3A;std::string plugin;}
namespace logger {int messages=0;void info(auto...){++messages;}void warn(auto...){assert(false);}}
namespace spdlog {struct Log{void flush(){}}; Log* default_logger(){static Log l;return &l;}}
namespace CastSwitch {float opening=0.f;float OpeningDelay(){return opening;}float TakeoffDelay(){return .11f;}}
namespace HookAim{
    struct Shot {std::chrono::steady_clock::time_point cast{},start{};unsigned serial=0;bool fired=false,fallback=false;};
    Shot current;
    bool Get(Shot& x){x=current;return x.serial!=0;}
}
namespace RE {
    using BSFixedString=std::string;
    using FormID=uint32_t;
    struct StaticFunctionTag{};
    struct SpellItem{};
    struct EffectSetting{};
    struct PlayerCamera{
        bool first=false;
        static PlayerCamera* GetSingleton(){static PlayerCamera camera;return &camera;}
        bool IsInFirstPerson(){return first;}
    };
    enum class hkpCharacterStateType {kGround,kJumping,kInAir};
    struct Controller {struct Context{hkpCharacterStateType currentState{};} context;};
    struct Actor{
        std::vector<std::string> events;
        void NotifyAnimationGraph(const std::string& name){events.push_back(name);}
    };
    struct PlayerCharacter: Actor{
        Controller controller;
        bool jump=false;
        auto* GetCharController(){return &controller;}
        auto* AsMagicTarget(){return this;}
        bool HasMagicEffect(EffectSetting* e){return e && jump;}
        static PlayerCharacter* GetSingleton(){static PlayerCharacter p;return &p;}
        void AddAnimationGraphEventSink(auto*){}
    };
    struct Form{FormID id{}; FormID GetFormID(){return id;}};
    struct TESDataHandler {
        static TESDataHandler* GetSingleton(){static TESDataHandler h;return &h;}
        Form* LookupForm(FormID id,const std::string&){static Form f;f.id=id;return &f;}
        template<class T>T* LookupForm(FormID id,const std::string&){
            assert(id==0x818 || id==Settings::airMarkID);
            static T f;return &f;
        }
    };
    struct ScriptEventSourceHolder{
        static ScriptEventSourceHolder* GetSingleton(){static ScriptEventSourceHolder h;return &h;}
        template<class T>void AddEventSink(auto*){}
    };
    struct Ref{Actor* p;Actor* get()const{return p;}};
    struct TESEquipEvent {Ref actor;FormID baseObject;bool equipped;};
    struct TESMagicEffectApplyEvent {Ref target;FormID magicEffect;};
    struct BSAnimationGraphEvent{std::string tag;};
    enum class BSEventNotifyControl{kContinue};
    template<class T>struct BSTEventSource{};
    template<class T>struct BSTEventSink{virtual BSEventNotifyControl ProcessEvent(const T*,BSTEventSource<T>*)=0;};
    namespace BSScript {struct IVirtualMachine{
        unsigned stops=0,blast=0,delay=0,takeoff=0,view=0,choose=0;
        void RegisterFunction(std::string_view name,std::string_view cls,bool(*fn)(StaticFunctionTag*),bool tasklet){
            assert(name=="IsFirstPerson" && cls=="NWSPileNative" && fn && !tasklet);++view;
        }
        void RegisterFunction(std::string_view name,std::string_view cls,SpellItem*(*fn)(StaticFunctionTag*,SpellItem*),bool tasklet){
            assert(name=="SelectPileTrigger" && cls=="NWSPileNative" && fn && !tasklet);++choose;
        }
        void RegisterFunction(std::string_view name,std::string_view cls,float(*fn)(StaticFunctionTag*),bool tasklet){
            assert(cls=="NWSPileNative" && fn);
            if(name=="TakeoffDelay"){assert(tasklet && fn(nullptr)==.11f);++takeoff;return;}
            assert(name=="OpeningDelay" && !tasklet);
            ++delay;
        }
        void RegisterFunction(std::string_view name,std::string_view cls,bool(*fn)(StaticFunctionTag*,Actor*,SpellItem*),bool tasklet){
            assert(name=="CastBlast" && cls=="NWSPileNative" && fn && !tasklet);
            ++blast;
        }
        void RegisterFunction(std::string_view name,std::string_view cls,bool(*fn)(StaticFunctionTag*,Actor*),bool tasklet){
            assert(name=="SendStops" && cls=="NWSPileNative" && fn && !tasklet);
            ++stops;
        }
    };}
}
namespace PileOrigin {
    bool Cast(RE::StaticFunctionTag*, RE::Actor*, RE::SpellItem*){return true;}
}
#include "timing_impl.inl"

int main(){
    using namespace CastTiming;
    RE::BSScript::IVirtualMachine vm;
    assert(!Register(nullptr) && Register(&vm));
    assert(vm.stops==1 && vm.blast==1 && vm.delay==1 && vm.takeoff==1 && vm.view==1 && vm.choose==1);
    RE::Actor other;
    auto* p=RE::PlayerCharacter::GetSingleton();
    RE::SpellItem regular;
    auto* camera=RE::PlayerCamera::GetSingleton();
    using State=RE::hkpCharacterStateType;
    for(bool first:{true,false})for(bool marked:{true,false})for(auto state:{State::kGround,State::kJumping,State::kInAir}){
        camera->first=first;p->jump=marked;p->controller.context.currentState=state;
        auto* spell=SelectPileTrigger(nullptr,&regular);
        if(first)assert(!spell);
        else if(!marked || state==State::kGround)assert(spell==&regular);
        else assert(spell && spell!=&regular);
    }
    assert(!SendStops(nullptr,&other)&&!SendStops(nullptr,nullptr));
    Settings::fastPile=false;
    assert(!SendStops(nullptr,p) && p->events.empty());
    Settings::fastPile=true;
    CastSwitch::opening=.14f;
    assert(OpeningDelay(nullptr)==.14f);
    assert(!SendStops(nullptr,p) && p->events.empty());
    CastSwitch::opening=0.f;
    assert(SendStops(nullptr,p));
    assert(p->events==std::vector<std::string>({"TkDodgeStop","MCO_DodgeStop","attackstop","idlestop","blockStop","blockHitStop","idlestop","BfcoJumpStop"}));
    Settings::castTiming=true;
    Install(); OnLoad();
    for(unsigned k=0;k<3;++k){
        RE::TESEquipEvent equip{{p},0x800,true};
        RE::TESMagicEffectApplyEvent effect{{&other},0x807},art{{p},0x809+k};
        RE::BSAnimationGraphEvent clip{"Collision_AttackStart"};
        monitor.ProcessEvent(&equip,nullptr);
        monitor.ProcessEvent(&effect,nullptr);
        assert(pile.mode==-1);
        effect.target.p=p;
        monitor.ProcessEvent(&effect,nullptr);
        auto since=pile.effect;
        for(unsigned id:{0x801,0x802,0x803,0x807}){
            effect.magicEffect=id;monitor.ProcessEvent(&effect,nullptr);
        }
        assert(pile.mode==-1 && pile.effect==since && Ms(pile.equip,pile.effect)>=0);
        if(k!=2)assert(SendStops(nullptr,p));
        monitor.ProcessEvent(&clip,nullptr);
        monitor.ProcessEvent(&art,nullptr);
        assert(pile.mode==int(k));
        assert(Ms(pile.effect,pile.art)>=0 && Ms(pile.effect,pile.clip)>=0);
        assert((pile.stops==Time{})==(k==2));
        int before=logger::messages;
        Tick();assert(logger::messages==before);
        pile.effect-=2s;Tick();Tick();
        assert(pile.mode==-1 && logger::messages==before+1);
    }
    int before=logger::messages;
    RE::TESEquipEvent denied{{p},0x800,true};
    RE::TESMagicEffectApplyEvent reload{{p},0x807};
    monitor.ProcessEvent(&denied,nullptr);monitor.ProcessEvent(&reload,nullptr);
    pile.effect-=2s;Tick();
    assert(pile.effect==Time{} && logger::messages==before);
    RE::TESEquipEvent equip{{p},0xB00,true};
    monitor.ProcessEvent(&equip,nullptr);
    HookAim::current={Clock::now(),Clock::now(),1,true,false};
    Tick();Tick();assert(logger::messages==before+1);
    HookAim::current.serial=2;HookAim::current.fallback=true;
    Tick();Tick();assert(logger::messages==before+2);
    assert(Ms({},Clock::now())==-1 && Ms(Clock::now()-6s,Clock::now())==-1);
    OnLoad();assert(!reported&&pile.mode==-1);
    puts("TIMING_PASS branches=3 stops=8 fallback=ok hook=ok");
}
