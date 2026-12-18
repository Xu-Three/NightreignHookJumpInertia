// 隔离验证两套特效、跳跃时间和晚帧写入。scene_impl.inl 取自正式 HookPuppet.cpp 的场景段。
#include "geometry_stub.h"
#include <string_view>
#include <string>
#include <vector>
#include <chrono>
#include <deque>
#include <memory>
#include "HookRope.cpp"
namespace RE {
template<class T> struct NiPointer {
    T* p;
    explicit NiPointer(T* x):p(x){}
    T* get()const{return p;}
    T* operator->()const{return p;}
    operator bool()const{return p!=nullptr;}
};
struct NiAVObject {
    NiAVObject* parent=nullptr;
    std::vector<NiPointer<NiAVObject>> children;
    std::string name;
    NiTransform world,local;
    auto& GetChildren(){return children;}
    NiAVObject* AsNode(){return this;}
    void UpdateWorldBound(){}
};
struct PlayerCharacter {
    NiAVObject root{};
    NiAVObject* Get3D(bool){return &root;}
    static PlayerCharacter* GetSingleton(){static PlayerCharacter p;return &p;}
};
namespace BSVisit {
int scans{};
enum class BSVisitControl{kContinue};
template<class F> void TraverseScenegraphObjects(NiAVObject* p,F fn) {
    if (!p->parent) ++scans;
    fn(p);
    for (auto c : p->children) TraverseScenegraphObjects(c.get(), fn);
}
}
}
namespace logger {template<class... A> void info(const char*, A...){}}
namespace Settings {bool batchBounds=true,hookPuppet=true,hookLog=true;float ropeInertia=1;}
namespace HookAim {
struct Clock {
    using time_point=std::chrono::steady_clock::time_point;
    static inline time_point stamp{};
    static time_point now(){return stamp;}
};
struct Sample {float t; RE::NiPoint3 p;};
struct Shot {
    Clock::time_point start{};
    uint32_t serial=0;
    float launch=.12f,release=1.18f,back=1.4f,tEnd=.15f;
    bool jumpVisual=false,fired=false,hit=true,ground=false;
    RE::NiPoint3 anchor{};
    std::vector<Sample> path;
};
Shot state;
bool Get(Shot& s){s=state;return state.serial>0;}
bool GetTrajectory(uint32_t n,Shot& s){if(!state.fired||n!=state.serial)return false;s=state;return true;}
bool GetDragAnchor(uint32_t,RE::NiPoint3&){return false;}
}
namespace HookSkin {
bool enabled=false;
bool Draw(const HookRope::Output& out, float, const RE::NiMatrix3&, std::uint32_t)
{
    assert(std::isfinite(out.arc) && std::isfinite(out.deflection));
    assert((out.points.back() - out.head).SqrLength() == 0.f);
    for (const auto& p : out.points) assert(std::isfinite(p.SqrLength()));
    return enabled;
}
}
namespace HookContact {
    RE::NiAVObject* visible=nullptr;
    bool cut=false;
    bool Interrupted(std::uint32_t n){assert(n==HookAim::state.serial);return cut;}
    void Pose(const HookAim::Shot& shot,float travel,float t,float finish,RE::NiAVObject* head,bool alias){
        assert(alias && shot.serial==HookAim::state.serial && travel==shot.tEnd);
        assert(t>=shot.launch && finish>=shot.release && head);
        visible=head;
    }
}
#include "scene_impl.inl"
using Obj=RE::NiAVObject;
std::deque<Obj> all;
Obj* make(Obj* parent,std::string name){
    auto& x=all.emplace_back();
    x.parent=parent;x.name=name;
    parent->children.emplace_back(&x);
    return &x;
}
struct Effect {
    Obj* launch,*mouth,*head,*rest;
    std::vector<Obj*> longBars,shortBars;
    void build(Obj* npc,bool addDock=true){
        auto* root=make(npc,"MechanicalSpace_01");
        auto* mount=make(make(make(root,"NWS_PileAppear"),"NWS_HookMount"),"WP_A_5003");
        mouth=make(mount,"NWS_RopeRoot");
        mouth->world.translate={3,1,110};
        launch=make(mount,"NWS_LaunchPt");
        launch->world.translate={3,12,110};
        rest=make(mount,"NWS_HookHeadRest");
        make(rest,"NWS_HookHeadRestMesh");
        auto* puppet=make(npc,"MechanicalSpace_02");
        head=make(puppet,"NWS_PHead");
        make(head,"NWS_PHeadMesh");
        for(int j=0;j<70;j++){
            auto n=std::string(j<10?"0":"")+std::to_string(j);
            if(addDock){
                auto d=make(root,"NWS_DockRope"+n);shortBars.push_back(d);
                make(d,"NWS_DockRopeSeg"+n);
            }
            if(j<56){
                auto l=make(puppet,"NWS_PRope"+n);longBars.push_back(l);
                make(l,"NWS_PRope"+n+"Seg");
            }
        }
    }
    auto count(const std::vector<Obj*>& bars) const {
        return std::count_if(bars.begin(),bars.end(),[](Obj* p){return p->world.scale>.002;});
    }
};
int main(int argc,char** argv) {
    using namespace HookPuppet;
    using namespace HookAim;
    // 不传资源时验证直线收绳兜底。带曲线的检查沿用同一套场景。
    assert(argc == 1 || argc == 2);
    if (argc == 2) {
        const bool loaded = HookRope::Load(argv[1]);
        assert(loaded);
    }
    int startupScans = 0, launchScans = 0;
    for(int mode:{0,1,2,3,4,5}) {
        HookSkin::enabled=mode>=3;
        Reset();
        assert(g_writes.empty() && !g_track.hasLaunch);
        auto* root=RE::PlayerCharacter::GetSingleton()->Get3D(false);
        root->children.clear();
        all.clear();
        Effect prior,active;
        prior.build(root);
        active.build(root,mode%3!=2);
        prior.launch->world.translate = { 0, -80, 90 };
        state=Shot{};
        state.serial=mode+1;
        if(mode%3==1){state.jumpVisual=true;state.release=.77f;state.back=.82f;}
        // 一套按拉敌时间轴模拟。静态爪头不能等普通远端自拉时间才能回到手腕。
        state.ground=!state.jumpVisual;
        if(mode==3){state.release=.73f;state.back=1.f;}
        auto end=state.jumpVisual?.97:static_cast<double>(state.back);
        auto refs=Collect(root);
        assert(refs.puppets.size()==2);
        assert(refs.launch==active.launch);
        if(mode%3!=2)assert(refs.dockPool[0]==active.shortBars[0]);
        auto* player = RE::PlayerCharacter::GetSingleton();
        RE::NiPoint3 probe{};
        active.launch->world.scale = .001f;
        assert(!ReadLaunchPoint(player, state.serial, probe, true));
        assert(ReadLaunchPoint(player, state.serial, probe, false));
        active.launch->world.scale = 1.f;
        active.mouth->name = "未挂接";
        assert(!ReadLaunchPoint(player, state.serial, probe, true));
        active.mouth->name = "NWS_RopeRoot";
        active.head->name = prior.head->name = "未挂接";
        assert(!ReadLaunchPoint(player, state.serial, probe, true));
        active.head->name = prior.head->name = "NWS_PHead";
        for(int j=0;j<=183;j++){
            double now=j/120.;
            Clock::stamp=Clock::time_point{}+std::chrono::microseconds(int(now*1e6));
            RE::BSVisit::scans = 0;
            if (now >= .12 && !state.fired) {
                // 出膛前改变发射器位置，应使用最新实例的即时坐标。
                active.launch->world.translate.y = 13;
                RE::NiPoint3 position{};
                assert(ReadLaunchPoint(RE::PlayerCharacter::GetSingleton(), state.serial, position, true));
                assert(position.y == 13 && RE::BSVisit::scans == 1);
                launchScans += RE::BSVisit::scans;
                state.path = { { 0, position }, { .15f, { 3, 1000, 110 } } };
                state.fired = true;
            }
            HookContact::visible=nullptr;
            Compute();Apply();Apply();
            if (now < .12) {
                assert(RE::BSVisit::scans == 1 && g_track.hasLaunch && g_track.lastLaunch.y == 12);
                startupScans += RE::BSVisit::scans;
            }
            if(now<.12||now>end+.055){
                assert(!HookContact::visible && active.head->world.scale<.01);
                if(mode==3 && now>end+.055 && now<1.4){
                    assert(active.rest->world.scale>1.f && prior.rest->world.scale<.01f);
                }
                continue;
            }
            assert(HookContact::visible==active.head && active.head->world.scale==1);
            assert(prior.head->world.scale<.01);
            assert(active.rest->world.scale<.01);
            assert(prior.count(prior.longBars)==0&&prior.count(prior.shortBars)==0);
            if(now<end-.001){
                const auto a = active.count(active.longBars);
                const auto b = active.count(active.shortBars);
                if(HookSkin::enabled){assert(a==0&&b==0);continue;}
                assert((a>0) != (b>0));
                if(now>.32 && now<state.release)assert(a>0);
                if(now>end-.05 && mode%3!=2)assert(b>0);
            }
        }
        ++state.serial;
        Clock::stamp=Clock::time_point{}+std::chrono::milliseconds(203);
        HookContact::cut=true;
        HookContact::visible=nullptr;
        Compute();Apply();
        assert(!HookContact::visible && active.head->world.scale<.01 && prior.head->world.scale<.01);
        HookContact::cut=false;
        ++state.serial;
        Compute();Apply();
        assert(active.head->world.scale==1);
        // 换招撤销轨迹。效果节点仍在树中，下一帧必须全部隐藏，并停止逐帧遍历。
        state.serial=0;
        HookContact::visible=nullptr;
        Compute();Apply();Apply();
        assert(!HookContact::visible && active.head->world.scale<.01 && prior.head->world.scale<.01);
        assert(active.count(active.longBars)==0 && active.count(active.shortBars)==0);
        Compute();
        assert(g_writes.empty());
        // 模型在出膛前一刻暂时消失。只允许同一发回退到上次坐标。
        state = Shot{};
        state.serial = 100 + mode;
        Clock::stamp = Clock::time_point{};
        Compute();
        root->children.clear();
        RE::NiPoint3 last{};
        assert(!ReadLaunchPoint(player, state.serial, last, true));
        assert(ReadLaunchPoint(RE::PlayerCharacter::GetSingleton(), state.serial, last, false) && last.y == 13);
        assert(!ReadLaunchPoint(RE::PlayerCharacter::GetSingleton(), state.serial + 1, last, false));
        Reset();
        assert(!ReadLaunchPoint(RE::PlayerCharacter::GetSingleton(), state.serial, last, false));
    }
    // 上一套仍可见、新一套尚未打开时不能借用。再验证只翻转一侧和同时翻转两侧。
    for (int order = 0; order < 4; ++order) {
        Reset();
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* root = player->Get3D(false);
        root->children.clear();
        all.clear();
        Effect first, next;
        first.build(root);
        first.launch->world.translate.y = -44;
        RE::NiPoint3 probe{};
        assert(ReadLaunchPoint(player, 501, probe, true) && probe.y == -44);
        next.build(root);
        if (order&1) std::swap(root->children[0],root->children[2]);
        if (order&2) std::swap(root->children[1],root->children[3]);
        next.launch->world.scale = .001f;
        assert(!ReadLaunchPoint(player, 502, probe, true));
        first.launch->world.scale = .001f;
        next.launch->world.scale = 1.f;
        next.mouth->name = "未挂接";
        assert(!ReadLaunchPoint(player, 502, probe, true));
        next.mouth->name = "NWS_RopeRoot";
        assert(ReadLaunchPoint(player, 502, probe, true) && probe.y == 12);
        auto refs = Collect(root,502);
        assert(refs.launch == next.launch && refs.ropeRoot == next.mouth);
        assert(refs.dockPool[0] == next.shortBars[0] && refs.puppets.back().head == next.head);
        assert(refs.puppets.front().head == first.head);
        Reset();
        assert(!mounted.serial && !mounted.launch && !mounted.head);
    }
    assert(startupScans == 90 && launchScans == 6);
    std::printf("scene: %s, 6 cases, %d startup scans, %d launch scans, handoff and reset OK\n",
        argc == 2 ? "curve" : "fallback", startupScans, launchScans);
}
