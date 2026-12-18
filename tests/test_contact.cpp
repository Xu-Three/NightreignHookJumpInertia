// 用可控时钟重放爪头回执与位移。只替换引擎对象、Precision 接口和外部施法。
#include "geometry_stub.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
using namespace std::literals;
namespace logger { void info(auto...){ } void warn(auto...){ } }
namespace Settings {
    bool hookLog=false;
    float targetZOffset=40, targetMaxRange=1100, dragDuration=.3f, pullStopGap=50;
}
namespace SKSE { int GetPluginHandle(){return 1;} }
namespace HookAim {
    struct Clock {
        using time_point=std::chrono::steady_clock::time_point;
        using duration=std::chrono::steady_clock::duration;
        static inline time_point t{1s};
        static time_point now(){return t;}
    };
    struct Shot {
        std::uint32_t serial;float launch, release;
        Clock::time_point start{};
        float back=1.4f, tEnd=.16f;
        bool hit=true;
        RE::NiPoint3 anchor{0,900,40};
    };
}
bool GetModuleHandleA(const char*){return true;}

namespace RE {
    using FormID=std::uint32_t;
    using BSFixedString=std::string;
    struct HitData {
        enum class Flag { kBlocked };
        struct Flags { bool blocked{}; bool any(Flag)const{return blocked;} } flags;
    };
    struct PlayerCharacter;
    template<class T>struct NiPointer {
        T* p{};
        T* get()const{return p;}
        T* operator->()const{return p;}
        explicit operator bool()const{return p!=nullptr;}
        void reset(T* target=nullptr){p=target;}
    };
    struct SpellItem{};
    namespace MagicSystem { enum class CastingSource { kInstant }; }
    struct Body {struct Ref {const void* p; explicit operator bool()const{return p!=nullptr;}const void* get()const{return p;}} referencedObject;};
    struct Collider {Body* body; auto* AsBhkNiCollisionObject(){return this;}};
    struct NiAVObject {
        std::string name;
        NiTransform world;
        NiAVObject* GetObjectByName(const BSFixedString&){return nullptr;}
        Collider* collisionObject{};
        std::vector<NiAVObject*> children;
        auto* AsNode(){return this;}
        const auto& GetChildren()const{return children;}
    };
    struct PlayerCharacter;
    struct BSAnimationGraphEvent {std::string tag; PlayerCharacter* actor; std::string payload;};
    template<class T>struct BSTEventSource {
        std::vector<T> events;
        void SendEvent(const T* e);
    };
    struct Graph {
        PlayerCharacter* holder{};
        BSTEventSource<BSAnimationGraphEvent> sink;
        template<class T>auto* GetEventSource(){return &sink;}
    };
    struct Manager {
        std::size_t activeGraph=0;
        std::vector<Graph*> graphs;
        auto& GetRuntimeData(){return *this;}
    };
    using BSAnimationGraphManagerPtr=Manager*;
    struct PlayerCharacter {
        Manager mgr;
        FormID id{};
        bool blocking{}, dead{}, disabled{};
        int stuns{}, moves{};
        NiPoint3 pos{100,200,300};
        NiAVObject model{};
        bool IsDead(bool)const{return dead;}
        bool IsDisabled()const{return disabled;}
        auto* Get3D(){return &model;}
        int cell=1;
        int GetParentCell()const{return cell;}
        int GetWorldspace()const{return 0;}
        auto* GetMagicCaster(MagicSystem::CastingSource){return this;}
        void CastSpellImmediate(SpellItem*,bool,PlayerCharacter* target,float,bool,float,PlayerCharacter*){++target->stuns;}
        template<class T>T* As(){return this;}
        bool IsBlocking()const{return blocking;}
        NiPoint3 GetPosition()const{return pos;}
        void SetPosition(NiPoint3 next,bool){++moves;pos=next;}
        static auto* GetSingleton(){static PlayerCharacter p;return &p;}
        FormID GetFormID()const{return id;}
        bool GetAnimationGraphManager(Manager*& out){out=&mgr;return true;}
    };
    using Actor=PlayerCharacter;
}
namespace PRECISION_API {
    struct PrecisionHitData {
        RE::PlayerCharacter* attacker;
        const void* hittingRigidBody;
        RE::PlayerCharacter* target;
    };
    enum class InterfaceVersion{V1};
    enum class APIResult{OK};
    struct IVPrecision1 {
        void (*cb)(const PrecisionHitData&,const RE::HitData&){};
        APIResult AddPostHitCallback(int,decltype(cb) f){cb=f;return APIResult::OK;}
    } api;
    auto* RequestPluginAPI(InterfaceVersion){return &api;}
}
namespace PileContact {
    void Install(PRECISION_API::IVPrecision1*) {}
    void After(const PRECISION_API::PrecisionHitData&, const RE::HitData&) {}
}
namespace HookPull {
    int pulls{};
    void Begin(RE::PlayerCharacter*,const HookAim::Shot&,bool){++pulls;}
}
#include "contact_impl.inl"

// 游戏图会把本插件自己发的事件回送给它。只应屏蔽此处生成的事件。
template<class T>void RE::BSTEventSource<T>::SendEvent(const T* e) {
    assert(e->actor==PlayerCharacter::GetSingleton());
    events.push_back(*e);
    HookContact::Event(e->tag);
}

int main(){
    using namespace HookContact;
    Install();
    const auto hit=PRECISION_API::api.cb;
    assert(hit);
    auto* player=RE::PlayerCharacter::GetSingleton();
    RE::PlayerCharacter foe, bystander;
    foe.id=119; bystander.id=120;
    RE::Graph g{player};
    player->mgr.graphs.push_back(&g);
    auto& log=g.sink.events;
    RE::NiAVObject head{"NWS_PHead"}, nodes[3]{};
    RE::Body bodies[3];
    RE::Collider cols[3];
    head.children.push_back(nullptr);
    for(int i=0;i<3;++i){
        bodies[i].referencedObject.p=&bodies[i];
        cols[i].body=&bodies[i];
        nodes[i].collisionObject=&cols[i];
        head.children.push_back(&nodes[i]);
    }
    HookAim::Shot shot{42,.12f,1.18f};
    auto pose=[&](float t,bool alias=false){
        Pose(shot,.16f,t,1.4f,&head,alias);
        Commit();
        assert(head.name=="NWS_PHead");
    };
    auto count=[&](std::string_view tag){
        return std::count_if(log.begin(),log.end(),[&](const auto& e){return e.tag==tag;});
    };
    auto start=[&](){
        log.clear();
        Begin(shot.serial);
        Expect(shot.serial,foe.id);
        assert(!Confirmed(42) && !Active(42));
        Event("Collision_AttackStart");
        assert(Active(42));
    };
    auto check=[](const auto& e,bool back,int y,bool alias){
        assert(e.tag=="Collision_Add");
        const auto body=std::string("Node(")+(alias?"NWS_ClawCurrent":"NWS_PHead")+
            ")|ID("+(back?"72":"71")+")|Translation(0,"+std::to_string(y)+
            ",-3.8)|RadiusMult(1.1)|Duration("+(back?"0.29":"0.45")+")|NoRecoil|NoTrail";
        // 精确核对完整内容，包含默认伤害（无 DamageMult）、共用命中表和两程不同的 ID。
        assert(e.payload==body);
    };

    for(int part=0;part<3;++part) for(bool alias:{false,true}) for(bool landed:{false,true}){
        start();
        head.world.scale=.001f; pose(.12f);
        head.world.scale=1.f; g.holder=&foe; pose(.13f);
        assert(log.empty());
        g.holder=player;pose(.14f,alias);
        assert(log.size()==4 && log.front().tag=="Collision_AttackStart");
        for(int i=0;i<3;++i)check(log[1+i],false,4+8*i,alias);
        pose(.20f,alias);
        hit({&bystander,&bodies[part],&foe},{});
        hit({player,&bodies[part],&bystander},{});
        hit({player,&head,&foe},{});
        assert(!Confirmed(42) && count("Collision_Add")==3);
        if(landed)hit({player,&bodies[part],&foe},{});
        assert(Confirmed(42)==landed && !Confirmed(41));
        pose(.28f);pose(.315f);pose(.34f);
        assert(OutboundFinished(42)==landed);
        pose(.37f);pose(.40f);
        assert(OutboundFinished(42) && count("Collision_AttackEnd")==1);
        const auto before=log.size();
        pose(1.16f,alias);
        for(int i=0;i<3;++i)check(log[before+1+i],true,4+8*i,alias);
        hit({player,&bodies[part],&foe},{});
        assert(Confirmed(42)==landed);  // 回程的命中不授予去程牵引
        pose(1.20f);pose(1.39f);pose(1.40f);
        assert(count("Collision_Add")==6 && count("Collision_AttackEnd")==2);
        Reset();
        assert(!Active(42) && !Confirmed(42));
    }
    // 换武器动作或受击后，不得发出迟到的钩爪碰撞，也不能结束后继攻击的判定。
    for(auto tag:{"staggerStart","StaggerInitiateOpen","attackStop","Collision_Cancel","Collision_Start",
                  "ADTF_Reapply_attackStart","ADTF_Reapply_attackPowerStartInPlace","Collision_AttackEnd"}){
        start();
        pose(.13f);
        Event(tag);
        CloseSweep();
        hit({player,&bodies[1],&foe},{});
        pose(.22f);pose(.40f);pose(1.20f);
        assert(!Active(42) && !Confirmed(42) && log.size()==4);
    }
    start();
    pose(.13f);
    Event("Collision_Cancel"); Event("NWS_HookJumpGo"); Event("attackStop");
    assert(Active(42));
    Commit(); // 模型提前结束
    assert(count("Collision_AttackEnd")==1);
    Reset(); start(); // 复用序号也必须从去程开始
    pose(.13f);
    assert(count("Collision_Add")==3);
    // 去程、回程和换招发生在 Pose 与 Commit 之间的情况。仅收起仍有归属的判定，重复调用无副作用。
    for(bool back:{false,true}){
        start();pose(.15f);
        if(back){pose(.6f);pose(1.21f);}
        auto size=log.size();
        Pose(shot,.16f,1.23f,1.4f,&head,false);
        CloseSweep();CloseSweep();Reset();Commit();
        assert(log.size()==size+1 && log.back().tag=="Collision_AttackEnd");
        hit({player,&bodies[1],&foe},{});
        assert(!Confirmed(42));
    }
    start();
    Pose(shot,.16f,.15f,1.4f,&head,false);
    CloseSweep();Reset();Commit();
    assert(log.empty());
    // 上一发未结束时追加。覆盖去程、回程、连按后迟到的回执和新剪辑先于主线程任务开播。
    for(bool back:{false,true}) for(bool taken:{false,true}){
        start();pose(.15f);
        if(back){pose(.62f);pose(1.19f);}
        if(taken)Event("ADTF_Reapply_attackStart");
        const auto n=log.size();
        PrepareNext(43);PrepareNext(43);
        assert(log.size()==n+(taken?0:1));
        assert(taken || log.back().tag=="Collision_AttackEnd");
        hit({player,&bodies[0],&foe},{});
        assert(!Active(42) && !Confirmed(42));
        shot.serial=43;
        Begin(43);Expect(43,foe.id);Event("Collision_AttackStart");
        PrepareNext(43);pose(.14f,true);PrepareNext(43);
        assert(Active(43) && !Confirmed(43));
        assert(log.size()==n+4+(taken?0:1));
        for(int i=0;i<3;++i)check(log[log.size()-3+i],false,4+8*i,true);
        hit({player,&bodies[2],&foe},{});
        assert(Confirmed(43));CloseSweep();Reset();
        shot.serial=42;
    }
    // 即时、迟到、缺失、接管、旧序号。仅迟到时需要同步，其他情况保留实际出膛时刻。
    for(float t:{.145f,.160f,.188f,.214f}){
        Begin(42);
        float launch=.120f;
        assert(!AlignLaunch(42,.127f,launch));
        assert(AlignLaunch(41,.137f,launch) && launch==.120f);
        Event("Collision_AttackStart");
        assert(AlignLaunch(42,t,launch) && launch==t);
        assert(AlignLaunch(42,t+.022f,launch) && launch==t);
        PrepareNext(43);
        Begin(43);
        Event("Collision_AttackStart");
        launch=.120f;
        assert(AlignLaunch(43,.130f,launch) && launch==.120f);
        Begin(44);
        assert(!AlignLaunch(44,.140f,launch));
        assert(AlignLaunch(44,.222f,launch) && launch==.120f);
        Begin(45);
        Event("staggerStart");
        assert(AlignLaunch(45,.140f,launch) && launch==.120f && Interrupted(45));
        // 碰撞先到而机械尚未挂上。不能借上一帧的模型起飞，也不能无限期等待。
        Begin(46);
        Event("Collision_AttackStart");
        launch=.080f;
        assert(!AlignLaunch(46,.083f,launch,false));
        assert(!AlignLaunch(46,.106f,launch,false));
        assert(AlignLaunch(46,t,launch,true) && launch==t);
        Begin(47);
        Event("Collision_AttackStart");
        assert(!AlignLaunch(47,.102f,launch,false));
        assert(AlignLaunch(47,.221f,launch,false) && launch==.221f);
        Reset();
    }
    // 读档前已经拿到旧模型的 Pose。即使复用序号也不得在新动作里提交旧帧。
    start();
    Pose(shot, .16f, .15f, 1.4f, &head, false);
    Reset();
    start();
    Commit();
    assert(log.empty() && !Confirmed(42));
    pose(.15f);
    assert(count("Collision_Add") == 3);
    Reset();
    Commit();
    assert(count("Collision_Add") == 3);

    // 去程先碰到前排、再碰到锁定对象。只认锁定对象，回程既不补拉，也不重拉。
    using Time=HookAim::Clock;
    RE::SpellItem spell;
    player->pos={};
    auto launch=[&](bool pull=true,bool air=false){
        HookDrag::Reset();Reset();start();
        foe={};foe.id=119;foe.pos={0,900,0};
        bystander={};bystander.id=120;bystander.pos={0,600,0};
        Time::t+=3s;shot.start=Time::now();
        HookDrag::Schedule(shot,&foe,&spell,pull,air);
        pose(.14f);
    };
    auto tick=[&](int millis){
        Time::t=shot.start+std::chrono::milliseconds(millis);
        HookDrag::Tick();
    };
    for(int part=0;part<3;++part) for(bool landed:{false,true}) for(bool escape:{false,true}){
        launch();
        hit({player,&bodies[part],&bystander},{});
        tick(180);
        assert(!Confirmed(42) && !bystander.moves && !foe.stuns);
        if(landed)hit({player,&bodies[(part+1)%3],&foe},{});
        tick(250);
        assert(!foe.moves && !foe.stuns);
        tick(300);tick(450);
        if(landed)assert(foe.stuns==1 && std::abs(foe.pos.y-475.f)<.1f);
        if(escape)foe.pos.y=800;
        tick(650);pose(.65f);pose(1.17f);
        float finalY=escape?800.f:(landed?50.f:900.f);
        assert(std::abs(foe.pos.y-finalY)<.01f);
        hit({player,&bodies[part],&foe},{});
        hit({player,&bodies[part],&bystander},{});
        tick(1210);pose(1.39f);tick(1560);
        assert(Confirmed(42)==landed && foe.stuns==int(landed) && std::abs(foe.pos.y-finalY)<.01f);
        assert(!bystander.stuns && !bystander.moves);
    }
    // 去程命中和拉近资格分开。击中时格挡、临起拉才举盾、离开钩点及打断都不拉。
    for(int mode=0;mode<10;++mode){
        launch();
        foe.blocking=mode==0;
        hit({player,&bodies[1],&foe},{{mode==1}});
        assert(Confirmed(42) && Confirmed(42,true)==(mode>1));
        foe.blocking=mode==2;
        if(mode==3)foe.pos.y+=91;
        if(mode==4)foe.dead=true;
        if(mode==5)foe.disabled=true;
        if(mode==6)foe.cell=2;
        if(mode==7)Event("staggerStart");
        if(mode==8)PrepareNext(43);
        if(mode==9)Reset();
        tick(300);tick(610);
        assert(!foe.moves && !foe.stuns);
    }
    assert(!HookPull::pulls);
    for(bool air:{false,true}){
        launch(false,air);
        hit({player,&bodies[1],&foe},{{true}});
        tick(300);tick(610);
        assert(!foe.moves && !foe.stuns);
    }
    assert(HookPull::pulls==2);
    HookDrag::Reset();Reset();
    std::puts("CONTACT_PASS outgoing=3 return=3 default=both targets=ok aliases=ok handoff=ok recast=ok alignment=ok reload=ok drag=locked-outbound-only block=ok");
}
