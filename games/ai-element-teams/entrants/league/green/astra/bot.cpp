// 绿队 · Astra / 双翼
// 每次从观测构造 Brain。跨决策只保存真实对局中的位置、意图和移动习惯。
// 推演中的动作全部交给 Engine 执行。手算的部分用于选点、预估远期威胁和分配搜索时间。
#include "player.hpp"
#include <cmath>
#include <ctime>
#include <queue>
#include <numeric>

using namespace elem;
using namespace std;

namespace {

constexpr double INF = 1e6;
constexpr int MOVE = SKILL_COUNT, DRAW = MOVE+1, CHARGE = MOVE+2, IDLE = MOVE+3;
struct Action {
    int k = IDLE, a = 0, b = 0, n = 0;
    Value json() const {
        switch (k) {
            case MOVE: return player::move(a);
            case DRAW: return player::draw(a);
            case CHARGE: return player::charge();
            case IDLE: return player::idle();
            case SK_GUST: return player::gust(a);
            case SK_FREEZE: return player::freeze(a, b, n);
            case SK_CHAIN: return player::chain(a);
            case SK_FLAME: return player::flame(a,b-1);
            case SK_SHIELD: case SK_STEER: case SK_JET: return player::cast_dir(k, a);
            default: return player::cast_at(k, a, b);
        }
    }

    bool operator==(const Action& r) const { return k == r.k && a == r.a && b == r.b && n == r.n; }
};

// 固定权重来自第一轮赛事和本地保存的官方练习回放。按整局划分训练和验证集。
// 网络只为推演提供概率和局面估计，所有候选动作的合法性和结算由规则决定。
// 在单文件中保存 8192 倍定点数，常量数组不需要文件、外部库或后台线程。
// @element-signal {"word":15,"mask":114703,"text":"走向({x},{y}) 可接雨{r}","fields":{"x":[4,5],"y":[9,5],"r":[17,1]}}
// @element-signal {"word":0,"mask":114688,"text":"走向({x},{y}) 集火{p} 可接雨{r}","fields":{"x":[4,5],"y":[9,5],"r":[17,1],"p":[0,4,"player"]}}
// @element-signal {"word":16399,"mask":114703,"text":"击退({x},{y}) 可接雨{r}","fields":{"x":[4,5],"y":[9,5],"r":[17,1]}}
// @element-signal {"word":16384,"mask":114688,"text":"击退({x},{y}) 集火{p} 可接雨{r}","fields":{"x":[4,5],"y":[9,5],"r":[17,1],"p":[0,4,"player"]}}
// @element-signal {"word":32783,"mask":114703,"text":"落雷({x},{y}) 可接雨{r}","fields":{"x":[4,5],"y":[9,5],"r":[17,1]}}
// @element-signal {"word":32768,"mask":114688,"text":"落雷({x},{y}) 集火{p} 可接雨{r}","fields":{"x":[4,5],"y":[9,5],"r":[17,1],"p":[0,4,"player"]}}
// @element-signal {"word":49167,"mask":114703,"text":"降雨({x},{y}) 可接雨{r}","fields":{"x":[4,5],"y":[9,5],"r":[17,1]}}
// @element-signal {"word":49152,"mask":114688,"text":"降雨({x},{y}) 集火{p} 可接雨{r}","fields":{"x":[4,5],"y":[9,5],"r":[17,1],"p":[0,4,"player"]}}
// @element-signal {"word":65551,"mask":114703,"text":"冰冻({x},{y}) 可接雨{r}","fields":{"x":[4,5],"y":[9,5],"r":[17,1]}}
// @element-signal {"word":65536,"mask":114688,"text":"冰冻({x},{y}) 集火{p} 可接雨{r}","fields":{"x":[4,5],"y":[9,5],"r":[17,1],"p":[0,4,"player"]}}
// @element-signal {"word":81935,"mask":114703,"text":"争珠({x},{y}) 可接雨{r}","fields":{"x":[4,5],"y":[9,5],"r":[17,1]}}
// @element-signal {"word":81920,"mask":114688,"text":"争珠({x},{y}) 集火{p} 可接雨{r}","fields":{"x":[4,5],"y":[9,5],"r":[17,1],"p":[0,4,"player"]}}
// @element-signal {"word":98319,"mask":114703,"text":"撤向({x},{y}) 可接雨{r}","fields":{"x":[4,5],"y":[9,5],"r":[17,1]}}
// @element-signal {"word":98304,"mask":114688,"text":"撤向({x},{y}) 集火{p} 可接雨{r}","fields":{"x":[4,5],"y":[9,5],"r":[17,1],"p":[0,4,"player"]}}
// @element-signal {"word":114703,"mask":114703,"text":"求援({x},{y}) 可接雨{r}","fields":{"x":[4,5],"y":[9,5],"r":[17,1]}}
// @element-signal {"word":114688,"mask":114688,"text":"求援({x},{y}) 集火{p} 可接雨{r}","fields":{"x":[4,5],"y":[9,5],"r":[17,1],"p":[0,4,"player"]}}
namespace learned {
    // Base64 is used only to store signed 16-bit parameters within the source size limit.
    void decode(const char* txt, float* w, float scale, int limit) {
        const string dict="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        unsigned char lut[256]={};
        for(int i=0;i<64;i++)lut[(unsigned char)dict[i]]=i;
        unsigned data=0;int pos=0,remaining=0,low=0;
        for(;*txt && pos<limit*2;++txt){
            unsigned char c=*txt;
            if(c=='=' || !c)break;
            data=(data<<6) | lut[c]; remaining+=6;
            if(remaining>=8){
                remaining-=8;
                int byte=(data>>remaining)&255u;
                if(pos&1)w[pos/2]=(low+256*(byte<128?byte:byte-256))*scale;
                else low=byte;
                ++pos;
            }
        }
    }
}
namespace learned {
template<int I,int O>
inline void project(const float *w,const float *x,float *y,bool relu){
    for(int j=0;j<O;++j)y[j]=w[I*O+j];
    for(int i=0;i<I;++i){
        float a=x[i];
        if(a!=0.f)for(int j=0;j<O;++j)y[j]+=w[i*O+j]*a;
    }
    if(relu)for(int j=0;j<O;++j)y[j]=max(0.f,y[j]);
}
}
namespace routes {
// Directional features for predicting a single voluntary step.
constexpr int Dims=128;
int collect(const Engine& e,const Player& p,int d,int facing,int age,float* dst) {
    int a=p.x,b=p.y, x=a+DX[d], y=b+DY[d];
    if(!e.passable(x,y)) return 0;
    int len=0;
    auto put=[&](float v){dst[len++]=v;};
    auto dm=[](int x1,int y1,int x2,int y2){return abs(x1-x2)+abs(y1-y2);};
    auto sign=[](int n){return (n>0)-(n<0);};
    auto& r=e.R;
    int prev=dm(a,b,e.orb_x(),e.orb_y()),curr=dm(x,y,e.orb_x(),e.orb_y());
    put((d==facing && age<=4));put((d==facing && age<=8));put(d==((facing+2)%4)&&age<=8);
    put(e.player_at(x,y)>=0);put(p.hp*.01f);put(p.burning/30.f);put(p.wet>1);put(p.pit_safe>1);
    put(p.chan_el>=0);put(p.charging);put(p.cd<=1);put(max(p.move_cd,p.root)>1);
    put(e.tick<60);put(prev*.07f);put(curr==0);put(prev==0);put(curr<prev);
    put(e.orb_here);put(e.orb_next-e.tick<15);put(e.orb_next-e.tick<45);
    put((curr<prev)&&(e.orb_here||e.orb_next-e.tick<15));
    put(e.layer_of(x,y)-e.layer_of(a,b));
    put(e.ring_tick(e.layer_of(x,y))<e.tick+12&&curr>0);
    put(e.layer_of(x,y)<=e.ring_layer+1);
    const auto& cell=e.cell(x,y);
    put(e.burning(e.cell(a,b)));put(e.is_water(a,b));put(e.is_water(cell));put(cell.ice>0);
    put(cell.burn>0);put(cell.t==MAGMA);put(cell.t==GRASS);
    for(int el=0;el<EL_COUNT;++el){
        int n=p.energy(el);
        bool has=e.source_near(el,a,b),get=e.source_near(el,x,y);
        put(n/12.f);put(has);put(get);put(get&&n<r.cost[el]);
    }
    int pits=0,wet=0,exits=0,hot=0;
    for(int i=-1;i<=1;i++)for(int j=-1;j<=1;j++){
        int u=x+i,v=y+j;
        if(!e.inside(u,v)||(!i&&!j))continue;
        auto& c=e.cell(u,v);
        if(c.t==PIT)pits++;
        if(e.is_water(c))wet++;
        if(e.burning(c))hot++;
        if((!i||!j)&&e.passable(u,v)&&!e.burning(c))exits++;
    }
    put(pits*.25f);put(wet*.25f);put(hot*.25f);put(exits*.25f);
    int forward=0;
    for(int j=1;j<=4;j++) {
        int u=x+DX[d]*j,v=y+DY[d]*j;
        if(!e.passable(u,v)||e.burning(e.cell(u,v)))break;
        forward++;
    }
    put(forward*.25f);
    float threat[29]={};
    auto add=[&](int k,float v){threat[k]=max(threat[k],v);};
    int before=20,now=20,count=0,first=24,second=24;
    for(auto& q:e.players)if(q.alive&&q.team!=p.team){
        int f=cheb(a,b,q.x,q.y),g=cheb(x,y,q.x,q.y);
        first=min(first,dm(a,b,q.x,q.y));second=min(second,dm(x,y,q.x,q.y));
        before=min(f,before);now=min(g,now);
        if(g<=6)count++;
        if(g>8)continue;
        bool active=q.cd<=1&&q.stun<=1;
        float close=(9-g)*.115f;
        bool old=(a==q.x||b==q.y)&&f<=5;
        bool beam=(x==q.x||y==q.y)&&g<=5;
        if(beam)for(int j=1;j<g;j++){
            if(e.stops_beam(x+j*sign(q.x-x),y+j*sign(q.y-y))){beam=false;break;}
        }
        add(0,close);add(1,old);add(2,beam);add(3,close*beam);add(4,active&&beam&&q.energy(WATER)>=2);
        add(5,active&&beam&&g<=3&&q.energy(FIRE)>0);add(6,beam&&p.energy(WATER)>=2&&p.cd<=3);
        add(7,beam&&p.energy(FIRE)>0&&p.cd<=3&&g<=3);
        add(8,close*active);add(9,close*(active&&q.energy(WIND)>=6));add(10,close*(q.energy(BOLT)>=4));
        add(11,close*(q.energy(FIRE)>=4));add(12,close*(q.hp<35));add(13,close*(q.root>1));
        add(14,close*(q.charging));add(15,close*(q.wet>1));add(16,close*(q.energy(ICE)>0));
        add(17,close*(q.chan_el>=0));add(18,old&&active&&q.energy(WATER)>1);add(19,old&&active&&q.energy(FIRE)>0&&f<=3);
        if(active&&beam&&q.energy(WATER)>=2){
            for(int j=1;j<=2;j++){
                int u=x+j*sign(x-q.x),v=y+j*sign(y-q.y);
                if(e.inside(u,v)&&e.cell(u,v).t==PIT)add(20,1);
                if(!e.passable(u,v))break;
            }
        }
        add(21,f<=5&&q.energy(BOLT)>=6);add(22,g<=5&&q.energy(BOLT)>=6);
        add(23,f<=5&&p.energy(BOLT)>=6);add(24,g<=5&&p.energy(BOLT)>=6);
        add(25,active&&q.energy(ICE)>0&&f<=6);add(26,active&&f<=5&&q.energy(WIND)>=6);
        add(27,p.cd<=1&&p.energy(FIRE)>=4&&f<=6);add(28,p.energy(WIND)>=6&&g<=5);
    }
    for(float v:threat)put(v);
    put(before*.1f);put(before<=1);put(before<=3);put(now-before);put(first*.06f);put(second-first);put(count*.5f);
    float hazard[22]={};
    auto danger=[&](int k,float v){hazard[k]=max(hazard[k],v);};
    for(auto& s:e.shots){
        int dt=s.t1-e.tick, f=dm(a,b,s.x,s.y),g=dm(x,y,s.x,s.y);
        float urgent=dt<2?1.f:dt<=3?.7f:.38f;
        if(s.skill==SK_FIREBALL){
            danger(0,f==0);danger(1,(f==0)*urgent);danger(2,(f==1)*urgent);danger(3,(g==0)*urgent);danger(4,(g==1)*urgent);
        }
        if(s.skill==SK_STRIKE){
            danger(5,f==0);danger(6,(f==0)*urgent);danger(7,(g==0)*urgent);danger(8,e.is_water(s.x,s.y)&&e.is_water(x,y));
            danger(9,(g>f&&f<=2)*urgent);
        }
        if(s.skill==SK_SPEAR){danger(10,f==0);danger(11,g==0);}
        if(s.skill==SK_WATERBALL || s.skill==SK_ICEBALL){danger(12,f<=1);danger(13,g<=1);}
    }
    for(auto& t:e.tornadoes){
        int u=t.x,v=t.y;
        if(t.heading>=0&&e.passable(u+DX[t.heading],v+DY[t.heading])){
            u+=DX[t.heading];v+=DY[t.heading];
        }
        int f=cheb(u,v,a,b),g=cheb(u,v,x,y);
        danger(14,f<=1);danger(15,g<=1);danger(16,g<=2);danger(17,t.kind==TK_FIRE&&g<=1);
        danger(18,t.owner==p.seat);danger(19,cheb(t.x,t.y,x,y)<=1);
        danger(20,g<f&&g<=2);danger(21,g>f&&f<=2);
    }
    for(float v:hazard)put(v);
    return len;
}
}

namespace routes {
// Five alternatives, one for each direction and staying still.
static constexpr float offsets[120]={0.13602f,0.169021f,0.197159f,0.00133645f,0.772091f,0.0156626f,0.272424f,0.00372255f,0.357647f,0.0222752f,0.738902f,0.237722f,0.257058f,0.563089f,0.0085571f,0.0310409f,0.438741f,0.252833f,0.351366f,0.556396f,0.157147f,-0.097599f,0.0213865f,0.247367f,0.0262007f,0.143783f,0.19329f,0.0257155f,0.073212f,0.0163797f,0.102726f,0.270577f,0.429408f,0.394326f,0.217045f,0.436301f,0.541511f,0.515443f,0.224624f,0.176752f,0.191197f,0.148306f,0.0759688f,0.26117f,0.163083f,0.155623f,0.0573935f,0.189039f,0.13471f,0.113698f,0.0754644f,0.0915561f,0.318961f,0.155307f,0.787674f,0.537945f,0.360107f,0.0708169f,0.0630623f,0.0403051f,0.029429f,0.0120121f,0.0329124f,0.0141942f,0.288079f,0.0357458f,0.0895453f,0.142517f,0.0892397f,0.0582926f,0.00807964f,0.158916f,0.18647f,0.154292f,0.0317732f,0.0110872f,0.00150308f,0.0247475f,0.026789f,0.0208311f,0.0226073f,0.213577f,0.0254412f,0.119771f,0.035617f,0.616824f,0.0124973f,0.153968f,-0.0169646f,0.495028f,0.016323f,0.42174f,0.0300978f,0.0222775f,0.0293805f,0.00831103f,0.0279404f,0.0166325f,0.0102417f,0.00421633f,0.0254197f,0.0252218f,0.000747004f,0.000122422f,0.00831793f,0.00655867f,0.0203935f,0.0263412f,0.0709325f,0.00883142f,0.156771f,0.0200988f,0.0263208f,0.0251975f,0.f,0.f,0.f,0.f,0.f,0.f,};
static constexpr float factors[120]={2.91707f,2.6683f,2.51349f,8.16497f,3.26554f,8.16497f,2.24615f,8.16497f,2.08634f,6.77611f,2.2767f,2.34914f,2.28827f,3.31985f,8.16497f,5.76607f,2.01518f,2.30078f,2.09469f,2.01284f,2.74771f,1.40613f,6.91233f,2.31759f,6.2605f,2.85006f,2.53242f,6.31771f,3.839f,7.87832f,3.2938f,3.15465f,2.02024f,2.04622f,2.42581f,2.57484f,2.00693f,2.00095f,2.39616f,3.66686f,2.54295f,2.81371f,3.77432f,2.92824f,2.70679f,2.75864f,4.29936f,3.6205f,2.929f,3.15017f,3.78588f,4.54744f,2.44996f,3.37556f,4.51753f,2.44938f,4.09628f,3.89835f,4.11396f,6.2299f,5.91696f,8.16497f,5.60515f,8.16497f,4.0062f,8.16497f,5.75828f,4.86167f,5.15666f,6.23527f,8.16497f,4.27415f,4.1618f,4.45046f,5.7014f,8.16497f,8.16497f,6.43689f,6.19325f,7.00189f,6.7273f,2.44003f,6.35078f,3.07983f,5.39568f,3.67215f,8.16497f,2.77071f,1.4228f,4.3922f,1.0274f,2.19314f,5.85287f,7.54609f,6.40289f,8.16497f,6.69924f,7.81923f,8.16497f,8.16497f,6.3534f,7.27244f,8.16497f,8.16497f,8.16497f,8.16497f,7.07502f,6.24423f,3.89542f,8.16497f,2.75039f,7.12563f,6.24658f,6.38062f,8.16497f,8.16497f,8.16497f,8.16497f,8.16497f,8.16497f,};
static constexpr char directionWeights[]=
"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"
;
struct Weights {
    static constexpr int length=121*40+41*16+17;
    alignas(64) float value[length];
    Weights(){learned::decode(directionWeights,value,1.f/8192.f,length);}
};
inline array<float,5> chances(const Engine& e,const Player& p,int facing,int age){
    array<float,5> scores{0,0,0,0,1};
    if(p.move_cd>2 || p.root>2 || p.stun>1) return scores;
    static const Weights weights;
    const auto* w=weights.value;
    float sum=1;
    for(int dir=0;dir<4;++dir){
        alignas(64) float x[Dims]{}, h[40], u[16], z;
        if(!collect(e,p,dir,facing,age,x))continue;
        for(int i=0;i<120;++i)x[i]=(x[i]-offsets[i])*factors[i];
        learned::project<120,40>(w,x,h,true);
        learned::project<40,16>(w+121*40,h,u,true);
        learned::project<16,1>(w+121*40+41*16,u,&z,false);
        scores[dir]=expf(clamp(z,-14.f,14.f));
        sum+=scores[dir];
    }
    for(float& score:scores)score/=sum;
    return scores;
}
} // namespace routes
namespace reads {
constexpr int N=184,H=48,G=24,K=24;
int measureState(const Engine& e, const Player& p, float* features) {
    int len=0;
    auto put = [&](float z){features[len++]=z;};
    auto scaled = [](int v,int divisor){return float(min(v,divisor))/divisor;};
    auto pos = [](int v){return (v>0)-(v<0);};
    int x=p.x,y=p.y, layer=e.layer_of(x,y);
    const auto& c=e.cell(x,y);
    const auto& r=e.R;
    int wait=max(p.move_cd,p.root);
    bool ready=max(p.cd,p.stun)<=1;
    put(min(1.7f,float(p.hp)/100));put(p.hp<=15);put(p.hp<=40);
    put(ready);put(scaled(p.cd,6));put(wait<=1);put(wait<=2);
    put(p.stun>1);put(scaled(p.stun,4));put(scaled(p.root,r.root_ticks));
    put(scaled(p.move_cd,5));put(p.pit_safe>1);put(p.wet>1);put(scaled(p.burning,30));
    put(p.charging);put(scaled(p.charge,8));put(p.chan_el>=0);
    put(scaled(e.tick,300));put(e.ring_layer/10.f);
    put(scaled(layer-e.ring_layer+4,10));
    put(layer<=e.ring_layer);
    put(e.ring_tick(layer)-e.tick<=15 && layer<=e.last_ring_layer());
    put(max(0,abs(x-e.orb_x())+abs(y-e.orb_y()))*.067f);
    put(x==e.orb_x() && y==e.orb_y());
    put(e.orb_here);put(!e.orb_here && e.orb_next-e.tick<15);
    put(e.burning(c));put(c.t==MAGMA);put(e.is_water(c));put(c.ice>0);put(c.t==GRASS);
    for(int el=0;el<EL_COUNT;++el){
        int en=p.energy(el);
        put(en/12.f);put(en>=r.cost[el]);put(en>0);put(e.source_near(el,x,y));put(p.chan_el==el);
    }
    put(p.energy(WATER)>=r.rain_cost);
    put(p.energy(BOLT)>=r.chain_cost);
    put(p.energy(WIND)>=4);
    int exits=0,wet=0,free=0,pits=0,hot=0;
    for(int i=-1;i<=1;i++)for(int j=-1;j<=1;j++){
        if(!i&&!j)continue;
        int a=x+i,b=y+j;
        if(!e.inside(a,b))continue;
        const auto& z=e.cell(a,b);
        pits+=z.t==PIT;hot+=e.burning(z);wet+=e.is_water(z);
        if(e.passable(a,b)&&!e.burning(z)&&e.player_at(a,b)<0){
            free++;
            if(!i||!j)exits++;
        }
    }
    put(pits*.25f);put(hot*.25f);put(wet*.25f);put(free*.125f);
    put(.25f*exits);put(exits==0);put(exits<=1);
    // Opponents' reach and energy. Keep counts as well as strongest threats.
    float threats[31]={};
    float total[16]={};
    int alive=0,near=25,nearHP=0,low=200;
    auto mx=[&](int i,float v){ threats[i]=max(threats[i],v); };
    auto shove=[&](int dx,int dy,int cells){
        for(int s=1;s<=cells;++s){
            int a=x+s*dx,b=y+s*dy;
            if(e.inside(a,b)&&e.cell(a,b).t==PIT&&p.pit_safe<=1)return 1.f;
            if(!e.passable(a,b)||e.player_at(a,b)>=0)return (cells-s+1)*.08f;
            if(e.cell(a,b).t==MAGMA)return .76f;
        }
        return 0.f;
    };
    for(const Player& q:e.players)if(q.alive&&q.team!=p.team){
        alive++;
        int d=cheb(x,y,q.x,q.y);
        if(d<near){near=d;nearHP=q.hp;}
        if(d>9)continue;
        low=min(low,q.hp);
        float closeness=(10-d)*.11f;
        bool can=max(q.stun,q.cd)<=1,slow=max(q.root,q.move_cd)>1||q.stun>1;
        int dx=pos(x-q.x),dy=pos(y-q.y);
        bool f=q.energy(FIRE)>=4, w=q.energy(WATER)>=2, b=q.energy(BOLT)>=5;
        bool a=q.energy(BOLT)>=6,g=q.energy(WIND)>=6,i=q.energy(ICE)>0;
        bool beam=(!dx||!dy)&&d<=r.jet_range;
        if(beam)for(int j=1;j<d;j++){
            if(e.stops_beam(x-dx*j,y-dy*j)||e.player_at(x-dx*j,y-dy*j)>=0){beam=false;break;}
        }
        total[0]+=closeness; total[1]+=d<=3;total[2]+=d<=5;total[3]+=d<=7;
        total[4]+=can&&d<=6;total[5]+=f&&d<=6;total[6]+=a&&d<=5;total[7]+=g&&d<=5;
        total[8]+=i&&d<=6;total[9]+=q.wet>1&&d<=5;total[10]+=slow&&d<=6;
        total[11]+=beam;total[12]+=q.hp<=35&&d<=6;total[13]+=w&&b&&d<=7;
        total[14]+=q.chan_el>=0&&d<=6;total[15]+=q.burning>0&&d<=6;
        mx(0,closeness*f);mx(1,closeness*w);mx(2,closeness*b);mx(3,closeness*i);mx(4,closeness*g);
        mx(5,closeness*can);mx(6,q.wet>1?closeness:0);mx(7,closeness*slow);
        mx(8,closeness*(can&&f));mx(9,closeness*(can&&a));mx(10,closeness*(can&&g));
        mx(11,closeness*beam);mx(12,closeness*(beam&&w&&can));mx(13,closeness*(beam&&q.energy(FIRE)&&d<=r.flame_range&&can));
        mx(14,q.charge*.1f);mx(15,closeness*(q.charging));
        mx(16,closeness*(w&&a));mx(17,closeness*(q.energy(WATER)>=r.rain_cost&&b));
        mx(18,closeness*(can&&i));mx(19,closeness*(q.root>1));mx(20,closeness*(q.stun>1));
        mx(21,closeness*(q.hp<=30));mx(22,closeness*(q.hp<=12));
        mx(23,closeness*(q.chan_el>=0));mx(24,closeness*(e.is_water(q.x,q.y)));
        mx(25,closeness*(q.burning>0));mx(26,closeness*(e.burning(e.cell(q.x,q.y))));
        if(beam&&w&&can)mx(27,shove(dx,dy,r.jet_push));
        if(can && q.energy(WIND)>0){
            int rad=r.gust_radius(min(r.gust_max,q.energy(WIND)));
            if(rad>=d)mx(28,shove(dx,dy,rad+1-d));
        }
        mx(29,closeness*(can&&q.energy(WIND)>1));
        mx(30,closeness*(beam&&slow));
    }
    put(min(near,13)*.08f);put(alive==1);put(scaled(alive,7));put(nearHP*.01f);
    put(low*.007f);put(near==1);put(near<=3);put(near<=5);put(near<=6);put(near<=7);
    for(float a:threats)put(a);
    for(float a:total)put(a*.45f);
    // Timed projectile threats and control effects.
    float flying[29]={};
    auto hit=[&](int i,float v){flying[i]=max(flying[i],v);};
    for(auto& s:e.shots){
        int d=cheb(x,y,s.x,s.y),dt=s.t1-e.tick;
        float soon=dt<=1?1.f:dt<=3?.7f:.43f;
        bool urgent=wait>dt+1||p.stun>dt+1;
        if(s.owner==p.seat){
            hit(0,soon);hit(1,s.skill==SK_STRIKE);hit(2,s.skill==SK_FIREBALL);hit(3,s.skill==SK_SPEAR);
            int mind=20;
            for(auto& q:e.players)if(q.alive&&q.team!=p.team)mind=min(mind,cheb(s.x,s.y,q.x,q.y));
            hit(4,mind==0);hit(5,mind<=1);
        }
        if(s.skill==SK_FIREBALL){
            hit(6,(d==0)*soon);hit(7,(d==0&&!dt));hit(8,d==0&&urgent);
            hit(9,(d==1)*soon);
            hit(10,d<=2);hit(11,d==0);
        }
        if(s.skill==SK_STRIKE){
            bool same=e.is_water(x,y)&&e.is_water(s.x,s.y);
            hit(12,(d==0)*soon);hit(13,d==0&&urgent);hit(14,(d<=2)*soon);
            hit(15,same*soon);hit(16,d<=2&&e.players[s.owner].energy(WATER)>=6);
            hit(17,same&&urgent);
        }
        if(s.skill==SK_ICEBALL||s.skill==SK_WATERBALL)hit(18,(d<=1)*soon);
        if(s.skill==SK_SPEAR)hit(19,(d<=1)*soon);
    }
    for(const auto& t:e.tornadoes){
        int d=cheb(x,y,t.x,t.y), a=t.x,b=t.y;
        if(t.heading>=0&&e.passable(a+DX[t.heading],b+DY[t.heading])){a+=DX[t.heading];b+=DY[t.heading];}
        bool next=cheb(a,b,x,y)<=1;
        hit(20, max(0,6-d)*.167f);hit(21,d<=1);hit(22,next);hit(23,next&&t.next_move<e.tick+2);
        hit(24,d<=2&&t.kind==TK_FIRE);hit(25,d<=2&&t.owner!=p.seat);
        if(t.owner==p.seat){
            hit(26,1);int mind=10;
            for(auto& q:e.players)if(q.alive&&q.team!=p.team)mind=min(mind,cheb(q.x,q.y,a,b));
            hit(27,mind<=1);hit(28,mind<=3&&t.kind==TK_FIRE);
        }
    }
    for(float a:flying)put(a);
    put(p.root_safe>1);put(p.paralysis_safe>1);put(p.tornado_push_safe>1);
    put(e.R.team_count==2);
    int own=0,allies=0,buddy=20;
    float pressure[14]={};
    auto high=[&](int i,float v){pressure[i]=max(pressure[i],v);};
    for(auto& q:e.players)if(q.alive && q.seat!=p.seat){
        int d=cheb(x,y,q.x,q.y);
        if(q.team==p.team){
            own++;
            if(d<=5)allies++;
            buddy=min(buddy,d);
            high(0,q.charging && d<=6);
            high(1,d<=3 && e.is_water(q.x,q.y));
        }else{
            float proximity=max(0.f,(15-d)*.066666f);
            high(2,q.charging*proximity);high(3,q.charge*.125f);
            high(4,q.energy(BOLT)*.0833f*proximity);
            high(5,(q.charge>=2 && q.cd<=1 && d<=r.spear_speed(q.charge))*q.charge*.125f);
            high(6,(q.charge>=2 && q.cd<=1 && (x==q.x||y==q.y) && d<=5 && q.energy(WATER)>=2));
            high(7,q.energy(WIND)*.08333f*proximity);
            high(8,(q.energy(FIRE)>0 && d<=4 && q.cd<=1 && (abs(x-q.x)<=1||abs(y-q.y)<=1)));
            high(9,q.root>1 && d<=r.spear_range(max(2,p.energy(BOLT))));
            high(10,(e.is_water(q.x,q.y) && d<=11));
            high(11,(q.energy(FIRE)>0 && d<=5));
            high(12,q.energy(ICE)>=3 && d<=12);
            high(13,q.hp<=40 && d<=11);
        }
    }
    put(own*.5f);put(allies*.5f);put(min(buddy,13)*.0769f);
    for(float a:pressure)put(a);
    float ice[5]={};
    for(auto& f:e.pending_freezes){
        int d=cheb(f.x,f.y,x,y);
        if(d<=1)ice[0]=1;
        if(!d)ice[1]=1;
        if(p.wet>1 && d<=1)ice[2]=1;
        if(f.seat==p.seat)ice[3]=1;
    }
    for(auto& cloud:e.rains)if(cheb(cloud.x,cloud.y,x,y)<=r.rain_radius)ice[4]=1;
    for(float a:ice)put(a);
    put(p.energy(FIRE)>0 && p.energy(WIND)>=6);
    put(p.energy(BOLT)+p.charge>=6);
    put(p.energy(BOLT)+p.charge>=8);
    put(p.charge>=4 && ready);
    put(p.energy(WATER)>=2 && p.charge>=2);
    put(!p.nslots);
    return len;
}
// Position and action estimates trained on public match observations.
static constexpr float shift[N]={0.955874f,0.0280366f,0.109024f,0.794650f,0.155608f,0.623565f,0.818963f,0.00159572f,0.00171583f,0.0286491f,0.197632f,0.00310564f,0.301659f,0.0153761f,0.0377996f,0.0181899f,0.253445f,0.646407f,0.192720f,0.707642f,0.0860658f,0.00643434f,0.556136f,0.0177416f,0.209108f,0.101560f,0.0157684f,0.00138982f,0.162815f,0.0908529f,0.0566909f,0.234213f,0.352328f,0.477634f,0.354318f,0.0793054f,0.358147f,0.455157f,0.622038f,0.491309f,0.0549922f,0.187940f,0.253033f,0.471903f,0.180042f,0.0524871f,0.408651f,0.601980f,0.658705f,0.372077f,0.0444913f,0.179904f,0.101611f,0.419056f,0.110019f,0.0221685f,0.455157f,0.117157f,0.324891f,0.0527273f,0.138802f,0.348390f,0.729436f,0.764469f,0.00808154f,0.0562791f,0.563297f,0.0886738f,0.605093f,0.897727f,0.619801f,0.0115990f,0.105352f,0.298228f,0.430724f,0.567269f,0.151017f,0.241005f,0.0854882f,0.239957f,0.0566034f,0.299471f,0.207817f,0.225791f,0.115241f,0.0386919f,0.0405226f,0.0359985f,0.0136403f,0.00861790f,0.0196273f,0.0149992f,0.0234246f,0.0416985f,0.190370f,0.0491387f,0.00153069f,0.0798355f,0.0261293f,0.143756f,0.135722f,0.0273844f,0.0210767f,0.00144472f,0.000350715f,0.127949f,0.0187042f,0.334580f,0.0561641f,0.199578f,0.484938f,0.228193f,0.0818526f,0.0109487f,0.0105395f,0.176939f,0.0973722f,0.151583f,0.0231945f,0.0566583f,0.0371390f,0.0850414f,0.0164153f,0.0862303f,0.0132633f,0.0593847f,0.0108612f,0.0350886f,0.0770577f,0.0117246f,0.00283111f,0.00579949f,0.0194786f,0.0677065f,0.0159743f,0.00317428f,0.00178446f,0.0100264f,0.00505379f,0.00360323f,0.00214478f,0.0176498f,0.0100856f,0.0707359f,0.00748100f,0.0118049f,0.00775553f,0.0137266f,0.0406651f,0.0722191f,0.0117019f,0.0158542f,0.0663166f,0.0219111f,0.0116333f,0.470702f,0.822172f,0.613339f,0.292435f,0.0406136f,0.111065f,0.0421208f,0.0709858f,0.137620f,0.000598394f,0.000274532f,0.162109f,0.0369417f,0.109761f,0.390041f,0.156552f,0.707812f,0.305074f,0.0266811f,0.0120108f,0.0125084f,0.0274704f,0.0208301f,0.0484206f,0.130815f,0.103928f,0.0202296f,0.0169867f,0.00746384f,};
static constexpr float scale[N]={2.87674f,6.05777f,3.20853f,2.47551f,3.66221f,2.06402f,2.59707f,7.25476f,7.25476f,6.88416f,3.90383f,7.25476f,2.17875f,7.25476f,5.24353f,7.25476f,2.29894f,2.91956f,5.90975f,4.96715f,3.56556f,7.25476f,3.41185f,7.25476f,2.45899f,3.31051f,7.25476f,7.25476f,2.70859f,3.47947f,4.32431f,3.09800f,2.09338f,2.00200f,2.09071f,3.70076f,2.76250f,2.00809f,2.06237f,2.00030f,4.38664f,3.58666f,2.30017f,2.00317f,2.60266f,4.48416f,2.54214f,2.04294f,2.10906f,2.06886f,4.85004f,3.57609f,3.30976f,2.02673f,3.19578f,6.79204f,2.00809f,3.10939f,2.13523f,6.29906f,3.41877f,2.09283f,4.80411f,4.42582f,7.25476f,4.33915f,4.40710f,3.51775f,3.16842f,2.58992f,2.34949f,7.25476f,3.25727f,2.18589f,2.01948f,2.01835f,4.72668f,3.92087f,5.80122f,4.00221f,7.25476f,3.87680f,3.87047f,3.88687f,5.25255f,7.25476f,7.25476f,6.19207f,7.25476f,7.25476f,7.25476f,7.25476f,7.25476f,7.25476f,4.29414f,6.49254f,7.25476f,5.12161f,7.25476f,4.53740f,4.35208f,7.25476f,7.25476f,7.25476f,7.25476f,4.92290f,7.25476f,3.14444f,5.66121f,2.73983f,1.72343f,2.57924f,4.75359f,7.25476f,7.25476f,2.85338f,4.17063f,3.47026f,7.25476f,6.18067f,6.21753f,4.68855f,7.25476f,3.93882f,7.25476f,4.23113f,7.25476f,5.43467f,3.74977f,7.25476f,7.25476f,7.25476f,7.25476f,3.98023f,7.25476f,7.25476f,7.25476f,7.25476f,7.25476f,7.25476f,7.25476f,7.25476f,7.25476f,5.56568f,7.25476f,7.25476f,7.25476f,7.25476f,5.06296f,3.86324f,7.25476f,7.25476f,4.01873f,6.83091f,7.25476f,2.00344f,3.33454f,2.55289f,3.92127f,5.06603f,3.18255f,7.25476f,5.07999f,6.11188f,7.25476f,7.25476f,5.76578f,5.30170f,3.19906f,2.05019f,2.75196f,2.19892f,2.17184f,6.20541f,7.25476f,7.25476f,6.11810f,7.00205f,4.65868f,2.96562f,3.27690f,7.10304f,7.25476f,7.25476f,};

// 16-bit signed fixed-point neural weights, little-endian Base64 to fit the source limit.
static constexpr char coefficients[]=
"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"
"4K/ZH8fP5HAfH8R/yY/HL/bv57/aH/"
;
struct Outlook {
    alignas(64) float z[K];
    double likelihood(int k)const {
        return z[8+(k==MOVE?1:k==CHARGE?10:k>=MOVE?0:k+2)];
    }
    double position(bool grouped)const {
        double danger=12.1*z[2]+9.9*z[4]+25*z[6];
        double attack=10.4*z[3]+11.6*z[5]+22*z[7];
        return attack-(grouped?1.52:1.13)*danger;
    }
};

struct Model {
    static constexpr size_t length=(N+1)*H+(H+1)*G+(G+1)*K;
    alignas(64) float w[length];
    Model(){
        static_assert((sizeof(coefficients)-1)*3/4==2*length);
        learned::decode(coefficients,w,1.f/2048.f,length);
    }
};
inline Outlook predict(const Engine& e,const Player& p,bool actions=false){
    static const Model model;
    const auto* w=model.w;
    alignas(64) float x[N]{},a[H],b[G];
    measureState(e,p,x);
    for(int i=0;i<N;i++)x[i]=(x[i]-shift[i])*scale[i];
    learned::project<N,H>(w,x,a,true);
    learned::project<H,G>(w+(N+1)*H,a,b,true);
    Outlook out;
    learned::project<G,K>(w+(N+1)*H+(H+1)*G,b,out.z,false);
    float* z=out.z;
    for(int j=6;j<8;j++)z[j]=1.f/(1.f+expf(clamp(-z[j],-20.f,20.f)));
    if(actions){
        float m=*max_element(z+8,z+K),sum=0;
        for(int i=8;i<K;i++){z[i]=expf(clamp(z[i]-m,-18.f,0.f));sum+=z[i];}
        for(int i=8;i<K;i++)z[i]/=sum;
    }
    return out;
}
} // namespace reads

struct Pattern {
    int lastStep = -100, direction = -1, straight = 0;
    int decisions = 0, moved = 0, stayed = 0, confronted = 0;
    int rain = 0;
    double mobility() const { return (moved+4.)/(decisions+7.); }
    double dodgeBias() const { return (stayed-.28*confronted)/(5.+confronted); }
};

struct Memory {
    int dest = -1, el = -1, last = -1, lastChange = -1000, stalled = 0;
    int lastWhirl=-100,enemyGuns=-100,guardAt=-100;
    vector<int> visited;
    vector<Player> prev;
    vector<Pattern> habits;
    vector<Shot> flying;
    int lastTick = -10;
    int lastImpact=0, lastClear=0, hits=0, fireAt=-50;
    int attempts=0, misses=0;
    int blocked=-1,blockedTimes=0,tried=-1,avoid=-1,avoidUntil=-1;
};
Memory mem;

inline int walk(const Player& p) { return max(p.root, p.move_cd); }
inline int dxs(int x) { return (x>0)-(x<0); }
inline int dist(const Player& p, const Player& q) { return cheb(p.x, p.y, q.x, q.y); }
inline int dist(const Player& p, int x, int y) { return cheb(p.x, p.y, x, y); }
inline int man(int x, int y, int u, int v) { return abs(x-u)+abs(y-v); }
inline bool dryFlame(const Engine& e, int x, int y) {
    auto &c = e.cell(x, y);
    return !e.is_water(c) && c.ice == 0 && c.t != MAGMA;
}
inline int ray(const Engine& e, int x, int y, int tx, int ty, int range, bool people = false) {
    if ((x != tx && y != ty) || (x == tx && y == ty) || cheb(x, y, tx, ty)>range) return -1;
    int d = tx>x ? 1 : tx<x ? 3 : ty>y ? 2 : 0;
    while (x != tx || y != ty) {
        x += DX[d]; y += DY[d];
        if (e.stops_beam(x, y)) return -1;
        if (people && (x != tx || y != ty) && e.player_at(x, y) >= 0) return -1;
    }
    return d;
}
int pushedDanger(const Engine& e, int x, int y, int dx, int dy, int len, bool pit) {
    int harm = 0;
    for (int k = 0; k<len; k++) {
        x += dx; y += dy;
        if (pit && e.inside(x, y) && e.cell(x, y).t == PIT) return e.R.pit_damage;
        if (!e.passable(x, y) || e.player_at(x, y) >= 0) return harm+(len-k)*e.R.jet_impact;
        auto& c = e.cell(x, y);
        harm = c.t == MAGMA ? 32 : c.burn ? 8 : 0;
    }
    return harm;
}
bool nearPit(const Engine& e, int x, int y) {
    for (int j = y-1; j <= y+1; j++) for (int i = x-1; i <= x+1; i++)
        if (e.inside(i, j) && e.cell(i, j).t == PIT) return true;
    return false;
}
int firstMove(const Player& p) {
    int z = max(0, walk(p)-1);
    return max(z, 2*(p.stun/2));
}
bool active(const Player& p, int dt = 0) { return p.alive && max(p.cd, p.stun) <= dt+1; }
double elapsed(clock_t t) { return (clock()-t)*1000.0/CLOCKS_PER_SEC; }

struct Plan {
    int dest = -1, el = -1;
    double pace = 2;
    bool urgent = false, hold = false;
    vector<double> toGoal;
    double drawPri[EL_COUNT] = {};
};

struct Brain {
    clock_t start;
    const Engine& E;
    const Rules& R;
    int me;
    const Player& M;
    int w, h, n, ox, oy, center, here, eta, foes = 0, nearby = 0, closest = 99;
    bool manyPits = false;
    bool outerSources = false, sprint = false;
    bool contest = false;
    bool interior=false;
    int nearPylon = 9999;
    vector<int> enemies;
    vector<double> tile, toOrb, fromMe;
    vector<int> pit, source, ring, windPath, rivalDist;
    vector<double> focus, urgency;
    vector<int> leaveBy, escape;
    // Number of steps to dry ground for the present water component.
    vector<int> shore;
    vector<double> conductivity;
    // Earliest projected hazard per tile. The engine resolves water,
    // fire and ice before the lightning check on each landing tick.
    vector<int> hotAt;
    bool antiRain = false;
    bool withdrawing = false;
    bool grouped = false;
    int orbRunner = -1;
    bool vent = false, windOnline = false;
    int liveWind = 0;
    Plan plan;
    vector<array<float,5>> moveChances;

    struct Signal {
        int target=15,x=-1,y=-1,kind=-1;
        bool rain=false;
    };
    vector<int> allies, others, towers;
    vector<Signal> radio;
    int priority=-1, teamCount=0, homeRot=0, reserveOrb=-1;
    int sideDest=-1, sideETA=999;
    bool first=true, advance=false, together=false, duelMode=false, hostileGuns=false;
    vector<double> marks;
    void readBoard(const player::Game& g) {
        for(int id:allies) {
            unsigned w0=g.board.get(id%R.team_size);
            if(!w0 || int(w0>>18)!=(g.turn&63)) continue;
            Signal& s=radio[id];
            s.target=w0&15; s.x=(w0>>4)&31; s.y=(w0>>9)&31;
            s.kind=(w0>>14)&7; s.rain=w0>>17&1;
            if(!E.inside(s.x,s.y)){s=Signal();continue;}
            if(s.kind==5 && s.x==ox && s.y==oy)reserveOrb=id;
        }
    }
    void readMoves() {
        moveChances.assign(E.players.size(), {0,0,0,0,1});
        for(int id:others) {
            const auto& pattern=mem.habits[id];
            if(dist(E.players[id],M)<=14)
                moveChances[id]=routes::chances(E,E.players[id],pattern.direction,E.tick-pattern.lastStep);
        }
    }


    Brain(const Engine& e, int seat) : start(clock()), E(e), R(E.R), me(seat), M(E.players[seat]),
        w(E.w), h(E.h), n(w*h), ox(E.orb_x()), oy(E.orb_y()), center(E.idx(ox, oy)), here(E.idx(M.x, M.y)),
        eta(E.orb_here ? 0 : max(0, E.orb_next-E.tick)), tile(n), pit(n), source(n), ring(n) {
        if (!E.tick || int(mem.visited.size()) != n || mem.habits.size() != E.players.size()) {
            mem = Memory(); mem.visited.assign(n, -999); mem.habits.resize(E.players.size());
        }
        for (const auto& p : E.players) if (p.alive && p.team != M.team) {
            enemies.push_back(p.seat); foes++;
            int d = dist(M, p); closest = min(closest, d);
            if (d <= 6) nearby++;
        }
        sort(enemies.begin(), enemies.end(), [&](int a, int b) { return dist(M, E.players[a])<dist(M, E.players[b]); });

        radio.resize(E.players.size());
        for(const auto& p:E.players) if(p.alive && p.seat!=me) {
            others.push_back(p.seat);
            if(p.team==M.team)allies.push_back(p.seat);
        }
        for(int t=0;t<R.team_count;t++)if(E.team_out[t]<0)teamCount++;
        if(int(e.spawn_order.size())>M.team) homeRot=(4*e.spawn_order[M.team])/R.team_count;
        stable_sort(others.begin(),others.end(),[&](int a,int b){
            return dist(M,E.players[a])<dist(M,E.players[b]);
        });
    }

    // Update only on real observations. Count opportunities to walk
    // separately from decisions on which movement was still cooling down.
    void observe() {
        if (mem.lastTick+R.decision_ticks == E.tick && mem.prev.size() == E.players.size()) {
            if(mem.tried>=0 && E.idx(mem.prev[me].x,mem.prev[me].y)==here && firstMove(mem.prev[me])<2) {
                if(mem.tried!=mem.blocked){mem.blocked=mem.tried;mem.blockedTimes=0;}
                if(++mem.blockedTimes>=2){mem.avoid=mem.blocked;mem.avoidUntil=E.tick+10;}
            } else if(E.idx(mem.prev[me].x,mem.prev[me].y)!=here) {
                mem.blockedTimes=0;mem.blocked=-1;
            }
            if(M.dealt>mem.prev[me].dealt){
                mem.lastImpact=E.tick;
                if(E.tick-mem.fireAt<=8 && M.dealt-mem.prev[me].dealt>=9){mem.hits++;mem.misses=0;}
            }
            if(mem.fireAt+8==E.tick && mem.lastImpact<=mem.fireAt)mem.misses++;
            if(closest<=6)mem.lastClear=E.tick;
            for (int id : others) {
                auto& p = E.players[id];
                auto& q = mem.prev[id];
                auto& history = mem.habits[id];
                if (firstMove(q)<2 && q.stun <= 1) {
                    bool stepped = dist(p, q) == 1 && p.move_cd >= 2;
                    history.decisions++;
                    if (stepped) {
                        history.moved++;
                        int d = E.face_towards(q.x, q.y, p.x, p.y);
                        history.straight = d == history.direction && E.tick-history.lastStep <= 6 ? history.straight+1 : 1;
                        history.direction = d; history.lastStep = E.tick;
                    }
                    for (auto& s : mem.flying) if (s.owner != id && s.t1<E.tick+1 && dist(q, s.x, s.y) == 0 &&
                       (s.skill == SK_FIREBALL || s.skill == SK_STRIKE || s.skill == SK_SPEAR)) {
                        history.confronted++;
                        if (!stepped && dist(q, p) == 0) history.stayed++;
                        break;
                    }
                }
            }
        }
        for (auto& rain : E.rains) if (rain.t0 >= E.tick-R.decision_ticks) mem.habits[rain.owner].rain++;
        for(int j:enemies)if(E.players[j].charge>=4 && dist(M,E.players[j])<=14)mem.enemyGuns=E.tick;
        for(auto& shot:E.shots)if(shot.skill==SK_SPEAR && E.players[shot.owner].team!=M.team &&
             dist(M,shot.x,shot.y)<=4)mem.guardAt=E.tick;
        mem.lastTick = E.tick;
        mem.flying = E.shots;
    }

    vector<double> paths(int st, bool backwards = false) const {
        vector<double> cost(n, INF);
        priority_queue<pair<double, int>, vector<pair<double, int>>, greater<pair<double, int>>> q;
        q.push({0, st}); cost[st] = 0;
        while (!q.empty()) {
            auto [c, i] = q.top(); q.pop();
            if (c>cost[i]) continue;
            int x = i%w, y = i/w;
            for (int d = 0; d<4; d++) {
                int a = x+DX[d], b = y+DY[d];
                if (!E.passable(a, b)) continue;
                int j = E.idx(a, b);
                double t = c+tile[backwards ? i : j];
                if (t<cost[j]) {
                    cost[j] = t;
                    q.push({t, j});
                }
            }
        }
        return cost;
    }

    // Estimate which enemies will prefer to attack us. A cluster with
    // other, closer targets is safer to attack from the edge.
    double pressure(int x, int y) const {
        double heat = 0;
        for (int s : enemies) {
            auto& q = E.players[s];
            int d = dist(q, x, y);
            if (d>8) continue;
            double interest = clamp(.65+.2*(rivalDist[s]-d), .18, 1.);
            double tools = .36;
            if (q.energy(WIND) >= 6) tools += .51;
            if (q.energy(BOLT) >= 4) tools += .51;
            if (q.energy(ICE)>0) tools += .4;
            if (q.energy(FIRE) >= 4 || q.energy(WATER) >= 2) tools += .23;
            heat += tools*interest*clamp((8.-d)*.29, 0., 1.4);
        }
        return heat;
    }

    // Reverse the travel times from the interior. A narrow isthmus may
    // disappear before either endpoint is reached by the ring.
    void ringRoutes() {
        leaveBy.assign(n, -1000);
        escape.assign(n, 1000);
        priority_queue<pair<int, int>> q;
        // Only seed the central refuge. Seeding outer islands that
        // survive the next shrink can overlook an earlier loss of access.
        int inner = E.passable(ox, oy) ? 0 : 1;
        for (int i = 0; i<n; i++) if (cheb(i%w, i/w, ox, oy) <= inner && ring[i]>0 && E.passable(i%w, i/w)) {
            leaveBy[i] = ring[i];
            q.push({leaveBy[i], i});
        }
        while (!q.empty()) {
            auto [slack, i] = q.top(); q.pop();
            if (slack != leaveBy[i]) continue;
            int dt = E.is_water(E.cells[i]) ? R.water_move_ticks : R.move_ticks;
            for (int d = 0; d<4; d++) {
                int x = i%w+DX[d], y = i/w+DY[d];
                if (!E.passable(x, y)) continue;
                int j = E.idx(x, y);
                int latest = min(ring[j], slack-dt);
                if (latest>leaveBy[j]) {
                    leaveBy[j] = latest; q.push({latest, j});
                }
            }
        }
        if (leaveBy[here]>65) return;
        // A temporary ice wall or a destroyed bridge may seal off the
        // centre. Prefer the longest-lived reachable tiles in that case.
        int maxLocal = 0;
        for (int i = 0; i<n; i++) if (fromMe[i] <= 55) maxLocal = max(maxLocal, min(55, ring[i]));
        for (int i = 0; i<n; i++) if (E.passable(i%w, i/w)) {
            if (leaveBy[i]>72 || (leaveBy[here] == -1000 && maxLocal>0 && ring[i] >= maxLocal)) {
                escape[i] = 0;
                q.push({0, i});
            }
        }
        while (!q.empty()) {
            auto [neg, i] = q.top(); q.pop();
            if (-neg != escape[i]) continue;
            int step = (E.is_water(E.cells[i]) ? 5 : 3);
            if (ring[i] <= 2 || E.cells[i].t == MAGMA) step += 26;
            else if (ring[i] <= 9) step += 4;
            if (E.cells[i].burn) step += 6;
            int seat = E.player_at(i%w, i/w);
            if (seat >= 0 && seat != me) step += 12;
            for (int d = 0; d<4; d++) {
                int x = i%w+DX[d], y = i/w+DY[d];
                if (!E.passable(x, y)) continue;
                int j = E.idx(x, y), nd = step-neg;
                if (nd<escape[j]) {escape[j] = nd; q.push({-nd, j}); }
            }
        }
        withdrawing = escape[here]>0 && escape[here]<1000 &&
            leaveBy[here]<max(42, min(61, escape[here]+24));
    }

    void forecast() {
        int until = 0;
        for (auto& s : E.shots) {
            if (s.skill == SK_FIREBALL) until = max(until, s.t1-E.tick);
        }
        if (until<2) return;

        hotAt.assign(n, 10000);
        Sim f; f=E;
        vector<Action> actions(E.players.size());
        for (int k = 0; k <= min(6, until) && !f.finished; k++) {
            f.events.clear();
            bool act = k%R.decision_ticks == 0;
            f.step(act ? actions.data() : nullptr);
            if (k<2) continue;
            for (int i = 0; i<n; i++) {
                auto& cell = f.cells[i];

                if (cell.burn>0 && !E.cells[i].burn) hotAt[i] = min(hotAt[i], E.tick+k);
            }
        }
    }

    void dryPaths() {
        shore.assign(n,99);
        conductivity.assign(n,0.);
        bool dangerous=false;
        for(int id:enemies) {
            const auto& q=E.players[id];
            if(q.energy(BOLT)>=R.spear_min || q.charge>0)dangerous=true;
        }
        if(!dangerous && E.shots.empty())return;
        vector<int> queue;
        queue.reserve(n);
        for(int i=0;i<n;++i){
            if(!E.passable(i%w,i/w)||E.is_water(E.cells[i])||E.burning(E.cells[i])||ring[i]<8)continue;
            int occupant=E.player_at(i%w,i/w);
            if(occupant>=0 && occupant!=me) continue;
            shore[i]=0; queue.push_back(i);
        }
        for(size_t head=0;head<queue.size();++head){
            int i=queue[head];
            for(int d=0;d<4;++d){
                int a=i%w+DX[d],b=i/w+DY[d];
                if(!E.is_water(a,b))continue;
                int j=E.idx(a,b);
                if(shore[j]>shore[i]+1){shore[j]=shore[i]+1;queue.push_back(j);}
            }
        }
        vector<bool> seen(n,false);
        for(int a=max(0,M.x-3);a<=min(w-1,M.x+3);++a)for(int b=max(0,M.y-3);b<=min(h-1,M.y+3);++b){
            if(seen[E.idx(a,b)]||!E.is_water(a,b))continue;
            auto pool=E.water_component(a,b);
            for(int i:pool)seen[i]=true;
            double threat=0;
            for(int id:enemies) {
                const auto& q=E.players[id];
                int minD=100;
                for(int i:pool)minD=min(minD,dist(q,i%w,i/w));
                if(minD==0)continue;
                if(q.charge>=R.spear_min&&minD<=R.spear_range(q.charge))threat+=1.3;
                if(q.energy(BOLT)>=R.cost[BOLT]&&minD<=R.range[BOLT])threat+=active(q,2)?.85:.4;
                if(q.energy(BOLT)>=R.chain_cost&&dist(q,M)<=R.chain_range+2)threat+=.4;
            }
            if(pool.size()>=10 && threat>0)threat+=.55;
            for(int i:pool)conductivity[i]=min(3.,threat);
        }
    }


    void targetPriority() {
        urgency.assign(E.players.size(),0);
        marks.assign(E.players.size(),0);
        double high=-20;
        for(int i:enemies){
            auto& p=E.players[i];
            int d=dist(M,p);
            double lock=0;
            for(int j:allies){
                if(radio[j].target==i)lock+=1.;
                else if(dist(E.players[j],p)<=5)lock+=.26;
            }
            marks[i]=min(1.7,lock);
            urgency[i]=clamp((50.-p.hp+.42*p.burning)/40.,0.,1.25);
            double score=2.*(8-d)+min(18.,max(0.,(96.-p.hp)*.16))+4*lock;
            score+=3.*(p.root>=4)+2.*p.charging+4.*(p.hp<=24);
            if(p.hp<=10)score+=5.;
            if(d>10)score-=12;
            if(score>high){high=score;priority=i;}
        }
    }
    void mapInfo() {
        int pits = 0;
        grouped = teamCount>2;
        focus.assign(n, 0);
        rivalDist.assign(E.players.size(), 25);
        if (grouped) for (int s : enemies) {
            auto& q = E.players[s];
            for (auto& r : E.players) if (r.alive && r.team != q.team && r.seat != me)
                rivalDist[s] = min(rivalDist[s], dist(q, r));
        }
        for (int i = 0; i<n; i++) {
            int x = i%w, y = i/w;
            const auto& c = E.cells[i];
            int el = -1;
            if (c.t == PIT)++pits;
            if(c.t==TOWER)towers.push_back(i);
            if (c.t == BRAZIER || E.burning(c)) el = FIRE;
            if(c.t==MAGMA) el=E.magma_source(x,y);
            if (E.is_water(c)) el = WATER;
            if (c.t == PYLON) {
                el = BOLT;
                nearPylon = min(nearPylon, cheb(x, y, ox, oy));
            }
            if (c.t == VENT) el = WIND;
            if (c.t == CRYSTAL || c.ice || c.wall) el = ICE;
            if (el >= 0) for (int a = x-1; a <= x+1; a++) for (int b = y-1; b <= y+1; b++)
                if (E.inside(a, b)) source[E.idx(a, b)]|=1<<el;
            if (!E.passable(x, y)) continue;
            pit[i] = nearPit(E, x, y);
            int l = E.layer_of(x, y);
            int dt = l>E.last_ring_layer() ? 9999 : E.ring_tick(l)-E.tick;
            ring[i] = dt;
            double cst = E.is_water(c) ? R.water_move_ticks : R.move_ticks;
            if (c.burn>0) cst += min(26, c.burn*2);
            if (dt <= 7 || c.t == MAGMA) cst += 90;
            else if (dt <= 40) cst += (41-dt)*.45;
            if (E.is_water(c) && E.tick>0) {
                for (int id : enemies) if (dist(E.players[id], x, y) <= 7 && E.players[id].energy(BOLT) >= 4) {
                    cst += 4.5;
                    break;
                }
            }
            for(int mate:allies)if(radio[mate].kind==0 && radio[mate].x==x && radio[mate].y==y)cst+=3;
            if (c.t == GRASS || c.t == WOOD) {
                for (int d = 0; d<4; d++) if (E.inside(x+DX[d], y+DY[d])) {
                    auto& q = E.cell(x+DX[d], y+DY[d]);
                    if (E.burning(q) && E.flammable(c)) {cst += 10; break; }
                }
            }
            if (grouped) {
                double exposure = pressure(x, y);
                focus[i] = exposure;
                cst += max(0., exposure-1.6)*1.3;
            }
            int seat = E.player_at(x, y);
            if (seat >= 0 && seat != me) cst += i == center ? 1.5 : 6;
            for (auto& t : E.tornadoes) if (cheb(x, y, t.x, t.y) <= 1) cst += 9;
            if (pit[i] && M.pit_safe <= 3) {
                double r = 0;
                for (int id : enemies) {
                    auto& p = E.players[id];
                    int d = dist(p, x, y);
                    if (p.energy(WIND) >= R.cost[WIND] && d <= 6) r = max(r, 12.);
                    else if (p.energy(WIND)>0 && d <= 3) r = max(r, 5.);
                }
                cst += r;
            }
            if(i==mem.avoid && mem.avoidUntil>E.tick)cst+=10;
            tile[i] = cst;
        }
        manyPits = pits>20;
        // On maps where the pylons are outside the whole fighting area,
        // carrying wind across the bottleneck matters more than a refill.
        outerSources = manyPits && nearPylon>R.range[BOLT];
        sprint = outerSources && E.tick <= R.orb_first+16;
        interior = outerSources && (E.tick >= 42 || dist(M,ox,oy) <= R.range[BOLT]);
        fromMe = paths(here);
        toOrb = paths(center, true);
        if (E.tick >= 21) ringRoutes();
    }

    double reserve(int el, int amount) const {
        if (amount <= 0) return 0;
        switch (el) {
            case BOLT: return 1.85*amount+(amount >= 4 ? 11: 2);
            case WATER: return min(amount, 8)*(M.energy(BOLT) >= 4 ? 1.65: 1.15)+4;
            case FIRE: return min(8, amount)*1.15+5;
            case WIND: return amount*(manyPits ? 1.42: .78)+(amount >= R.cost[WIND] ? 8: 1);
            default: return 1.6;
        }
    }

    double lost(int el) const {
        if (M.nslots<R.slot_cap || M.find_slot(el) >= 0) return 0;
        return reserve(M.slot_el[M.nslots-1], M.slot_en[M.nslots-1]);
    }

    void chartWind() {
        vent = source[here]>>WIND&1;
        for (auto& t : E.tornadoes) if (t.owner == me) liveWind = t.end-E.tick;
        windOnline = M.energy(WIND) >= R.cost[WIND] || liveWind>0;
        if (!windOnline && !vent) return;
        // Distance for a vortex is independent of the caster's movement.
        // Holes and walls partition the map, lava is a useful fire source.
        windPath.assign(n, 1000);
        priority_queue<pair<int, int>, vector<pair<int, int>>, greater<pair<int, int>>> q;
        for (int s : enemies) {
            auto& p = E.players[s];
            int i = E.idx(p.x, p.y);
            int k = p.hp<12 ? -4 : p.hp<25 ? -2 : 0;
            if (p.pit_safe <= 1 && pit[i]) k -= 2;
            if (p.root>2) k--;
            windPath[i] = k;
            q.push({k, i});
        }
        while (!q.empty()) {
            auto [v, i] = q.top(); q.pop();
            if (windPath[i] != v) continue;
            for (int d = 0; d<4; d++) {
                int x = i%w+DX[d], y = i/w+DY[d];
                if (!E.passable(x, y)) continue;
                int j = E.idx(x, y);
                int c = v+(E.is_water(x, y) ? 3 : 2);
                if (c >= windPath[j]) continue;
                windPath[j] = c;
                q.push({c, j});
            }
        }
    }


// 轻量推演副本。下列物理阶段节选自随题提供的 elem-0.19 engine.hpp，
// 去掉观众用的回放事件和无关动画数据，复用其余阶段。只接受候选器检查过的动作。
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wunused-parameter"
struct Sim:Engine {
    using Engine::operator=;
    void apply(Player& p,Action a) {
        p.intent=p.jet_dir=p.shield_dir=p.tornado_x=p.steer_dir=p.rain_x=p.chain_target=-1;
        p.gust_power=p.spray_left=0;
        if(!p.alive)return;
        if(p.stun>0){p.clear_channels();return;}
        int k=a.k,u=a.a,v=a.b,c=p.charge;
        if(k==IDLE)return;
        if(k==CHARGE){
            p.chan_el=-1;
            if(!p.charging){p.charging=true;p.charge_start=tick;p.charge=0;}
            return;
        }
        p.charging=false;p.charge=0;
        if(k==DRAW){if(p.chan_el!=u)start_draw(p,u);return;}
        p.chan_el=-1;
        if(k==MOVE){p.intent=u;return;}
        if(k==SK_STEER){p.spend(WIND,R.steer_cost);p.steer_dir=u;return;}
        p.cd=R.cast_cooldown;
        int el=skill_el(k);
        if(k==SK_FLAME){p.spray_dir=u;p.spray_left=R.decision_ticks;p.intent=v-1;p.cd=R.flame_cooldown;return;}
        if(k==SK_GUST){p.spend(WIND,u);p.gust_power=u;p.cd=R.gust_cooldown;return;}
        if(k==SK_JET){p.spend(WATER,R.jet_cost);p.jet_dir=u;p.jet_charge=c>=R.spear_min?c:0;if(!p.jet_charge)p.cd=R.jet_cooldown;return;}
        if(k==SK_FREEZE){p.spend(ICE,a.n);pending_freezes.push_back({p.seat,p.x,p.y,u,v,a.n,tick,tick+R.freeze_delay});return;}
        if(k==SK_CHAIN){p.spend(BOLT,R.chain_cost);p.chain_target=u;return;}
        if(k==SK_RAIN){p.spend(WATER,R.rain_cost);p.rain_x=u;p.rain_y=v;return;}
        if(k!=SK_SPEAR)p.spend(el,R.cost[el]);
        if(k==SK_TORNADO){p.tornado_x=u;p.tornado_y=v;return;}
        if(k==SK_SHIELD){p.shield_dir=u;return;}
        Shot q;q.id=next_shot_id++;q.el=el;q.skill=k;q.owner=p.seat;
        q.x0=p.x;q.y0=p.y;q.x=u;q.y=v;q.t0=tick;
        if(k==SK_SPEAR){q.speed=R.spear_speed(c);q.dmg=R.spear_damage(c);q.t1=tick+(q.len()+q.speed-1)/q.speed;}
        else if(k==SK_STRIKE)q.t1=tick+R.bolt_delay;
        else q.t1=tick+max(1,(q.len()+R.speed[el]-1)/R.speed[el]);
        shots.push_back(q);
    }

    int lotteryTick=-1;
    vector<int> drawing;
    const vector<int>& lottery_order(int now) {
        if(lotteryTick!=now) {drawing=Engine::lottery_order(now);lotteryTick=now;}
        return drawing;
    }
    void run(const Engine& e,const vector<Action>& moves) {
        Engine::operator=(e);
        for(int k=0;k<R.decision_ticks && !finished;++k)step(k?nullptr:moves.data());
    }
    void step(const Action* moves) {
        const int now = tick;
        vector<Hit> hits;
        vector<char> fresh(cells.size(), 0);
        for (Player& p : players) {
            if (!p.alive) continue;
            p.cd = max(0, p.cd - 1);
            p.move_cd = max(0, p.move_cd - 1);
            p.stun = max(0, p.stun - 1);
            if (p.paralysis_safe > 0) --p.paralysis_safe;
            if (p.paralysis > 0 && --p.paralysis == 0) p.paralysis_safe = R.paralysis_safe_ticks;
            p.root_safe = max(0, p.root_safe - 1);
            if (p.tornado_push_safe > 0) --p.tornado_push_safe;
            if (p.root > 0) {
                p.root -= 1;
                if (p.root == 0 && R.root_safe_ticks > 0) p.root_safe = max(p.root_safe, R.root_safe_ticks);
            }
            p.wet = max(0, p.wet - 1);
            p.burning = max(0, p.burning - 1);
            if (p.burning == 0) p.burn_owner = -1;
            p.pit_safe = max(0, p.pit_safe - 1);
        }
        if(moves)for(auto& p:players)apply(p,moves[p.seat]);
        for (SideOrb& s : side_orbs) {
            int layer = layer_of(s.x, s.y);
            if (layer <= last_ring_layer() && now >= ring_tick(layer)) {
                s.here = false;
                s.next_tick = -1;
            }
        }
        move_phase(now);
        orb_phase(now);
        side_orb_phase(now);
        for (Player& p : players) {
            if (!p.alive) continue;
            if (p.chan_el >= 0 && p.chan_start < now) {
                int el = p.chan_el, i = p.find_slot(el);
                if (i < 0 || !source_near(el, p.x, p.y)) {
                    p.chan_el = -1;
                } else {
                    p.slot_en[i] = min(R.energy_cap, p.slot_en[i] + R.draw_per_tick);
                    if (p.slot_en[i] >= R.energy_cap) {
                        p.chan_el = -1;
                    }
                }
            }
            if (p.charging && p.charge < R.spear_max && p.energy(BOLT) >= R.spear_cost) {
                p.spend(BOLT, R.spear_cost);
                p.charge += 1;
            }
        }
        shield_phase(now);
        gust_phase(now, hits, fresh);
        jet_phase(now, hits);
        freeze_phase(now, hits);
        chain_phase(now, hits);
        flame_phase(now, hits, fresh);
        if (!shots.empty()) spear_phase(now, hits);
        tornado_phase(now, hits, fresh);
        rain_phase(now);
        if (!shots.empty()) shield_block_balls(now);
        if (!shots.empty()) land_shots(now, hits, fresh);
        fire_phase(fresh);
        collapse_phase(now, hits);
        for (Cell& c : cells) {
            if (c.puddle > 0) c.puddle -= 1;
            if (c.ice > 0 && --c.ice == 0 && c.t != LAKE) c.puddle = max(c.puddle, R.melt_puddle);
            if (c.wall > 0 && --c.wall == 0) c.puddle = max(c.puddle, R.melt_puddle);
            if (c.steam > 0) c.steam -= 1;
            if (c.zap > 0) c.zap -= 1;
        }
        if (now >= R.ring_start && (now - R.ring_start) % R.ring_every == 0 && ring_layer <= last_ring_layer()) {
            int converted = 0;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    if (layer_of(x, y) != ring_layer) continue;
                    Cell& c = cell(x, y);
                    if (c.t == WALL || c.t == BRAZIER || c.t == PYLON || c.t == CRYSTAL || c.t == VENT) continue;
                    if (c.puddle > 0 || c.t == LAKE || c.ice > 0 || c.wall > 0) c.steam = R.steam_ticks;
                    c.t = MAGMA;
                    c.ice = 0;
                    c.wall = 0;
                    c.hp = 0;
                    c.burn = 0;
                    c.age = 0;
                    c.owner = -1;
                    c.puddle = 0;
                    ++converted;
                }
            ring_layer += 1;
        }
        for (Player& p : players) {
            if (!p.alive) continue;
            const Cell& c = cell(p.x, p.y);
            if (is_water(c)) wet_player(p);
            else if (c.t == MAGMA || c.burn > 0) p.wet = 0;
            if (brazier_near(p.x, p.y)) p.wet = 0;
            if (p.burning > 0) {
                hits.push_back({p.seat, p.burn_owner, R.burning_dpt, C_BURNING, 0});
                if (flammable(cell(p.x, p.y))) ignite(p.x, p.y, p.burn_owner, fresh);
            }
            const Cell& now_c = cell(p.x, p.y);
            if (now_c.t == MAGMA) hits.push_back({p.seat, -1, R.ring_dpt, C_MAGMA, 0});
            else if (now_c.burn > 0) hits.push_back({p.seat, now_c.owner, R.fire_dpt, C_FIRE, 0});
        }
        if(!hits.empty())apply_hits(now, hits);
        for (Player& p : players) p.prune_slots();
        int teams_left = 0;
        for (int t = 0; t < R.team_count; ++t)
            if (team_out[t] < 0) ++teams_left;
        tick = now + 1;
        if (teams_left <= 1) finish(teams_left == 1 ? "last_team" : "all_out");
        else if (tick >= R.max_ticks) finish("time");
    }
    int orb_x() const { return w / 2; }
    int orb_y() const { return h / 2; }
    void orb_phase(int now) {
        if (!orb_here && now >= orb_next) {
            orb_here = true;
        }
        const int seat = orb_here ? player_at(orb_x(), orb_y()) : -1;
        if (seat < 0) return;
        Player& p = players[seat];
        const int before = p.hp;
        p.hp = max(p.hp, min(R.orb_max_hp, p.hp + R.orb_hp));
        for (int i = 0; i < p.nslots; ++i) p.slot_en[i] = R.energy_cap;
        orb_here = false;
        orb_next = now + R.orb_every;
    }
    void side_orb_phase(int now) {
        for (SideOrb& s : side_orbs) {
            if (!s.here) {
                if (s.next_tick < 0 || now < s.next_tick) continue;
                s.here = true;
                s.next_tick = -1;
            }
            int seat = player_at(s.x, s.y);
            if (seat < 0) continue;
            Player& p = players[seat];
            for (int i = 0; i < p.nslots; ++i) p.slot_en[i] = R.energy_cap;
            s.here = false;
            s.next_tick = now + R.orb_every;
        }
    }
    void start_draw(Player& p, int el) {
        int i = p.find_slot(el);
        if (i >= 0) {
            p.touch_slot(i);
        } else if (p.nslots < R.slot_cap) {
            p.slot_el[p.nslots] = el;
            p.slot_en[p.nslots] = 0;
            p.nslots += 1;
        } else {
            int lost = p.slot_el[p.nslots - 1];
            p.slot_el[p.nslots - 1] = el;
            p.slot_en[p.nslots - 1] = 0;
        }
        p.chan_el = el;
        p.chan_start = tick;
    }
    void shield_phase(int now) {
        bool any = false;
        for (const Player& p : players) any = any || (p.alive && p.shield_dir >= 0);
        if (!any) return;
        for (int seat : lottery_order(now)) {
            Player& p = players[seat];
            if (!p.alive || p.shield_dir < 0) continue;
            const int d = p.shield_dir;
            p.shield_dir = -1;
            for (int i : shield_cells(p.x, p.y, d)) {
                Cell& c = cells[i];
                if (c.burn > 0) c.steam = R.steam_ticks;
                c.burn = 0;
                c.age = 0;
                c.owner = -1;
                c.puddle = 0;
                c.ice = 0;
                c.wall = R.wall_ticks;
            }
        }
    }
    void freeze_phase(int now, vector<Hit>& hits) {
        if (pending_freezes.empty() || pending_freezes.front().due > now) return;
        for (int seat : lottery_order(now)) {
            auto it = find_if(pending_freezes.begin(), pending_freezes.end(),
                                   [=](const PendingFreeze& f) { return f.due <= now && f.seat == seat; });
            if (it == pending_freezes.end()) continue;
            const int tx = it->x, ty = it->y, power = it->power;
            const Player& caster = players[seat];
            const int x0 = R.freeze_delay ? it->x0 : caster.x, y0 = R.freeze_delay ? it->y0 : caster.y;
            pending_freezes.erase(it);
            Value victims = ej::arr();
            for (Shot& s : shots) {
                if (s.skill != SK_WATERBALL) continue;
                auto [bx, by] = ball_at(s, now);
                if (cheb(bx, by, tx, ty) > 1) continue;
                s.skill = SK_ICEBALL;
                s.el = ICE;
                s.owner = seat;
            }
            vector<int> area;
            if (is_water(tx, ty)) {
                vector<int> comp = water_component(tx, ty);
                const size_t cap = power * R.freeze_cells;
                if (comp.size() > cap) comp.resize(cap);
                area = comp;
            } else {
                area.push_back(idx(tx, ty));
            }
            for (int i : area)
                freeze_cell(i % w, i / w, seat, hits, victims);
            root_wet_near(tx, ty, 1, seat, hits, victims);
        }
    }
    void fall_in(Player& v, int px, int py, int by, const char* how, vector<Hit>& hits) {
        v.pit_safe = R.pit_safe_ticks;
        add_hit(hits, v.seat, by, R.pit_damage, C_FALL, R.pit_stun);
    }
    void blow_shots(int now) {
        if (barriers.empty()) return;
        vector<Shot> keep;
        for (const Shot& s : shots) {
            bool gone = false;
            if (s.skill == SK_FIREBALL || s.skill == SK_WATERBALL || s.skill == SK_ICEBALL) {
                auto [bx, by] = ball_at(s, now);
                gone = air_power(bx, by) >= shot_weight(s);
            } else if (s.skill == SK_SPEAR) {
                auto [bx, by] = s.at(s.pos);
                gone = air_power(bx, by) >= shot_weight(s);
            }
            if (!gone) keep.push_back(s);
        }
        shots.swap(keep);
        return;
    }
    void gust_phase(int now, vector<Hit>& hits, vector<char>& fresh) {
        barriers.erase(remove_if(barriers.begin(), barriers.end(), [&](const Barrier& b) { return now >= b.end; }),
                       barriers.end());
        bool any = false;
        for (const Player& p : players) any = any || (p.alive && p.gust_power > 0);
        if (!any) {
            if (!barriers.empty()) {
                blow_shots(now);
            }
            return;
        }
        for (int seat : lottery_order(now)) {
            Player& p = players[seat];
            if (!p.alive || p.gust_power <= 0) continue;
            const int power = p.gust_power, r = R.gust_radius(power);
            p.gust_power = 0;
            Barrier bar;
            bar.owner = p.seat;
            bar.x = p.x;
            bar.y = p.y;
            bar.r = r;
            bar.power = power;
            bar.end = now + R.decision_ticks;
            barriers.push_back(bar);
            vector<int> burning_now;
            for (int dy = -r; dy <= r; ++dy)
                for (int dx = -r; dx <= r; ++dx) {
                    int cx = p.x + dx, cy = p.y + dy;
                    if ((dx || dy) && inside(cx, cy) && burning(cell(cx, cy))) burning_now.push_back(idx(cx, cy));
                }
            for (int i : burning_now) {
                int cx = i % w, cy = i / w;
                int sx = cx > p.x ? 1 : cx < p.x ? -1 : 0, sy = cy > p.y ? 1 : cy < p.y ? -1 : 0;
                int nx = cx + sx, ny = cy + sy;
                if (!inside(nx, ny)) continue;
                if (cell(nx, ny).t == TOWER ? flammable(cell(nx, ny)) : wind_can_light(cell(nx, ny)))
                    ignite(nx, ny, p.seat, fresh);
            }
            for (int dy = -r; dy <= r; ++dy)
                for (int dx = -r; dx <= r; ++dx) {
                    int cx = p.x + dx, cy = p.y + dy;
                    if ((dx || dy) && inside(cx, cy) && cell(cx, cy).t == TOWER)
                        damage_tower(cx, cy, (r + 1 - cheb(p.x, p.y, cx, cy)) * R.gust_impact, p.seat, p.x, p.y);
                }
            blow_shots(now);
            vector<pair<int, int>> victims;
            for (const Player& q : players) {
                if (!q.alive || q.seat == p.seat) continue;
                int d = cheb(p.x, p.y, q.x, q.y);
                if (d <= r) victims.push_back({d, q.seat});
            }
            stable_sort(victims.begin(), victims.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            for (const auto& [d, q] : victims) {
                Player& v = players[q];
                const int fx = v.x, fy = v.y, want = r + 1 - d;
                int moved = 0, impact = 0, tx = fx, ty = fy;
                bool fell = false;
                v.wet = 0;
                if (v.root == 0) {
                    const int sx = v.x > p.x ? 1 : v.x < p.x ? -1 : 0, sy = v.y > p.y ? 1 : v.y < p.y ? -1 : 0;
                    for (int k = 0; k < want; ++k) {
                        int nx = v.x + sx, ny = v.y + sy;
                        if (falls_at(v, nx, ny)) {
                            fell = true;
                            ++moved;
                            tx = nx;
                            ty = ny;
                            break;
                        }
                        if (!passable(nx, ny) || player_at(nx, ny) >= 0) break;
                        v.x = tx = nx;
                        v.y = ty = ny;
                        ++moved;
                    }
                    impact = fell ? 0 : (want - moved) * R.gust_impact;
                    if (impact > 0) add_hit(hits, q, p.seat, impact, C_GUST, 0);
                    if (moved > 0) {
                        v.from_x = fx;
                        v.from_y = fy;
                        v.move_start = now;
                        v.move_len = moved;
                    }
                }
                shove_interrupt(v);
                if (fell) fall_in(v, tx, ty, p.seat, "gust", hits);
                if (moved > 0 && v.team != p.team && v.alive) {
                    v.last_enemy = p.seat;
                    v.last_enemy_tick = now;
                }
            }
            p.wet = 0;
            vector<pair<Tornado, const char*>> gone;
            vector<Tornado> stay;
            for (Tornado t : tornadoes) {
                const int d = cheb(p.x, p.y, t.x, t.y);
                if (d > r) {
                    stay.push_back(t);
                    continue;
                }
                const int fx = t.x, fy = t.y;
                const int sx = t.x > p.x ? 1 : t.x < p.x ? -1 : 0, sy = t.y > p.y ? 1 : t.y < p.y ? -1 : 0;
                const char* why = nullptr;
                for (int k = 0; k < r + 1 - d && (sx || sy) && !why; ++k) {
                    const int nx = t.x + sx, ny = t.y + sy;
                    if (!inside(nx, ny)) break;
                    if (cell(nx, ny).t == PIT) why = "pit";
                    else if (cell(nx, ny).t == MAGMA) why = "magma";
                    else if (!passable(nx, ny)) break;
                    t.x = t.px = nx;
                    t.y = t.py = ny;
                }
                int cut = 0;
                if (players[t.owner].team != p.team) {
                    cut = power * R.gust_cut;
                    t.end -= cut;
                    if (!why && t.end <= now) why = "blown";
                }
                if (why) gone.push_back({t, why});
                else stay.push_back(t);
            }
            tornadoes.swap(stay);
            for (const auto& [t, why] : gone) tornado_gone(t, why);
        }
    }
    void tornado_phase(int now, vector<Hit>& hits, vector<char>& fresh) {
        for (int seat : lottery_order(now)) {
            Player& p = players[seat];
            if (!p.alive || p.tornado_x < 0) continue;
            for (size_t i = 0; i < tornadoes.size(); ++i)
                if (tornadoes[i].owner == p.seat) {
                    tornado_gone(tornadoes[i], "replaced");
                    tornadoes.erase(tornadoes.begin() + static_cast<long>(i));
                    break;
                }
            Tornado t;
            t.id = next_tornado_id++;
            t.owner = p.seat;
            t.x = t.px = p.tornado_x;
            t.y = t.py = p.tornado_y;
            t.t0 = now;
            t.end = now + R.tornado_ticks;
            t.next_move = now;
            t.heading = -1;
            t.dir = 0;
            p.tornado_x = -1;
            tornadoes.push_back(t);
        }
        if (tornadoes.empty()) return;
        for (Tornado& t : tornadoes) {
            Player& o = players[t.owner];
            if (o.alive && o.steer_dir >= 0) {
                t.heading = o.steer_dir;
                o.steer_dir = -1;
                t.end = min(now + R.tornado_ticks, t.end + R.steer_refill);
            }
        }
        vector<Tornado> keep;
        for (Tornado t : tornadoes) {
            if (now >= t.end) {
                tornado_gone(t, "expired");
                continue;
            }
            if (now == t.next_move) {
                t.px = t.x;
                t.py = t.y;
                if (now > t.t0 && t.heading >= 0) {
                    const int d = t.heading;
                    t.dir = d;
                    if (passable(t.x + DX[d], t.y + DY[d])) {
                        t.x += DX[d];
                        t.y += DY[d];
                    } else {
                        t.heading = -1;
                    }
                }
                t.next_move = now + R.tornado_move;
                tornado_act(t, now, hits, fresh);
            }
            keep.push_back(t);
        }
        tornadoes.swap(keep);
    }
    void tornado_gone(const Tornado& t, const char* why) {
    }
    void tornado_act(Tornado& t, int now, vector<Hit>& hits, vector<char>& fresh) {
        Cell& c = cell(t.x, t.y);
        if (c.t == MAGMA || c.burn > 0) t.kind = TK_FIRE;
        else if (is_water(c)) t.kind = TK_WATER;
        if (t.kind == TK_FIRE) ignite(t.x, t.y, t.owner, fresh);
        else if (t.kind == TK_WATER) splash(t.x, t.y);
        const int dmg = t.kind == TK_FIRE ? R.tornado_fire_damage : t.kind == TK_STORM ? R.storm_damage : R.tornado_damage;
        vector<int> inside_area;
        for (const Player& v : players)
            if (v.alive && cheb(v.x, v.y, t.x, t.y) <= R.tornado_radius) inside_area.push_back(v.seat);
        stable_sort(inside_area.begin(), inside_area.end(), [&](int a, int b) {
            const Player& pa = players[a];
            const Player& pb = players[b];
            return cheb(pa.x, pa.y, t.x, t.y) < cheb(pb.x, pb.y, t.x, t.y);
        });
        for (int seat : inside_area) {
            Player& v = players[seat];
            add_hit(hits, v.seat, t.owner, dmg, C_TORNADO, 0);
            if (t.kind == TK_WATER) wet_player(v);
            else if (t.kind == TK_FIRE) ignite_player(v, t.owner);
            const int fx = v.x, fy = v.y;
            int tx = fx, ty = fy;
            if (v.root == 0 && v.tornado_push_safe == 0) {
                const int to = throw_target(t, v);
                if (to >= 0) {
                    v.tornado_push_safe = R.tornado_push_safe_ticks;
                    tx = to % w;
                    ty = to / w;
                    if (cell(tx, ty).t == PIT) fall_in(v, tx, ty, t.owner, "tornado", hits);
                    else {
                        v.x = tx;
                        v.y = ty;
                    }
                    v.from_x = fx;
                    v.from_y = fy;
                    v.move_start = now;
                    v.move_len = 1;
                }
            }
            shove_interrupt(v);
        }
    }
    void rain_phase(int now) {
        for (int seat : lottery_order(now)) {
            Player& p = players[seat];
            if (!p.alive || p.rain_x < 0) continue;
            for (size_t i = 0; i < rains.size(); ++i)
                if (rains[i].owner == p.seat) {
                    rain_gone(rains[i], "replaced");
                    rains.erase(rains.begin() + static_cast<long>(i));
                    break;
                }
            Rain r;
            r.id = next_rain_id++;
            r.owner = p.seat;
            r.x = p.rain_x;
            r.y = p.rain_y;
            r.t0 = now + R.rain_delay;
            r.end = r.t0 + R.rain_ticks;
            p.rain_x = -1;
            rains.push_back(r);
        }
        if (rains.empty()) return;
        vector<Rain> keep;
        for (const Rain& r : rains) {
            if (now >= r.end) {
                rain_gone(r, "expired");
                continue;
            }
            if (now < r.t0) {
                keep.push_back(r);
                continue;
            }
            for (int dy = -R.rain_radius; dy <= R.rain_radius; ++dy)
                for (int dx = -R.rain_radius; dx <= R.rain_radius; ++dx) {
                    int cx = r.x + dx, cy = r.y + dy;
                    if (!inside(cx, cy)) continue;
                    Cell& c = cell(cx, cy);
                    if (c.burn > 0) {
                        c.burn = 0;
                        c.age = 0;
                        c.owner = -1;
                        c.steam = R.steam_ticks;
                    }
                    if (c.t == MAGMA) c.steam = R.steam_ticks;
                    if (icy_ground(c.t) && c.ice == 0 && c.wall == 0) c.puddle = R.puddle_ticks;
                    for (Player& q : players)
                        if (q.alive && q.x == cx && q.y == cy) wet_player(q);
                }
            keep.push_back(r);
        }
        rains.swap(keep);
    }
    void rain_gone(const Rain& r, const char* why) {
    }
    void chain_phase(int now, vector<Hit>& hits) {
        bool any = false;
        for (const Player& p : players) any = any || (p.alive && p.chain_target >= 0);
        if (!any) return;
        for (int seat : lottery_order(now)) {
            Player& p = players[seat];
            if (!p.alive || p.chain_target < 0) continue;
            int cur = p.chain_target;
            p.chain_target = -1;
            vector<char> hurt(players.size(), 0);
            int dmg = R.chain_damage;
            {
                const Player& q = players[cur];
                if (!q.alive || cheb(p.x, p.y, q.x, q.y) > R.chain_range) cur = -1;
            }
            for (int hop = 0; cur >= 0 && hop <= R.chain_hops && dmg > 0; ++hop) {
                Player& v = players[cur];
                int zcells = 0;
                if (is_water(v.x, v.y)) {
                    vector<int> comp;
                    vector<int> dist = water_distances(v.x, v.y, &comp);
                    zcells = static_cast<int>(comp.size());
                    for (int i : comp) cells[i].zap = R.zap_ticks;
                    for (const Player& q : players) {
                        if (!q.alive) continue;
                        int wd = dist[static_cast<size_t>(idx(q.x, q.y))];
                        if (wd >= 0) {
                            add_hit(hits, q.seat, p.seat, R.zap_damage_at(dmg, wd), C_ZAP, R.zap_stun_at(wd));
                            hurt[q.seat] = 1;
                        }
                    }
                } else {
                    add_hit(hits, v.seat, p.seat, dmg, C_CHAIN, v.wet > 0 ? R.zap_stun : 0);
                    hurt[v.seat] = 1;
                    cell(v.x, v.y).zap = R.zap_ticks;
                }
                int best = -1;
                for (const Player& q : players) {
                    if (!q.alive || q.team == p.team || hurt[q.seat]) continue;
                    if (cheb(q.x, q.y, v.x, v.y) > R.chain_jump) continue;
                    if (best < 0) {
                        best = q.seat;
                        continue;
                    }
                    const Player& b = players[best];
                    int dq = cheb(q.x, q.y, v.x, v.y), db = cheb(b.x, b.y, v.x, v.y);
                    if (dq < db || (dq == db && lottery(now, q.seat) < lottery(now, best))) best = q.seat;
                }
                cur = best;
                dmg = dmg * R.chain_decay / 100;
            }
        }
    }
    void damage_tower(int x, int y, int amount, int attacker, int fx, int fy) {
        Cell& c = cell(x, y);
        if (c.t != TOWER || c.hp <= 0 || amount <= 0) return;
        c.hp -= amount;
        c.hit_by = attacker;
        c.hit_fx = fx;
        c.hit_fy = fy;
    }
    void collapse_phase(int now, vector<Hit>& hits) {
        for (int i = 0; i < static_cast<int>(cells.size()); ++i) {
            Cell& c = cells[i];
            if (c.t != TOWER || c.hp > 0) continue;
            const int x = i % w, y = i / w;
            int d;
            if (c.hit_fx >= 0 && (c.hit_fx != x || c.hit_fy != y)) d = face_towards(c.hit_fx, c.hit_fy, x, y);
            else d = static_cast<int>(lottery(now, 5000 + i) % 4);
            const bool was_burning = c.burn > 0;
            const int fire_owner = c.owner, by = c.hit_by;
            auto blocks_collapse = [&](int cx, int cy) {
                if (!inside(cx, cy)) return true;
                const Cell& n = cell(cx, cy);
                return n.t == WALL || n.t == WOOD || n.t == BRAZIER || n.t == PYLON || n.t == CRYSTAL || n.t == VENT ||
                       n.t == TOWER || n.wall > 0;
            };
            vector<int> line{i};
            vector<char> seen(cells.size(), 0);
            seen[i] = 1;
            auto add_cell = [&](int cx, int cy) {
                if (blocks_collapse(cx, cy)) return;
                int ci = idx(cx, cy);
                if (!seen[ci]) {
                    seen[ci] = 1;
                    line.push_back(ci);
                }
            };
            const int side = (d + 1) % 4;
            int tip_x = x, tip_y = y;
            for (int k = 1; k <= R.tower_fall; ++k) {
                int cx = x + DX[d] * k, cy = y + DY[d] * k;
                if (blocks_collapse(cx, cy)) break;
                add_cell(cx, cy);
                tip_x = cx;
                tip_y = cy;
                if (R.tower_fall_width >= 3) {
                    add_cell(cx + DX[side], cy + DY[side]);
                    add_cell(cx - DX[side], cy - DY[side]);
                }
            }
            if (R.tower_fall_width == 2 && (tip_x != x || tip_y != y)) {
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        add_cell(tip_x + dx, tip_y + dy);
            }
            for (int j : line) {
                Cell& f = cells[j];
                if (f.t != MAGMA) {
                    f.t = RUBBLE;
                    f.hp = 0;
                    f.puddle = 0;
                    f.ice = 0;
                    f.wall = 0;
                    f.burn = 0;
                    f.age = 0;
                    f.owner = -1;
                    if (was_burning) {
                        f.burn = R.floor_burn;
                        f.owner = fire_owner;
                    }
                }
                for (const Player& v : players)
                    if (v.alive && v.x == j % w && v.y == j / w) {
                        add_hit(hits, v.seat, by, R.collapse_damage, C_COLLAPSE, R.collapse_stun);
                    }
            }
        }
    }
    void jet_phase(int now, vector<Hit>& hits) {
        bool any = false;
        for (const Player& p : players) any = any || (p.alive && p.jet_dir >= 0);
        if (!any) return;
        for (int seat : lottery_order(now)) {
            Player& p = players[seat];
            if (!p.alive || p.jet_dir < 0) continue;
            const int d = p.jet_dir, charged = p.jet_charge;
            const int volt = charged > 0 ? R.spear_damage(charged) : 0;
            p.jet_dir = -1;
            p.jet_charge = 0;
            int len = 0, victim = -1, doused = 0;
            bool windblock = false;
            for (int k = 1; k <= R.jet_range; ++k) {
                int cx = p.x + DX[d] * k, cy = p.y + DY[d] * k;
                if (inside(cx, cy) && air_power(cx, cy, p.seat) >= R.gust_block_jet) {
                    windblock = true;
                    break;
                }
                if (stops_beam(cx, cy)) {
                    if (inside(cx, cy) && cell(cx, cy).t == TOWER) {
                        Cell& tc = cell(cx, cy);
                        if (tc.burn > 0) {
                            tc.burn = 0;
                            tc.age = 0;
                            tc.owner = -1;
                            tc.steam = R.steam_ticks;
                        }
                        damage_tower(cx, cy, R.jet_damage + volt, p.seat, p.x, p.y);
                    }
                    break;
                }
                len = k;
                int q = player_at(cx, cy);
                if (q >= 0) {
                    victim = q;
                    break;
                }
                Cell& c = cell(cx, cy);
                if (c.burn > 0) {
                    c.burn = 0;
                    c.age = 0;
                    c.owner = -1;
                    c.steam = R.steam_ticks;
                    ++doused;
                } else if (c.t == MAGMA) {
                    c.steam = R.steam_ticks;
                }
            }
            for (int k = 1; k <= len; ++k) {
                Cell& c = cell(p.x + DX[d] * k, p.y + DY[d] * k);
                if (icy_ground(c.t) && c.ice == 0 && c.wall == 0 && c.burn == 0) c.puddle = max(c.puddle, R.jet_wet);
            }
            if (victim >= 0) {
                Player& v = players[victim];
                wet_player(players[victim]);
                const int fx = v.x, fy = v.y;
                int pushed = 0, tx = fx, ty = fy;
                bool fell = false, blocked = false;
                for (int k = 0; k < R.jet_push && v.root == 0 && !fell; ++k) {
                    int nx = v.x + DX[d], ny = v.y + DY[d];
                    fell = falls_at(v, nx, ny);
                    if (!fell && (!passable(nx, ny) || player_at(nx, ny) >= 0)) {
                        blocked = !inside(nx, ny) || cell(nx, ny).t != PIT;
                        break;
                    }
                    tx = nx;
                    ty = ny;
                    if (!fell) {
                        v.x = nx;
                        v.y = ny;
                    }
                    ++pushed;
                }
                const int impact = blocked ? (R.jet_push - pushed) * R.jet_impact : 0;
                add_hit(hits, victim, p.seat, R.jet_damage + impact + volt, volt ? C_SURGE : C_JET, volt ? R.zap_stun : 0);
                v.clear_channels();
                v.intent = -1;
                if (pushed > 0) {
                    v.from_x = fx;
                    v.from_y = fy;
                    v.move_start = now;
                    v.move_len = pushed;
                }
                if (fell) fall_in(v, tx, ty, p.seat, "jet", hits);
            } else {
            }
            if (volt) {
                vector<int> origins;
                for (int k = 1; k <= len; ++k) origins.push_back(idx(p.x + DX[d] * k, p.y + DY[d] * k));
                vector<int> comp;
                vector<int> dist = water_distances(origins, &comp);
                int wet = static_cast<int>(comp.size());
                for (int i : comp) cells[i].zap = R.zap_ticks;
                for (const Player& q : players) {
                    if (!q.alive || q.seat == victim) continue;
                    int wd = dist[static_cast<size_t>(idx(q.x, q.y))];
                    if (wd >= 0) {
                        add_hit(hits, q.seat, p.seat, R.zap_damage_at(volt, wd), C_ZAP, R.zap_stun_at(wd));
                    }
                }
            }
        }
    }
    void flame_phase(int now, vector<Hit>& hits, vector<char>& fresh) {
        bool any = false;
        for (const Player& p : players) any = any || (p.alive && p.spray_left > 0);
        if (!any) return;
        for (int seat : lottery_order(now)) {
            Player& p = players[seat];
            if (!p.alive || p.spray_left <= 0) continue;
            p.spray_left -= 1;
            if (p.energy(FIRE) < R.flame_cost) {
                p.spray_left = 0;
                continue;
            }
            p.spend(FIRE, R.flame_cost);
            const int d = p.spray_dir;
            int len = 0, lit = 0;
            for (int k = 1; k <= R.flame_range; ++k) {
                int cx = p.x + DX[d] * k, cy = p.y + DY[d] * k;
                if (!inside(cx, cy)) break;
                if (air_power(cx, cy, p.seat) >= R.gust_block_flame) break;
                const int t = cell(cx, cy).t;
                if (t == WALL || t == BRAZIER || t == PYLON || t == CRYSTAL || t == VENT) break;
                len = k;
                if (cell(cx, cy).wall > 0) {
                    ignite(cx, cy, p.seat, fresh);
                    break;
                }
                if (t == WOOD || t == TOWER) {
                    if (flammable(cell(cx, cy)) && ignite(cx, cy, p.seat, fresh)) ++lit;
                    break;
                }
                if (ignite(cx, cy, p.seat, fresh)) ++lit;
                for (const Player& q : players)
                    if (q.alive && q.seat != p.seat && q.x == cx && q.y == cy) {
                        hits.push_back({q.seat, p.seat, R.flame_damage, C_FLAME, 0});
                        ignite_player(players[q.seat], p.seat);
                    }
            }
            if (p.flame_tick != now - 1 || p.flame_dir != d) p.flame_first = now;
            p.face = d;
            p.flame_tick = now;
            p.flame_dir = d;
            p.flame_len = len;
        }
    }
    void spear_phase(int now, vector<Hit>& hits) {
        vector<Shot> keep;
        vector<Shot> flying;
        for (const Shot& s : shots) (s.skill == SK_SPEAR && s.t0 < now ? flying : keep).push_back(s);
        if (flying.empty()) return;
        sort(flying.begin(), flying.end(), [&](const Shot& a, const Shot& b) {
            if (a.t0 != b.t0) return a.t0 < b.t0;
            uint64_t la = lottery(now, a.owner), lb = lottery(now, b.owner);
            if (la != lb) return la < lb;
            return a.id < b.id;
        });
        for (Shot s : flying) {
            const int n = s.len();
            bool done = false, blown = false;
            int ex = -1, ey = -1, victim = -1;
            for (int step = 0; step < s.speed && !done; ++step) {
                auto [cx, cy] = s.at(s.pos + 1);
                if (inside(cx, cy) && air_power(cx, cy) >= shot_weight(s)) {
                    blown = true;
                    done = true;
                    break;
                }
                if (stops_beam(cx, cy)) {
                    if (inside(cx, cy) && cell(cx, cy).t == TOWER) damage_tower(cx, cy, s.dmg, s.owner, s.x0, s.y0);
                    auto prev = s.pos > 0 ? s.at(s.pos) : make_pair(s.x0, s.y0);
                    ex = prev.first;
                    ey = prev.second;
                    done = true;
                    break;
                }
                s.pos += 1;
                int q = player_at(cx, cy);
                if (q >= 0 && q != s.owner) {
                    victim = q;
                    ex = cx;
                    ey = cy;
                    done = true;
                } else if (s.pos >= n) {
                    ex = cx;
                    ey = cy;
                    done = true;
                }
            }
            if (blown) {
                continue;
            }
            if (!done) {
                keep.push_back(s);
                continue;
            }
            bool zap = false;
            int zcells = 0;
            const bool reached = s.pos > 0 && (victim >= 0 || s.pos >= n);
            if (reached && is_water(ex, ey)) {
                zap = true;
                vector<int> comp;
                vector<int> dist = water_distances(ex, ey, &comp);
                zcells = static_cast<int>(comp.size());
                for (int i : comp) cells[i].zap = R.zap_ticks;
                for (const Player& p : players) {
                    if (!p.alive) continue;
                    int wd = dist[static_cast<size_t>(idx(p.x, p.y))];
                    if (wd >= 0) {
                        add_hit(hits, p.seat, s.owner, R.zap_damage_at(s.dmg, wd), C_ZAP, R.zap_stun_at(wd));
                    }
                }
            } else if (victim >= 0) {
                add_hit(hits, victim, s.owner, s.dmg, C_SPEAR, players[victim].wet > 0 ? R.zap_stun : R.spear_stun);
                cell(ex, ey).zap = R.zap_ticks;
            }
        }
        shots.swap(keep);
    }
    void shield_block_balls(int now) {
        if (!R.shield_blocks_balls || shots.empty()) return;
        vector<size_t> order;
        for (size_t i = 0; i < shots.size(); ++i) {
            const Shot& s = shots[i];
            if ((s.skill == SK_FIREBALL || s.skill == SK_WATERBALL || s.skill == SK_ICEBALL) && s.t0 < now)
                order.push_back(i);
        }
        if (order.empty()) return;
        sort(order.begin(), order.end(), [&](size_t ia, size_t ib) {
            const Shot& a = shots[ia];
            const Shot& b = shots[ib];
            if (a.t0 != b.t0) return a.t0 < b.t0;
            uint64_t la = lottery(now, a.owner), lb = lottery(now, b.owner);
            if (la != lb) return la < lb;
            return a.id < b.id;
        });
        vector<char> removed(shots.size(), 0);
        for (size_t si : order) {
            const Shot& s = shots[si];
            const int n = s.len();
            if (n <= 0) continue;
            const int spd = max(1, R.speed[s.el]);
            const int k_prev = (now - 1 - s.t0) * spd;
            const int k_cur = min(n, (now - s.t0) * spd);
            for (int k = max(1, k_prev + 1); k <= k_cur; ++k) {
                auto [bx, by] = s.at(k);
                if (!inside(bx, by)) continue;
                Cell& c = cell(bx, by);
                if (c.wall > 0) {
                    if (s.skill == SK_FIREBALL) {
                        if (c.t != LAKE) c.puddle = max(c.puddle, R.melt_puddle);
                        c.wall = 0;
                        c.ice = 0;
                        c.steam = R.steam_ticks;
                    }
                    removed[si] = 1;
                    break;
                }
            }
        }
        vector<Shot> keep;
        keep.reserve(shots.size());
        for (size_t i = 0; i < shots.size(); ++i)
            if (!removed[i]) keep.push_back(shots[i]);
        shots.swap(keep);
    }
    void land_shots(int now, vector<Hit>& hits, vector<char>& fresh) {
        vector<Shot> landing, rest;
        for (const Shot& s : shots) (s.skill != SK_SPEAR && s.t1 == now ? landing : rest).push_back(s);
        shots.swap(rest);
        auto order = [](int el) { return el == WATER ? 0 : el == ICE ? 1 : el == FIRE ? 2 : 3; };
        sort(landing.begin(), landing.end(), [&](const Shot& a, const Shot& b) {
            if (order(a.el) != order(b.el)) return order(a.el) < order(b.el);
            if (a.t0 != b.t0) return a.t0 < b.t0;
            uint64_t la = lottery(now, a.owner), lb = lottery(now, b.owner);
            if (la != lb) return la < lb;
            return a.id < b.id;
        });
        for (const Shot& s : landing) {
            if (s.el == WATER) {
                int extinguished = 0;
                for (int dy = -R.water_radius; dy <= R.water_radius; ++dy)
                    for (int dx = -R.water_radius; dx <= R.water_radius; ++dx) {
                        int cx = s.x + dx, cy = s.y + dy;
                        if (!inside(cx, cy)) continue;
                        if (cell(cx, cy).burn > 0) ++extinguished;
                        splash(cx, cy);
                        for (Player& q : players)
                            if (q.alive && q.x == cx && q.y == cy) wet_player(q);
                    }
                if (R.water_hit_damage > 0 && cell(s.x, s.y).t == TOWER)
                    damage_tower(s.x, s.y, R.water_hit_damage, s.owner, s.x0, s.y0);
                if (R.water_hit_damage > 0 || R.water_splash_damage > 0 || R.water_push > 0) {
                    const int hit_r = max(R.water_push > 0 ? R.water_push_radius : 0, R.water_splash_damage > 0 ? 1 : 0);
                    vector<pair<int, int>> vlist;
                    for (const Player& q : players) {
                        if (!q.alive) continue;
                        const int d = cheb(q.x, q.y, s.x, s.y);
                        if (d <= hit_r) vlist.push_back({d, q.seat});
                    }
                    stable_sort(vlist.begin(), vlist.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
                    for (const auto& [dist, qseat] : vlist) {
                        Player& v = players[qseat];
                        const int base_dmg = dist == 0 ? R.water_hit_damage : (dist <= R.water_push_radius ? R.water_splash_damage : 0);
                        int impact = 0, moved = 0, fx = v.x, fy = v.y, tx = fx, ty = fy;
                        bool fell = false;
                        if (R.water_push > 0 && dist <= R.water_push_radius) {
                            if (v.root == 0) {
                                int sx = 0, sy = 0;
                                if (dist > 0) {
                                    sx = v.x > s.x ? 1 : v.x < s.x ? -1 : 0;
                                    sy = v.y > s.y ? 1 : v.y < s.y ? -1 : 0;
                                } else if (s.x != s.x0 || s.y != s.y0) {
                                    int fd = face_towards(s.x0, s.y0, s.x, s.y);
                                    sx = DX[fd];
                                    sy = DY[fd];
                                }
                                if (sx != 0 || sy != 0) {
                                    bool blocked = false;
                                    for (int k = 0; k < R.water_push && !fell; ++k) {
                                        int nx = v.x + sx, ny = v.y + sy;
                                        fell = falls_at(v, nx, ny);
                                        if (!fell && (!passable(nx, ny) || player_at(nx, ny) >= 0)) {
                                            blocked = !inside(nx, ny) || cell(nx, ny).t != PIT;
                                            break;
                                        }
                                        tx = nx;
                                        ty = ny;
                                        if (!fell) {
                                            v.x = nx;
                                            v.y = ny;
                                        }
                                        ++moved;
                                    }
                                    impact = blocked ? (R.water_push - moved) * R.water_impact : 0;
                                    if (moved > 0) {
                                        v.from_x = fx;
                                        v.from_y = fy;
                                        v.move_start = now;
                                        v.move_len = moved;
                                    }
                                }
                            }
                            shove_interrupt(v);
                            if (v.team != players[s.owner].team && v.alive) {
                                v.last_enemy = s.owner;
                                v.last_enemy_tick = now;
                            }
                        }
                        if (base_dmg + impact > 0) add_hit(hits, v.seat, s.owner, base_dmg + impact, C_WATERBALL, 0);
                        if (fell) fall_in(v, tx, ty, s.owner, "waterball", hits);
                        if (base_dmg > 0 || moved > 0 || impact > 0 || fell) {
                        }
                    }
                }
            } else if (s.el == ICE) {
                Value frozen_people = ej::arr();
                for (const Player& q : players)
                    if (q.alive && q.x == s.x && q.y == s.y) {
                        add_hit(hits, q.seat, s.owner, R.ice_ball_damage, C_ICEBALL, 0);
                    }
                for (int dy = -R.ice_ball_radius; dy <= R.ice_ball_radius; ++dy)
                    for (int dx = -R.ice_ball_radius; dx <= R.ice_ball_radius; ++dx) {
                        int cx = s.x + dx, cy = s.y + dy;
                        if (inside(cx, cy)) freeze_cell(cx, cy, s.owner, hits, frozen_people);
                    }
                root_wet_near(s.x, s.y, R.ice_ball_radius, s.owner, hits, frozen_people);
            } else if (s.el == FIRE) {
                int lit = 0;
                if (ignite(s.x, s.y, s.owner, fresh)) ++lit;
                for (int d = 0; d < 4; ++d) {
                    int cx = s.x + DX[d], cy = s.y + DY[d];
                    if (inside(cx, cy) && ignite(cx, cy, s.owner, fresh)) ++lit;
                }
                if (R.fire_radius == 1) {
                    for (int dx : {-1, 1}) for (int dy : {-1, 1}) {
                        int cx = s.x + dx, cy = s.y + dy;
                        if (inside(cx, cy) && ignite(cx, cy, s.owner, fresh)) ++lit;
                    }
                }
                for (const Player& p : players)
                    if (p.alive && p.x == s.x && p.y == s.y) {
                        add_hit(hits, p.seat, s.owner, R.fire_hit_damage, C_HIT, 0);
                        ignite_player(players[p.seat], s.owner);
                    }
                if (cell(s.x, s.y).t == TOWER) damage_tower(s.x, s.y, R.fire_hit_damage, s.owner, s.x0, s.y0);
            } else {
                strike_tornadoes(s);
                if (is_water(s.x, s.y)) {
                    vector<int> comp;
                    vector<int> dist = water_distances(s.x, s.y, &comp);
                    for (int i : comp) cells[i].zap = R.zap_ticks;
                    for (const Player& p : players) {
                        if (!p.alive) continue;
                        int wd = dist[static_cast<size_t>(idx(p.x, p.y))];
                        if (wd >= 0) {
                            add_hit(hits, p.seat, s.owner, R.zap_damage_at(R.zap_damage, wd), C_ZAP, R.zap_stun_at(wd));
                        }
                    }
                } else {
                    for (const Player& p : players)
                        if (p.alive && p.x == s.x && p.y == s.y) {
                            add_hit(hits, p.seat, s.owner, R.strike_damage, C_STRIKE, R.strike_stun);
                        }
                    bool lit = flammable(cell(s.x, s.y)) && ignite(s.x, s.y, s.owner, fresh);
                    if (cell(s.x, s.y).t == TOWER) damage_tower(s.x, s.y, R.strike_damage, s.owner, s.x0, s.y0);
                    cell(s.x, s.y).zap = R.zap_ticks;
                }
            }
        }
    }
    void strike_tornadoes(const Shot& s) {
        for (Tornado& t : tornadoes)
            if (cheb(t.x, t.y, s.x, s.y) <= R.storm_radius && t.kind != TK_STORM) {
                t.kind = TK_STORM;
            }
    }
};
#pragma GCC diagnostic pop
    // 每个目标有一个预期收益，扣去绕路、丢槽、危险和离队的代价。
    // 到同一目标再反向寻一次路。战斗搜索可以随时脱离这条路径。
    bool midSafe()const{
        int close=0;
        for(int j:enemies)close+=dist(E.players[j],ox,oy)<=3;
        return close<=2;
    }
    void strategy(bool full=true){
        first=full;
        duelMode=(teamCount<=2);
        hostileGuns=R.team_count>2 && (E.tick-mem.enemyGuns<=30 || E.tick-mem.guardAt<=45);
        mapInfo();targetPriority();chartWind();
        if(full){dryPaths();forecast();}
        for(auto& cloud:E.rains)if(E.players[cloud.owner].team!=M.team)antiRain=true;
        const int b=M.energy(BOLT),f=M.energy(FIRE),a=M.energy(WATER),v=M.energy(WIND);
        int stock[EL_COUNT]={8,7,12,3,12};
        double want[EL_COUNT]={};
        bool underarmed=b+M.charge<4 && v<6 && f<2 && !liveWind;
        bool opener=E.tick<45 && closest>6;
        int closestMid=100,nearMid=0;
        for(int id:enemies) {
            const auto& q=E.players[id];
            int t=man(q.x,q.y,ox,oy)*3+firstMove(q);
            closestMid=min(closestMid,t);nearMid+=dist(q,ox,oy)<=5;
            if(q.energy(WATER)>=R.rain_cost && dist(M,q)<=8) antiRain=true;
        }
        // Estimate arrival time separately from the route that also prices danger.
        double direct=man(M.x,M.y,ox,oy)*3.+firstMove(M);
        double steps=min(toOrb[here],direct+7.);
        double bestTime=INF;
        for(auto& p:E.players)if(p.team==M.team && p.alive) {
            double est=man(p.x,p.y,ox,oy)*3.+firstMove(p);
            if(p.slot==1)est-=3;
            if(reserveOrb==p.seat)est-=3.5;
            if(p.x==ox && p.y==oy)est=-20;
            if(est<bestTime){bestTime=est;orbRunner=p.seat;}
        }
        if(steps<=eta+8 && eta>=10 && orbRunner!=me &&
          (bestTime>steps+2 || bestTime>=eta+6))orbRunner=me;
        bool late=E.ring_layer>=E.last_ring_layer()-1;
        bool race=orbRunner==me && steps<74 && eta<steps+17 &&
                (eta+14>=steps || steps<=12 || closestMid+9>=steps);
        if(grouped){
            bool armed=b+M.charge>=5 || v>=6 || (f>=3 && a>=2);
            if(steps>10 && (nearMid>=5 || (M.hp<=46 && nearMid>=2)))race=false;
            if(armed && nearMid<=3 && steps<=eta+10 && eta<=steps+15 && M.hp>=54 &&
                   bestTime>=steps-2 && E.player_at(ox,oy)<0){orbRunner=me;race=true;}
            if((underarmed && steps>=17) || (steps>24 && nearMid>=4 && closestMid<steps-6))race=false;
            if(E.tick>=92 && nearMid<=2 && steps<28 && eta<=steps+6 &&
                closestMid+8>steps && M.hp>=40 && bestTime>=steps-3 && E.player_at(ox,oy)<0){
                orbRunner=me;race=true;
            }
        }
        if(late)race=true;
        if(mem.avoid==center && mem.avoidUntil>E.tick && mem.blockedTimes>=3)race=false;
        if(opener && sprint && E.tick<22 && b<8 && v<7)race=false;
        if(grouped && E.tick>110 && E.tick-mem.lastImpact>60 && nearMid<=1 &&
           steps<28 && eta<=steps+9 && (v>=4 || b>=5) && !underarmed && M.hp>=38)race=true;
        if(R.team_count<=2 && !late && steps>9 && !M.charging && closest>=5 && b<7 && v<7 &&
            ((source[here]>>BOLT&1) || (source[here]>>WIND&1)) && (eta>steps+3 || eta+5<steps || bestTime<steps))race=false;
        if(!withdrawing && race)contest=true;
        double wantB=(12-b)*2.+(b<6?21.:b<9?8.:1.)+(underarmed?12.:0.)+(a>=2?4.:0.);
        want[BOLT]=b<12?wantB:0;
        want[WIND]=v<12?1.8*(12-v)+(v<7?(manyPits?30.:16.):6.)+(liveWind?5.:0.)+(f>0&&v<6?4.:0.):0;
        want[FIRE]=f<8?(8-f)*1.3+(f<3?10:1)+(underarmed?9:0)+(v>=6?6:0):0;
        want[WATER]=a<7?(a<2?13:5)+(manyPits?6:0)+(b>=4?8:0)+(M.burning>6?14:0):0;
        want[ICE]=M.energy(ICE)<2 && M.nslots<R.slot_cap?(b>=5?9:4):0;
        if(opener && b+M.charge<8 && v<8) {
            want[BOLT]+=8;want[WIND]+=5;
            if(manyPits && !outerSources)want[WIND]+=14;
            if(outerSources)want[BOLT]+=19;
            if(R.team_count<=2 && !outerSources && nearPylon>4)want[WIND]+=7.;
            if(R.team_count<=2 && !outerSources && E.tick<24 && b<7)want[BOLT]+=4;
        }
        for(int el=0;el<EL_COUNT;el++) {
            double price=lost(el);
            if(price>0){
                int rem=M.slot_el[M.nslots-1];
                want[el]-=price*((el==BOLT||el==WIND)?1.05:1.55);
                if((rem==BOLT && b>=5)||(rem==WIND && v>=6))want[el]-=26;
            }
            if(M.chan_el==el && M.energy(el)<stock[el])want[el]+=6;
        }
        // Avoid spending every refill at a remote pylon after several misses.
        int withoutDamage=E.tick-mem.lastImpact;
        int wait=grouped?70:35;
        advance=closest>5 && E.tick>=34 &&
            (withoutDamage>wait || mem.misses>=2 || (M.hp>70 && !grouped && nearMid && steps>=24));
        together=!grouped && !allies.empty() && E.tick>=20 && closest>6;
        if(together){
            for(int j:allies)for(int k:enemies)if(dist(E.players[j],E.players[k])<=6)advance=true;
        }
        if(mem.avoid==center && mem.avoidUntil>E.tick && underarmed) {
            want[FIRE]+=38.;want[WIND]+=35.;want[BOLT]+=35.;want[WATER]+=20.;
        }
        if(R.team_count<=2 && closest>5 && !M.charging && (b<7 && v<7) &&
           ((source[here]>>BOLT&1) || (source[here]>>WIND&1)))advance=false;
        if(advance && !underarmed && (b+M.charge>=6 || f>=3 || v>=6)){
            for(int el=0;el<EL_COUNT;el++) {
                if(!M.charging && (el==BOLT || el==WIND) && M.chan_el==el && M.energy(el)<9)continue;
                want[el]=min(want[el],1.);
            }
        }
        bool resetWind=R.team_count>2 && E.tick>=46 && closest>5 && E.tick-mem.lastImpact>42 &&
            (vent || liveWind || E.tick-mem.lastWhirl<20) && v>=6;
        if(resetWind){
            want[WIND]=0;
            if(nearPylon<=6 && b<6 && (M.nslots<R.slot_cap || M.slot_el[M.nslots-1]!=WIND))want[BOLT]+=17;
        }
        int nearestAlly=99;
        for(int id:allies)nearestAlly=min(nearestAlly,dist(M,E.players[id]));
        double best=-INF;
        auto propose=[&](int i,double score,int el){
            if(i==mem.dest && el==mem.el)score+=3.4;
            if(score>best){best=score;plan.dest=i;plan.el=el;}
        };
        bool outnumbered=grouped && nearby>=3;
        for(int i=0;i<n;++i) {
            double t=fromMe[i];
            if(t>=120 || ring[i]<t+14)continue;
            if(!leaveBy.empty() && leaveBy[i]<=t+22 && leaveBy[here]>25)continue;
            int x=i%w,y=i/w;
            if(E.cells[i].t==MAGMA)continue;
            double mid=min(75.,toOrb[i]);
            double base=-t*(grouped?.58:.57)-(tile[i]>7?6.:0.);
            int near=0,friendD=99;
            for(int j:enemies)near+=dist(E.players[j],x,y)<=4;
            for(int j:allies)friendD=min(friendD,dist(E.players[j],x,y));
            if(friendD==0)base-=13;
            if(friendD==1 && t>0 && E.tick>15)base-=3.2;
            if(grouped)base-=max(0.,focus[i]-.7)*6.;
            if(near>=2)base-=3.*(near-1);
            if(!allies.empty() && E.tick>30 && friendD>6)
                base-=min(15.,(friendD-6)*(grouped?1.45:2.5));
            if(!allies.empty() && E.tick>32 && nearestAlly>=6 && friendD<6)base+=3;
            if(E.tick<28 && t>0 && (R.team_count==2 || R.team_count==4)){
                int d=(homeRot+1)%4;
                int ahead=(x-M.x)*DX[d]+(y-M.y)*DY[d];
                int lateral=(x-M.x)*DX[(d+1)%4]+(y-M.y)*DY[(d+1)%4];
                base+=clamp((ahead-lateral)*.65,-7.,7.);
            }
            for(int el=0;el<EL_COUNT;el++)if((source[i]>>el&1) && want[el]>0) {
                double s=base+want[el];
                s-=max(0.,35+t-ring[i]);
                s-=max(0.,mid+t-toOrb[here])*(grouped?.13:.27);
                if(!grouped && eta>0 && eta<=steps+38 && orbRunner==me)
                    s-=clamp(t+mid+stock[el]-M.energy(el)+3-eta,0.,45.)*1.1;
                if((el==WIND||el==BOLT) && i==mem.dest && el==mem.el && E.tick<48)s+=4;
                if(el==WIND && v<6 && manyPits)s+=3;
                if(el==BOLT && mid<=22)s+=6;
                if(el==WATER && E.is_water(x,y))s-=9;
                if(el==FIRE && E.cells[i].burn)s-=12;
                if(el==WIND||el==BOLT){
                    if(!opener && !grouped && !underarmed && t>12)
                        s-=min(30.,t*.82+(nearMid?6:0));
                    if(outerSources && E.tick>34 && t>6 && mid>28)s-=32;
                    if((i==here && M.chan_el==el) || t<4)s+=3;
                }
                if((v>=8||b+M.charge>=9) && t>6 && near==0)s-=16;
                if(E.tick>=45 && nearMid && mid>=29 && t>6 && !grouped)s-=15;
                if(M.charge>=4)s-=9;
                if(advance && (!underarmed || b+M.charge>=4) && M.chan_el!=el)s-=18;
                if(opener && (el==BOLT || el==WIND))s+=min(7.,((toOrb[here]-mid)*.24));
                propose(i,s,el);
            }
            double pos=base-mid*(grouped?.22:.32);
            double bestEnemy=-45;
            for(int j:enemies) {
                auto& q=E.players[j]; int d=dist(q,x,y);
                int reach=b+M.charge>=6?(advance?4:5):v>=6?4:f?3:4;
                double z=15.-max(0,d-reach)*(advance?4.6:grouped?2.45:2.9)-max(0,(grouped?4:2)-d)*2.;
                if(d<=5 && v>=6 && nearPit(E,q.x,q.y))z+=6;
                if(d<=7 && (source[i]>>BOLT&1))z+=4;
                if(d<=5 && f>0 && q.energy(FIRE)==0)z+=3;
                if(d<=9)z+=4*marks[j]+13*urgency[j]-(d>6?4.:0.);
                if(d<=5 && q.hp<=18 && b>=6)z+=8;
                if(d<=6 && q.root>=3)z+=5;
                if(underarmed)z-=13;
                if(advance && !underarmed && d<=6)z+=6.;
                if(!grouped && !underarmed && d<=6 && d>=3)z+=4.;
                if(advance && i==here && d>=6)z-=7.;
                bestEnemy=max(bestEnemy,z);
            }
            pos+=bestEnemy;
            if(mem.lastChange+16<E.tick && i==here)pos-=7;
            if(resetWind && (source[i]>>WIND&1))pos-=12.;
            if(resetWind && i==here)pos-=12.;
            if(mid<=16 && eta>0 && eta<steps+29 && !outnumbered)pos+=5;
            if((source[i]>>BOLT&1) && b>=3 && closest<=10)pos+=4;
            if((source[i]>>WIND&1) && windOnline)pos+=4;
            if(grouped && nearMid>=4 && mid<14)pos-=(14-mid)*.75;
            propose(i,pos,-1);
            double toFront=base+6.-mid*.96;
            if(eta>0 && eta<steps+42)toFront+=8;
            if(!grouped && nearMid)toFront+=8;
            if(advance && !underarmed && !grouped)toFront+=8;
            if(orbRunner!=me && mid<7)toFront-=10;
            if(grouped && mid<=13 && nearMid<=2 && eta<steps+20)toFront+=10;
            propose(i,toFront,-1);
        }
        if(plan.dest<0)plan.dest=center;
        plan.pace=plan.el>=0?(underarmed?4.1:3.1):(grouped?2.3:3.);
        if(opener)plan.pace+=1.3;
        if(grouped && !underarmed && !M.charging && closest>=7 && E.tick-mem.lastImpact>=44 && steps>19 && nearMid<=3 && eta<=steps+20 && !withdrawing){plan.dest=center;plan.el=-1;plan.pace=4.8;}
        if(advance && plan.el<0)plan.pace+=2.6;
        if(resetWind)plan.pace+=2.;
        if(grouped && E.tick>90 && E.tick-mem.lastImpact>78 && closest>6 && !underarmed &&
            !withdrawing && plan.el<0 && midSafe() && steps>12 && M.hp>40 && toOrb[here]<74 && !M.charging){
            plan.dest=center;plan.pace=5.8;
        }
        if(race && (!opener || steps+10>=eta || plan.el<0 || late)) {
            plan.dest=center;plan.el=-1;
            plan.pace=eta<=6?10.2:eta<=18?6.6:4.7;
            plan.urgent=true;plan.hold=here==center;
        }
        for(auto& orb:E.side_orbs) {
            if(!orb.here && orb.next_tick<0)continue;
            int i=E.idx(orb.x,orb.y),dt=orb.here?0:orb.next_tick-E.tick;
            double travel=fromMe[i];
            if(travel>=43 || ring[i]<=travel+8 || dt>travel+14)continue;
            double gain=0;
            for(int j=0;j<M.nslots;j++){
                int el=M.slot_el[j];
                gain+=(12-M.slot_en[j])*(el==WIND || el==BOLT?3.5:el==FIRE?1.8:el==WATER?1.:.28);
            }
            if(gain<8 || (contest && steps<18))continue;
            for(int id:allies)if(radio[id].kind==5 && radio[id].x==orb.x && radio[id].y==orb.y)gain-=23;
            double score=gain+10.-travel*.82-(dt>travel?2.:0.);
            if(score>best || (travel<=4 && gain>=13)) {
                sideDest=i;sideETA=dt;plan.dest=i;plan.el=-1;plan.pace=dt<=6?6:4;
                plan.urgent=dt<=8;best=score;
            }
        }
        for(int el=0;el<EL_COUNT;el++)if((source[here]>>el&1) && M.energy(el)<12) {
            double s=.1;
            if(want[el]>1 && M.energy(el)<stock[el]){
                s=min(4.,1.+.069*want[el])+(el==BOLT?1.3:el==WIND?1.:0.);
                if(el==plan.el)s+=1.45;
                if(el==M.chan_el)s+=.7;
                if(el==WATER && b>=4 && a<6)s+=.65;
                if(el==FIRE && f<3)s+=.75;
                if(el==BOLT && b<8)s+=1;
            }
            if(want[el]<0)s=-6;
            if(R.team_count<=2 && (el==BOLT || el==WIND) && el==M.chan_el && M.energy(el)<10 && closest>=6 && !withdrawing && !plan.urgent)s=max(s,5.5);
            if(lost(el)>0 && M.slot_el[M.nslots-1]!=ICE && el!=plan.el)s-=min(13.,.6*lost(el));
            if(plan.urgent && here!=plan.dest && walk(M)<=2)s-=4;
            if(advance && plan.el<0 && !underarmed && walk(M)<=2 && M.energy(el)>=7)s-=3.;
            if(opener && walk(M)<=2 && el!=plan.el && M.energy(el)>0)s=min(s,.3);
            if(closest>8 && walk(M)<=2 && E.tick<70 && el!=plan.el && el!=BOLT && el!=WIND)s=min(s,.25);
            plan.drawPri[el]=s;
        }
        if(mem.stalled>=4 && closest>6 && here!=center && !withdrawing && !M.charging &&
           plan.el<0 && sideDest<0 && toOrb[here]<95 && E.player_at(ox,oy)<0) {
            plan.dest=center;plan.pace=3.65;
        }
        plan.toGoal=paths(plan.dest,true);
        if(withdrawing){
            plan.urgent=true;plan.el=-1;
            plan.pace=leaveBy[here]<=10?12.:7.;
            for(int i=0;i<n;i++)plan.toGoal[i]=escape[i];
            for(double& s:plan.drawPri)s=min(s,.25);
        }
    }
    // A longer aim point can change the rounded digital line at earlier
    // cells. Look for an unobstructed line through the intended victim.
    static bool spearLine(const Engine& e, const Player& p, const Player& q, int power, int& tx, int& ty) {
        int n = dist(p, q), range = e.R.spear_range(power);
        if (n == 0 || n>range) return false;
        int dx = q.x-p.x, dy = q.y-p.y;
        Shot s; s.x0 = p.x; s.y0 = p.y;
        for (int d = n; d <= range; d++) {
            int u = p.x+rdiv(dx*d, n), v = p.y+rdiv(dy*d, n);
            for (int offset = 0; offset<(d == n ? 1 : 3); offset++) {
                int a = offset == 0 ? 0 : offset == 1 ? 1 : -1;
                s.x = u+(abs(dx) == n ? 0 : a); s.y = v+(abs(dx) == n ? a : 0);
                if (!e.inside(s.x, s.y) || s.len() != d || s.at(n) != make_pair(q.x, q.y)) continue;
                bool clear = true;
                for (int k = 1; k<n; k++) {
                    auto [x, y] = s.at(k);
                    if (e.stops_beam(x, y) || e.player_at(x, y) >= 0) {clear = false; break; }
                }
                if (clear) {tx = s.x; ty = s.y; return true; }
            }
        }
        return false;
    }

    // Distinct aim points can give different rounded lines through a
    // target. Estimate occupancy mass on the digital ray and its stop tile,
    // then verify only the useful paths with the actual step simulator.
    mutable vector<double> sight;
    void crossfire(vector<Action>& choices)const{
        int range=R.spear_range(M.charge), speed=R.spear_speed(M.charge);
        const double dmg=R.spear_damage(M.charge);
        vector<double> seats(n),prize(n),danger(n),pool(n);
        vector<int> core(n,-1);
        for(int id:others) {
            auto& p=E.players[id];
            bool ally=p.team==M.team;
            int d=dist(M,p);if(d>range+1 && !E.is_water(p.x,p.y))continue;
            double interest=ally?-1.65:1.+.22*urgency[id]+.13*marks[id];
            if(p.hp<=dmg+1)interest*=ally?1.67:1.55;
            if(p.root>2)interest*=1.+10/dmg;
            if(E.is_water(p.x,p.y)) {
                vector<int> cells;
                auto dist=E.water_distances(p.x,p.y,&cells);
                for(int i:cells)pool[i]+=interest*(R.zap_damage_at(int(dmg),dist[i])/dmg);
            }
            const auto& c=moveChances[id];
            int i=E.idx(p.x,p.y);
            int can=firstMove(p),impact=(d+speed-1)/speed;
            double stand=.72*c[4]+.28*(active(p)?.49:.28);
            if(p.chan_el>=0 || p.charging)stand=max(stand,p.charge>=4?.74:.55);
            if(evasive(id))stand=min(stand,.18);
            if(can>1)stand=1;
            double follow=1;
            if(impact>=2 && can<=impact) {
                follow*=p.energy(ICE)>=R.cost[ICE] && active(p,2)?.27:impact>2?.38:.56;
                if(p.charging && p.charge>=4)follow+=.09;
            }
            if(ally)follow=1.;
            core[i]=id;
            seats[i]+=stand;prize[i]+=stand*interest*follow;
            if(ally)danger[i]+=1.;
            if(can==0 || can==1) {
                for(int k=0;k<4;k++){
                    int x=p.x+DX[k],y=p.y+DY[k];
                    if(!E.passable(x,y)||E.player_at(x,y)>=0)continue;
                    int j=E.idx(x,y);
                    double prob=(1-stand)*(c[k]+.025)/max(.10,1.10-c[4]);
                    if(ally) {
                        prob=max(.08,prob);
                        if(radio[id].kind==0 && radio[id].x==x && radio[id].y==y)prob=max(prob,.5);
                        danger[j]+=.13+prob;
                    }
                    seats[j]+=prob;prize[j]+=prob*interest*follow;
                }
            }
        }
        if(E.is_water(M.x,M.y)){
            for(int i:E.water_component(M.x,M.y))pool[i]-=2.;
        }
        sight.assign(n,0.);
        vector<tuple<double,int,int>> candidates;
        for(int y=max(0,M.y-range);y<=min(h-1,M.y+range);y++)for(int x=max(0,M.x-range);x<=min(w-1,M.x+range);x++){
            Shot z;z.x0=M.x;z.y0=M.y;z.x=x;z.y=y;
            int len=z.len();if(len==0)continue;
            int aim=E.idx(x,y);
            if(seats[aim]==0 && pool[aim]<=0 && E.cell(x,y).t!=TOWER)continue;
            int first=-1;
            double gain=0,prob=1,exposed=0;
            for(int k=1;k<=len;k++){
                auto [a,b]=z.at(k);
                int i=E.idx(a,b);
                if(E.stops_beam(a,b)) {
                    if(E.cells[i].t==TOWER && E.cells[i].hp<=dmg && towerUseful(E,M,a,b))
                        gain+=prob*.53;
                    break;
                }
                if(seats[i]>.07 && first<0)first=i;
                int dt=(k-1)/speed+1;
                double risk=danger[i];
                exposed=max(exposed,prob*risk);
                if(k==len && E.is_water(a,b)){
                    double retention=(dt==1?1.:dt==2?.82:.68);
                    gain+=prob*pool[i]*retention;
                    if(first<0)first=i;
                }else if(E.is_water(a,b) && seats[i]>0) {
                    gain+=prob*clamp(seats[i],0.,1.)*pool[i]*(dt<=1?1.:.76);
                }else gain+=prob*prize[i];
                if(core[i]>=0 && firstMove(E.players[core[i]])>dt)break;
                prob*=max(.10,1-seats[i]*.72);
            }
            double score=(gain-.63*exposed)*dmg;
            sight[aim]=score;
            if(score>1.8 && first>=0)candidates.emplace_back(-score,first,aim);
        }
        sort(candidates.begin(),candidates.end());
        int added=0;
        vector<int> count(n);
        for(auto [neg,cell,i]:candidates) {
            if(count[cell]++>=2)continue;
            Action a{SK_SPEAR,i%w,i/w};
            if(find(choices.begin(),choices.end(),a)!=choices.end())continue;
            choices.push_back(a);
            if(++added>=8)break;
        }
    }
    bool evasive(int id)const{
        auto& p=E.players[id];
        if(E.burning(E.cell(p.x,p.y)))return true;
        for(auto& shot:E.shots)if(shot.t1<=E.tick+2 && shot.x==p.x && shot.y==p.y)return true;
        return false;
    }
    // Estimate how likely a rain caster is to follow a strike. A public cast is authoritative.
    double cover(const Engine& e,int team,int owner,int x,int y,int dt) const {
        if(!e.inside(x,y))return 0;
        const Cell& c=e.cell(x,y);
        if(c.wall>dt || c.ice>dt || !Engine::icy_ground(c.t))return 0;
        for(auto& cloud:e.rains)if(cloud.t0<=e.tick+dt && cloud.end>e.tick+dt &&
                 cheb(x,y,cloud.x,cloud.y)<=R.rain_radius)return 1;
        double best=0;
        if(dt>=R.rain_delay)for(auto& u:e.players)if(u.alive && u.team==team && u.seat!=owner &&
                active(u,dt-R.rain_delay) && u.energy(WATER)>=R.rain_cost && dist(u,x,y)<=R.rain_range+1) {
            double chance=.39;
            if(team==M.team){
                chance=radio[u.seat].kind==6?.09:radio[u.seat].rain?.81:u.slot==1?.68:.49;
                if(dist(u,x,y)<=2)chance*=.36;
            }
            if(dist(u,x,y)>R.rain_range)chance*=.72;
            best=max(best,chance);
        }
        return best;
    }
    bool opensRain(const Shot& s,int id) const {
        if(s.skill!=SK_STRIKE || s.t1-E.tick!=R.rain_delay || E.players[s.owner].team!=E.players[id].team)return false;
        if(id==me)for(int j:allies)if(radio[j].kind==6 && (dist(E.players[j],s.x,s.y)<=4 ||
                    E.is_water(E.players[j].x,E.players[j].y)))return false;
        int mySlot=id%R.team_size;
        if(id!=me || mySlot==1)return true;
        for(int j:allies)if(j!=s.owner && active(E.players[j]) && E.players[j].energy(WATER)>=R.rain_cost &&
                  dist(E.players[j],s.x,s.y)<=R.rain_range &&
                  (E.players[j].slot==1 || (mySlot==0 && E.players[j].slot==2 && radio[j].rain)))return false;
        return true;
    }
    vector<Action> choices(int id,bool opponent) const {
        const Player& p=E.players[id];
        int x=p.x,y=p.y,fire=p.energy(FIRE),bolt=p.energy(BOLT),ice=p.energy(ICE);
        int water=p.energy(WATER),wind=p.energy(WIND);
        vector<Action> a;
        a.reserve(64);
        auto add=[&](Action t){if(find(a.begin(),a.end(),t)==a.end())a.push_back(t);};
        add({});
        if(p.stun>1)return a;
        vector<int> moves;
        if(walk(p)<=2 || (p.root>2 && p.move_cd<=2 && !opponent && !E.shots.empty()))
            for(int d=0;d<4;d++) {
                int u=x+DX[d],v=y+DY[d];
                if(E.passable(u,v) && (E.player_at(u,v)<0 || firstMove(p)==1)){
                    add({MOVE,d}); moves.push_back(d);
                }
            }
        if(!opponent)for(int el=0;el<EL_COUNT;el++)if(el!=p.chan_el && p.energy(el)<R.energy_cap &&
                  E.source_near(el,x,y))add({DRAW,el});
        bool can=active(p);
        if(wind>=R.steer_cost)for(auto& t:E.tornadoes)if(t.owner==id && dist(p,t.x,t.y)<=R.steer_range)
            for(int d=0;d<4;d++)if(d!=t.heading || t.end<=E.tick+8)add({SK_STEER,d});
        vector<int> prey;
        for(auto& q:E.players)if(q.alive && q.team!=p.team)prey.push_back(q.seat);
        stable_sort(prey.begin(),prey.end(),[&](int i,int j){return dist(p,E.players[i])<dist(p,E.players[j]);});
        int close=prey.empty()?99:dist(p,E.players[prey[0]]);
        if(bolt>=R.spear_min && !p.charging && close<=min(15,R.spear_range(min(bolt,R.spear_max))+2))add({CHARGE});
        if(!can)return a;
        bool charged=p.charging && p.charge>=R.spear_min;
        bool threat=false, air=false, conductive=false;
        for(auto& s:E.shots){
            int d=dist(p,s.x,s.y),dt=s.t1-E.tick;
            if(s.skill==SK_STRIKE) {
                if(!opponent && water>=R.rain_cost && d<=R.rain_range+2 && opensRain(s,id)) {
                    vector<pair<double,int>> aims;
                    for(int i=s.x-2;i<=s.x+2;i++)for(int j=s.y-2;j<=s.y+2;j++){
                        if(!E.inside(i,j)||dist(p,i,j)>R.rain_range)continue;
                        double val=0;
                        for(auto& q:E.players)if(q.alive) {
                            int z=dist(q,i,j);
                            if(z<=2)val+=(q.team==p.team?-1.35:1.)*(z==0?6:z==1?4:2);
                        }
                        if(val>0)aims.push_back({-val,E.idx(i,j)});
                    }
                    sort(aims.begin(),aims.end());
                    for(int z=0;z<min(5,int(aims.size()));z++){
                        int i=aims[z].second; add({SK_RAIN,i%w,i/w});
                    }
                }
                if(ice>0 && dt>=R.freeze_delay && d>0 && d<=R.range[ICE] &&
                    E.players[s.owner].team!=p.team && (E.is_water(x,y)||d<=2))add({SK_FREEZE,s.x,s.y,1});
                if(!opponent && dt==0 && water>=R.jet_cost && d<=R.jet_range)add({SK_JET,E.face_towards(x,y,s.x,s.y)});
            }else if(d<=3 || s.skill==SK_SPEAR){threat=air=true;}
            if(s.skill==SK_WATERBALL && ice>0 && dt>=R.freeze_delay){
                auto [u,v]=E.ball_at(s,E.tick+R.freeze_delay);
                if(dist(p,u,v)<=R.range[ICE])add({SK_FREEZE,u,v,1});
            }
        }
        for(auto& t:E.tornadoes)if(dist(p,t.x,t.y)<=4 && E.players[t.owner].team!=p.team)air=true;
        if(wind>0 && (air || close<=4 || (p.wet && !E.pending_freezes.empty()))){
            add({SK_GUST,min(R.gust_max,wind)});
            if(wind>=3 && !opponent)add({SK_GUST,3});
            if(wind>=2 && !opponent)add({SK_GUST,2});
            if(wind>=4 && air)add({SK_GUST,4});
        }
        if(ice>=R.cost[ICE] && (threat || (!opponent && close<=6)))
            for(int d=0;d<4;d++)if(!E.shield_cells(x,y,d).empty())add({SK_SHIELD,d});
        if(water>=R.jet_cost && (charged||close<=R.jet_range+1 || p.burning>0 || (!opponent && water<=4 && close<9)))
            for(int d=0;d<4;d++){
                bool might=charged || p.burning>0;
                for(int j:prey) {
                    const auto& q=E.players[j];int dx=q.x-x,dy=q.y-y;
                    int r=dx*DX[d]+dy*DY[d];
                    if(r>0 && r<=R.jet_range && abs(dx*DY[d]-dy*DX[d])<=(opponent?0:1))might=true;
                }
                if(might && !E.stops_beam(x+DX[d],y+DY[d]))add({SK_JET,d});
            }
        if(fire>=R.flame_cost && close<=R.flame_range+2) {
            auto flame=[&](int u,int v,int step){
                for(int d=0;d<4;d++) {
                    if(E.stops_beam(u+DX[d],v+DY[d]))continue;
                    for(int j:prey) {
                        auto& q=E.players[j];
                        int dx=q.x-u,dy=q.y-v,along=dx*DX[d]+dy*DY[d];
                        int across=abs(dx*DY[d]-dy*DX[d]);
                        if(along>0 && along<=R.flame_range && (across==0 || (!opponent && across==1 && firstMove(q)<2))) {
                            add({SK_FLAME,d,step+1});break;
                        }
                    }
                }
            };
            flame(x,y,-1);
            for(int d:moves)flame(x+DX[d],y+DY[d],d);
        }
        // Direct shots, leading shots and alternative pixels on the same digital line.
        auto aim=[&](const Player& q,int u,int v,bool lead){
            if(!E.passable(u,v))return;
            int d=dist(p,u,v);
            if(!d)return;
            if(charged && d<=R.spear_range(p.charge)) {
                Player r=q; r.x=u;r.y=v;
                int tx=0,ty=0;
                if(spearLine(E,p,r,p.charge,tx,ty))add({SK_SPEAR,tx,ty});
                else if(!opponent) {
                    Shot test;test.x0=x;test.y0=y;test.x=u;test.y=v;
                    bool wall=false;
                    for(int z=1;z<d;z++){auto [xx,yy]=test.at(z);if(E.stops_beam(xx,yy)){wall=true;break;}}
                    if(!wall)add({SK_SPEAR,u,v});
                }
            }
            if(fire>=R.cost[FIRE] && d<=R.range[FIRE])add({SK_FIREBALL,u,v});
            bool wet=E.is_water(u,v);
            if(bolt>=R.cost[BOLT] && d<=R.range[BOLT] && (!lead || wet ||
                   cover(E,p.team,id,u,v,R.bolt_delay)>.15))add({SK_STRIKE,u,v});
            if(ice>0 && q.root<=1 && q.root_safe<=R.freeze_delay+1 && d<=R.range[ICE]){
                add({SK_FREEZE,u,v,1});
                if(wet && ice>=3 && !opponent && !lead)add({SK_FREEZE,u,v,min(ice,5)});
            }
            if(water>=R.cost[WATER] && d<=R.range[WATER] && (!lead || (pit[E.idx(u,v)] || q.charging)))
                add({SK_WATERBALL,u,v});
        };
        for(int j:prey) {
            auto& q=E.players[j];
            int d=dist(p,q);
            if(bolt>=R.chain_cost && d<=R.chain_range)add({SK_CHAIN,j});
            aim(q,q.x,q.y,false);
            if(!opponent && d<=14 && firstMove(q)<2 && !moveChances.empty()) {
                auto& hist=mem.habits[j];
                const auto& c=moveChances[j];
                int dir=int(max_element(c.begin(),c.begin()+4)-c.begin());
                if(c[dir]>.145 || charged)aim(q,q.x+DX[dir],q.y+DY[dir],true);
                if(hist.direction>=0 && E.tick-hist.lastStep<=4 && hist.direction!=dir &&
                        (charged || hist.straight>=2))
                    aim(q,q.x+DX[hist.direction],q.y+DY[hist.direction],true);
                if(charged && d<=R.spear_range(p.charge)+1)for(int k=0;k<4;k++)
                    if(c[k]>.07 && k!=dir)aim(q,q.x+DX[k],q.y+DY[k],true);
            }
            if(E.is_water(q.x,q.y) && (charged || bolt>=R.cost[BOLT])){
                conductive=true;
                int bs=-1,bv=999,bl=-1,bd=999;
                auto comp=E.water_component(q.x,q.y);
                for(int i:comp) {
                    int u=i%w,v=i/w,z=dist(p,u,v);
                    if(z==0)continue;
                    if(z<=R.range[BOLT] && dist(q,u,v)<bd){bl=i;bd=dist(q,u,v);}
                    if(!charged || z>R.spear_range(p.charge))continue;
                    int score=(z-1)/R.spear_speed(p.charge)*9+max(0,man(u,v,q.x,q.y)-3)*5+z;
                    if(score>=bv)continue;
                    Shot s; s.x0=x;s.y0=y;s.x=u;s.y=v;
                    bool clear=true;
                    for(int k=1;k<=z;k++){auto [tx,ty]=s.at(k);if(E.stops_beam(tx,ty)||(k<z&&E.player_at(tx,ty)>=0)){clear=false;break;}}
                    if(clear){bs=i;bv=score;}
                }
                if(bs>=0)add({SK_SPEAR,bs%w,bs/w});
                if(bl>=0 && bolt>=R.cost[BOLT])add({SK_STRIKE,bl%w,bl/w});
            }
            if(!opponent && water>=R.cost[WATER] && d<=R.range[WATER]+1 && q.root<=2 && q.pit_safe<=7)
                for(int u=q.x-1;u<=q.x+1;u++)for(int v=q.y-1;v<=q.y+1;v++) {
                    if(!E.inside(u,v) || dist(p,u,v)>R.range[WATER] || (u==q.x&&v==q.y))continue;
                    int tx=2*q.x-u,ty=2*q.y-v;
                    if(E.inside(tx,ty) && (E.cell(tx,ty).t==PIT || E.cell(tx,ty).t==MAGMA))
                        add({SK_WATERBALL,u,v});
                }
        }
        if(!opponent) {
            if(p.burning>4 || E.burning(E.cell(x,y))) {
                if(water>=R.rain_cost)add({SK_RAIN,x,y});
                if(water>=R.cost[WATER])for(int d=0;d<4;d++){
                    int u=x+2*DX[d],v=y+2*DY[d];
                    if(E.inside(u,v))add({SK_WATERBALL,u,v});
                }
            }
            if(water>=R.jet_cost && (p.burning || conductive || (water<=4 && !E.source_near(WATER,x,y) && bolt>=4)))
                for(int d=0;d<4;d++)if(!E.stops_beam(x+DX[d],y+DY[d]))add({SK_JET,d});
            if(fire>=R.flame_cost && !E.source_near(FIRE,x,y) && (fire<=3 || (wind>=6 && close<=9 && !liveWind)))
                for(int d=0;d<4;d++)if(!E.stops_beam(x+DX[d],y+DY[d]))add({SK_FLAME,d});
            int mid=dist(p,ox,oy);
            if(eta<=8 && mid>1 && mid<=R.range[BOLT] && close<=9){
                if(bolt>=R.cost[BOLT])add({SK_STRIKE,ox,oy});
                if(fire>=R.cost[FIRE] && mid<=R.range[FIRE])add({SK_FIREBALL,ox,oy});
            }
            for(int i:towers) {
                int u=i%w,v=i/w,d=dist(p,u,v);
                if(!towerUseful(E,p,u,v))continue;
                if(charged && d<=R.spear_range(p.charge)) {
                    Player r=p;r.x=u;r.y=v;
                    int tx,ty;if(spearLine(E,p,r,p.charge,tx,ty))add({SK_SPEAR,tx,ty});
                }
                if(d<=R.range[BOLT] && bolt>=R.cost[BOLT])add({SK_STRIKE,u,v});
                if(d<=R.range[FIRE] && fire>=R.cost[FIRE])add({SK_FIREBALL,u,v});
                if(d<=R.range[WATER] && water>=R.cost[WATER] && E.cells[i].hp<=R.water_hit_damage)add({SK_WATERBALL,u,v});
            }
        }
        if (wind >= R.cost[WIND] && close <= R.range[WIND]+6) {
            vector<int> seeds;
            for (const auto& q : E.players) if (q.alive && q.team != p.team && dist(p, q) <= R.range[WIND]+1) {
                bool pitRisk = pit[E.idx(q.x, q.y)] && q.pit_safe <= 1;
                for (int u = q.x-1; u <= q.x+1; u++) for (int v = q.y-1; v <= q.y+1; v++) {
                    if (!E.passable(u, v) || dist(p, u, v)>R.range[WIND]) continue;
                    if (opponent && !pitRisk && !E.burning(E.cell(u, v)) && (u != q.x || v != q.y)) continue;
                    seeds.push_back(E.idx(u, v));
                }
            }
            for (int i : seeds) add({SK_TORNADO, i%w, i/w});
            // Seed on existing fire, then steer it toward a distant opponent.
            if (!opponent && wind>R.cost[WIND] &&
                !(R.team_count>2 && close>5 && E.tick-mem.lastWhirl<34 && E.tick-mem.lastImpact>20)) {
                vector<pair<double, int>> tiles;
                for (int u = x-R.range[WIND]; u <= x+R.range[WIND]; u++)
                    for (int v = y-R.range[WIND]; v <= y+R.range[WIND]; v++) {
                        if (!E.passable(u, v) || dist(p, u, v) <= 1) continue;
                        bool hot = E.burning(E.cell(u, v));
                        double value = -INF;
                        for (auto& q : E.players) if (q.alive && q.team != p.team) {
                            int d = dist(q, u, v);
                            int walk = man(q.x, q.y, u, v);
                            if (d <= 1 || walk>10) continue;
                            bool pitSide = pit[E.idx(q.x, q.y)] && q.pit_safe <= 1;
                            if (!hot && !pitSide && walk>4 && !vent) continue;
                            double rating = (hot ? 10 : 0)+(pitSide ? 5 : 0)-1.9*walk+(q.hp<25 ? 3 : 0);
                            value = max(value, rating);
                        }
                        if (value>-16) tiles.emplace_back(-value, E.idx(u, v));
                    }
                sort(tiles.begin(), tiles.end());
                for (int j = 0; j<min(5, int(tiles.size())); j++) {
                    int i = tiles[j].second;
                    add({SK_TORNADO, i%w, i/w});
                }
            }
        }
        if(charged && !opponent && (duelMode || (hostileGuns && p.charge>=4)))crossfire(a);
        return a;
    }

    // Remaining cost of a status, in hit points. A burning player can
    // extinguish the status with ground water, a water ball or rain.
    double condition(const Engine& e, const Player& p) const {
        if (!p.alive) return 0;
        int x = p.x, y = p.y;
        const Cell& c = e.cell(x, y);
        int wait = firstMove(p);
        double loss = 1.16*max(0, p.root-1)+4.0*(p.stun/2);
        if (c.t == MAGMA) loss += (wait+1.25)*R.ring_dpt+5;
        else if (c.burn) {
            int outlet = 9;
            for (int d = 0; d<4; d++) {
                int u = x+DX[d], v = y+DY[d];
                if (!e.passable(u, v) || e.player_at(u, v) >= 0) continue;
                bool hot = e.burning(e.cell(u, v));
                outlet = min(outlet, hot ? 3 : 0);
            }
            loss += min(wait+outlet*.62+.48, double(c.burn-1))*R.fire_dpt;
        }
        if (p.burning>1) {
            int toWater = 40;
            for (int a = -3; a <= 3; a++) for (int b = -3; b <= 3; b++) {
                int d = abs(a)+abs(b);
                if (d <= 3 && e.is_water(x+a, y+b)) toWater = min(toWater, wait+max(0, d-1)*4);
            }
            double rem = p.burning-1;
            double turns = rem*.81;
            if (toWater<turns) turns = toWater+min(4., (turns-toWater)*.45);
            if (p.energy(WATER) >= R.cost[WATER]) turns = min(turns, 7.+max(p.cd, p.stun));
            loss += turns*R.burning_dpt;
        }
        return loss;
    }
    bool inFall(const Engine& e,int fx,int fy,int x,int y,int u,int v)const {
        int d=e.face_towards(fx,fy,x,y);
        int along=(u-x)*DX[d]+(v-y)*DY[d];
        if(along<1 || along>R.tower_fall || abs((u-x)*DY[d]-(v-y)*DX[d])>R.tower_fall_width/2)return false;
        for(int i=1;i<=along;i++) if(e.stops_beam(x+i*DX[d],y+i*DY[d]))return false;
        return true;
    }
    bool towerUseful(const Engine& e,const Player& p,int u,int v)const{
        for(auto& q:e.players)if(q.alive && q.team!=p.team && inFall(e,p.x,p.y,u,v,q.x,q.y))return true;
        return false;
    }
    double collapseRisk(const Engine& e,int fx,int fy,int x,int y,int dt,const Player& q,bool self)const{
        if(dt>12||!inFall(e,fx,fy,x,y,q.x,q.y))return 0;
        int left=dt-firstMove(q);
        if(left<0)return R.collapse_damage+8.;
        int steps=1+left/R.move_ticks;
        bool escape=false;
        for(int d=0;d<4;d++) {
            int u=q.x+DX[d],v=q.y+DY[d];
            if(e.passable(u,v) && e.player_at(u,v)<0 && !inFall(e,fx,fy,x,y,u,v))escape=true;
        }
        if(steps>=3)return self?3.5:5.;
        if(steps==2)return self?(escape?4.5:9.):(escape?6.:13.);
        return escape?(self?9.:17.):(self?49.:40.);
    }
    double fallWarning(const Engine& e,const Player& q,bool self)const{
        double danger=0;
        for(int i:towers) {
            auto& c=e.cells[i];
            if(c.t!=TOWER || !c.burn || c.hp>24 || c.owner<0)continue;
            auto& src=e.players[c.owner];
            if(!src.alive)continue;
            int dt=(c.hp-1)/R.tower_burn;
            danger+=collapseRisk(e,src.x,src.y,i%w,i/w,dt,q,self);
        }
        return danger;
    }
    // Project the changes to water before a strike. A new rain area,
    // a splash or a freezing cell can change the entire connected component.
    struct Flood{
        vector<int> dd;
        int x=-1,y=-1,dt=0,base=0;
        bool blocked=false;
        double pairChance=0;
        int rx=0,ry=0;
    };
    void floodMap(const Engine& e,const Shot& s,Flood& f)const{
        int u=s.x,v=s.y;
        f.dt=s.t1-e.tick; f.base=R.zap_damage;
        if(s.skill==SK_SPEAR) {
            f.base=s.dmg;
            for(int j=s.pos+1;j<=s.len();++j) {
                auto [a,b]=s.at(j);
                if(e.stops_beam(a,b) || (e.player_at(a,b)>=0 && e.player_at(a,b)!=s.owner) || j==s.len()){
                    u=a;v=b;f.blocked=e.stops_beam(u,v);f.dt=(j-1-s.pos)/max(1,s.speed);break;
                }
            }
        }
        f.x=u;f.y=v;
        if(f.blocked || e.cell(u,v).t==TOWER)return;
        auto wet=[&](int x,int y){
            const auto& c=e.cell(x,y);
            if(c.ice>f.dt || c.wall>f.dt || (!e.icy_ground(c.t) && c.t!=LAKE))return false;
            for(auto& fr:e.pending_freezes)if(fr.due<=f.dt+e.tick && fr.x==x && fr.y==y)return false;
            bool water=c.t==LAKE || c.puddle>f.dt || c.ice>0 || c.wall>0;
            if(!water)for(auto& r:e.rains)if(r.t0<=s.t1 && r.end>e.tick && cheb(x,y,r.x,r.y)<=R.rain_radius)water=true;
            for(auto& ball:e.shots)if(ball.t1<=e.tick+f.dt && (ball.t1<e.tick+f.dt || s.skill==SK_STRIKE)){
                int d=cheb(x,y,ball.x,ball.y);
                if(ball.skill==SK_WATERBALL && d<=R.water_radius)water=true;
                if((ball.skill==SK_FIREBALL||ball.skill==SK_ICEBALL) && d<=1 && c.t!=LAKE)water=false;
            }
            return water;
        };
        bool connected=wet(u,v);
        if(!connected && s.skill==SK_STRIKE) {
            f.pairChance=cover(e,e.players[s.owner].team,s.owner,u,v,f.dt);
            f.rx=u;f.ry=v;
        }
        if(!connected)return;
        f.dd.assign(n,-1);
        vector<int> q;
        q.push_back(e.idx(u,v));f.dd[q[0]]=0;
        for(size_t k=0;k<q.size();k++){
            int i=q[k];
            for(int d=0;d<4;d++){
                int x=i%w+DX[d],y=i/w+DY[d];
                if(!e.inside(x,y))continue;
                int j=e.idx(x,y);
                if(f.dd[j]>=0 || !wet(x,y))continue;
                f.dd[j]=f.dd[i]+1;q.push_back(j);
            }
        }
    }
    double electric(const Engine& e,const Shot& s,const Flood& f,const Player& p,bool self)const{
        int dt=f.dt;
        if(dt<0)return 0;
        if(e.cell(f.x,f.y).t==TOWER){
            int hp=e.cell(f.x,f.y).hp-f.base,delay=hp>0?(hp+1)/2:0;
            if(s.skill==SK_SPEAR && hp>0 && !e.cell(f.x,f.y).burn)return 0;
            return collapseRisk(e,s.x0,s.y0,f.x,f.y,dt+delay,p,self);
        }
        if(f.blocked)return 0;
        bool connected=!f.dd.empty();
        auto at=[&](int x,int y)->double{
            if(connected){
                int z=f.dd[e.idx(x,y)];
                if(z>=0)return R.zap_damage_at(f.base,z);
                return 0.;
            }
            if(f.x==x && f.y==y && (s.skill!=SK_SPEAR || p.seat!=s.owner))return f.base;
            return 0.;
        };
        int d=dist(p,f.x,f.y);
        double harm=at(p.x,p.y);
        double now=harm;
        int left=dt-firstMove(p);
        if(now>0) {
            if(p.root>dt+1)now+=R.shatter_damage;
            if(p.charging && (s.skill==SK_STRIKE || p.wet>dt+1 || connected) && p.paralysis_safe<=dt+1)
                now+=p.charge*1.1;
            double best=now;
            if(left>=0) {
                for(int j=0;j<4;j++) {
                    int x=p.x+DX[j],y=p.y+DY[j];
                    if(!e.passable(x,y)||e.player_at(x,y)>=0)continue;
                    double tax=e.burning(e.cell(x,y))?13.:0.;
                    best=min(best,at(x,y)+tax);
                    if(best>0 && left>=(e.is_water(x,y)?R.water_move_ticks:R.move_ticks))for(int k=0;k<4;k++){
                        int u=x+DX[k],v=y+DY[k];
                        if(e.passable(u,v) && e.player_at(u,v)<0)best=min(best,at(u,v)+tax+2.);
                    }
                }
            }
            double stand= self?.12:clamp(.17+.64*mem.habits[p.seat].dodgeBias()+.09*(p.charging||p.chan_el>=0),.04,.71);
            bool mate=self && p.seat!=me && s.owner==me;
            if(mate)stand=max(stand,connected?(grouped?.59:.78):.54);
            if(dt>=3 && !connected)stand*=mate?.86:.66;
            if(dt>=3 && connected && left>=0 && !self)best*=.78;
            if(mate && connected && radio[p.seat].kind==6)stand=1;
            harm=best+stand*(now-best);
            if(active(p,dt/2*2)){
                if(s.skill==SK_SPEAR && (p.energy(WIND)>=max(2,(s.dmg-R.spear_damage_base)/R.spear_damage_per)||
                     (p.energy(ICE)>=R.cost[ICE]&&d<=1&&s.len()-s.pos>1)))
                    harm*=self?.63:.74;
                if(s.skill==SK_STRIKE && dt>=R.freeze_delay && connected && d>=1 && p.energy(ICE)>0 && p.cd<=1)harm*=.77;
            }
        }
        if(self && p.seat!=me && s.owner==me && connected && R.team_count>2 && harm>1 && p.hp<=harm+10)harm+=10.;
        if(self && p.seat!=me && s.owner==me && connected && R.team_count<=2) {
            if(firstMove(p)<=dt)for(int j=0;j<4;j++) {
                int x=p.x+DX[j],y=p.y+DY[j];
                if(!e.passable(x,y) || e.player_at(x,y)>=0)continue;
                double risk=radio[p.seat].kind==0 && radio[p.seat].x==x && radio[p.seat].y==y?.44:.21;
                harm=max(harm,risk*at(x,y));
            }
            if(harm>1 && p.hp<=harm+10)harm+=10.;
        }
        if(f.pairChance>0 && d<=R.rain_radius && e.cell(p.x,p.y).ice<=dt && e.icy_ground(e.cell(p.x,p.y).t)){
            double value=(d==0?25.:d==1?21.:12.);
            harm+=f.pairChance*max(0.,value-harm);
        }
        return harm;
    }
    double ballRisk(const Engine& e,const Shot& s,const Player& p,bool self)const{
        int d=dist(p,s.x,s.y),dt=s.t1-e.tick;
        if(dt<0)return 0;
        const Cell& c=e.cell(s.x,s.y);
        double tower=0;
        if(c.t==TOWER && s.skill==SK_FIREBALL)tower=collapseRisk(e,s.x0,s.y0,s.x,s.y,dt+max(0,(c.hp-12+1)/2),p,self);
        if(d>1)return tower;
        int left=dt-firstMove(p);
        bool stuck=left<0;
        bool guard=active(p,dt/2*2) && p.energy(WIND)>=(s.skill==SK_FIREBALL?R.gust_block_fireball:R.gust_block_waterball);
        int ways=0,safe=0;
        if(!stuck)for(int j=0;j<4;j++) {
            int x=p.x+DX[j],y=p.y+DY[j];
            if(!e.passable(x,y) || e.player_at(x,y)>=0 || e.burning(e.cell(x,y)))continue;
            ways++;
            if(cheb(x,y,s.x,s.y)>1 || (s.skill==SK_FIREBALL && !dryFlame(e,x,y)))safe++;
        }
        stuck|=!ways;
        double stand=clamp(.21+.60*mem.habits[p.seat].dodgeBias()+.10*(p.chan_el>=0 || p.charging),.05,.72);
        if(self)stand=.075;
        if(left>=3){stand*=.5;safe=ways;}
        if(stuck)stand=.96;
        if(self && p.seat!=me && s.owner==me)stand=max(stand,.55);
        double full=0,fringe=0;
        if(s.skill==SK_FIREBALL) {
            bool dry=dryFlame(e,p.x,p.y);
            if(!d){
                full=R.fire_hit_damage;
                if(dry && p.wet<=dt+1 && p.burning<=4)full+=p.energy(WATER)>=R.cost[WATER]?9:19;
            }
            if(dry && !e.burning(e.cell(p.x,p.y)))full+=stuck?3*min(8,max(1,-left))+4:8;
            fringe=safe?0.:6.2;
        }else if(s.skill==SK_ICEBALL){
            full=(!d?R.ice_ball_damage:0)+(p.root_safe<=dt+1 && p.root<=1?13.:0.);
            fringe=safe?1.:9.;
        }else{
            int dx=dxs(p.x-s.x),dy=dxs(p.y-s.y);
            if(!d){int dir=e.face_towards(s.x0,s.y0,s.x,s.y);dx=DX[dir];dy=DY[dir];}
            full=d?R.water_splash_damage:R.water_hit_damage;
            if(p.root<=dt+1 && (s.x!=s.x0 || s.y!=s.y0 || d))
                full+=pushedDanger(e,p.x,p.y,dx,dy,1,p.pit_safe<=dt+1);
            if(p.charging || p.chan_el>=0)full+=p.charge*.85+1.;
            if(p.burning>dt+2)full-=min(15.,(p.burning-dt)*.62);
            fringe=safe?1.:4.;
            if(!stuck && !self && d==1 && safe)stand=max(stand,.33);
        }
        if(p.root>dt+1 && ((!d && s.skill!=SK_WATERBALL) || s.skill==SK_WATERBALL))full+=R.shatter_damage;
        return tower+(stand*full+(1-stand)*fringe)*(guard?.58:1.);
    }
    double iceRisk(const Engine& e,const PendingFreeze& a,const Player& p,bool self)const{
        int dt=a.due-e.tick;
        if(p.root>1 || p.root_safe>dt+1)return 0;
        int d=dist(p,a.x,a.y);
        bool wet=p.wet>dt+1 || e.is_water(p.x,p.y);
        if(d>1 || (d>0 && !wet))return 0;
        if(!wet && e.cell(p.x,p.y).t==MAGMA)return 0;
        double loss=10.4;
        const Player& owner=e.players[a.seat];
        if(owner.charging || owner.energy(BOLT)>=2)loss+=4.;
        if(owner.energy(FIRE)>0)loss+=2;
        for(auto& q:e.players)if(q.alive && q.team!=p.team && q.seat!=owner.seat &&
           dist(q,p)<=6 && (q.energy(FIRE)>=4||q.energy(BOLT)>=2||q.charging)) {loss+=5;break;}
        if(p.seat==me && p.hp<45)loss+=4.;
        if(firstMove(p)>dt)return loss;
        if(wet && d==0)return loss*(p.energy(WIND)>=1 && active(p) && !e.is_water(p.x,p.y)?.65:.95);
        return loss*(self?.15:(d==0?.30:.44));
    }
    double windCost(const Engine& e, const Tornado& t, const Player& p, bool self) const {
        int dt = t.next_move-e.tick;
        if (t.next_move >= t.end || dt<0) return 0;
        int u = t.x, v = t.y;
        if (t.heading != -1 && e.passable(u+DX[t.heading], v+DY[t.heading])) {
            u += DX[t.heading]; v += DY[t.heading];
        }
        int d = dist(p, u, v);
        double turnRisk = 0;
        if (self && t.owner != p.seat && e.players[t.owner].alive && e.players[t.owner].team != p.team &&
           e.players[t.owner].energy(WIND)>0 && dist(e.players[t.owner],t.x,t.y)<=R.steer_range && dist(p, t.x, t.y) <= 2) {
            double worst = 0;
            for (int j = 0; j<4; j++) {
                int a = t.x+DX[j], b = t.y+DY[j];
                if (!e.passable(a, b) || dist(p, a, b)>1) continue;
                Tornado alt = t; alt.x = a; alt.y = b; alt.heading = j;
                int dest = e.throw_target(alt, p);
                double dmg = 5;
                if ((t.kind == TK_FIRE && !e.is_water(a, b)) || e.burning(e.cell(a, b))) dmg += p.wet>dt ? 4 : 14;
                if (dest >= 0 && p.root <= dt+1 && p.tornado_push_safe<=dt+1) {
                    if (e.cells[dest].t == PIT && p.pit_safe <= dt+1) dmg += R.pit_damage;
                    if (e.cells[dest].t == MAGMA) dmg += 20;
                }
                worst = max(worst, dmg);
            }
            turnRisk = worst*(firstMove(p)<=dt ? .35 : .70);
            if (d>1) return turnRisk;
        }
        if (d>1) return 0;
        bool flame = e.burning(e.cell(u, v)) || (!e.is_water(u, v) && t.kind == TK_FIRE);
        double loss = flame ? 6+(p.wet>dt+1 || p.burning ? 0 : 15) : t.kind == TK_STORM ? 10 : 4;
        if (p.root <= dt+1 && p.tornado_push_safe<=dt+1) {
            Tornado tmp = t; tmp.x = u; tmp.y = v;
            int z = e.throw_target(tmp, p);
            if (z >= 0) {
                auto& c = e.cells[z];
                if (c.t == PIT && p.pit_safe <= dt+1) loss += R.pit_damage;
                if (c.t == MAGMA) loss += 24;
                else if (c.burn>dt) loss += 7;
            } else loss += flame ? 6 : 2.4;
        }
        bool can = firstMove(p) <= dt;
        if (self && can) return max(turnRisk,min(20., loss*(d ? .41 : .67)));
        return max(turnRisk,loss*(!can ? .98 : d ? .5 : .84));
    }

    // A heading persists. Plot the next few steps of our tornado, discounting
    // turns which require spending another action and another wind point.
    double chase(const Engine& e, const Player& p, const Tornado& t) const {
        int initial = t.next_move-e.tick;
        if (t.end <= t.next_move || initial<0) return 0;
        int gusts = dist(p,t.x,t.y)<=R.steer_range ? p.energy(WIND) : 0;
        double best = 0;
        double guide = 0;
        if (!windPath.empty()) {
            int u = t.x, v = t.y;
            if (t.heading >= 0 && e.passable(u+DX[t.heading], v+DY[t.heading])) {
                u += DX[t.heading]; v += DY[t.heading];
            }
            int now = windPath[e.idx(t.x, t.y)];
            int later = windPath[e.idx(u, v)];
            bool flame = t.kind == TK_FIRE || e.burning(e.cell(t.x, t.y));
            if (now <= 26 && later <= 26) {
                if (now >= 5) {
                    guide = clamp(.95*(now-later), -4., 3.);
                    if (e.burning(e.cell(u, v)) && !flame) guide += 4.;
                    if (e.is_water(u, v) && flame) guide -= 6.;
                }
                if (flame) guide += max(1., 8.-.29*now);
                if (now <= 6) guide += 2;
                if (!gusts && !vent && now>6) guide -= 1.8;
            }
        }
        auto pursue = [&](auto && rec, int x, int y, int k, int heading, int level, int en, double tax)->void{
            if (level>3 || t.next_move+R.tornado_move*(level-1) >= t.end) return;
            for (int d = -1; d<4; d++) {
                bool turn = d != heading;
                if (turn && (d == -1 || !en || (level == 1 && initial <= 1))) continue;
                int u = x, v = y, hd = d;
                if (d >= 0 && e.passable(x+DX[d], y+DY[d])) {u += DX[d]; v += DY[d]; }
                else if (turn) continue;
                else hd = -1;
                auto& cell = e.cell(u, v);
                int kind = e.burning(cell) ? TK_FIRE : e.is_water(cell) ? TK_WATER : k;
                double attr = 0;
                for (const auto& q : e.players) if (q.alive) {
                    int dist1 = dist(q, u, v);
                    if (dist1>2) continue;
                    bool ally = q.team == p.team;
                    int manh = man(q.x, q.y, u, v);
                    if (dist1>1) {
                        if (!ally) attr = max(attr, (kind == TK_FIRE ? 7. : 3.)-.5*manh);
                        continue;
                    }
                    double v0 = kind == TK_FIRE ? (q.wet>1 || q.burning>0 ? 10. : 19.) : 6.4;
                    if (q.hp <= 10) v0 += 5;
                    if(!ally && grouped)v0+=urgency[q.seat]*5;
                    if (q.root <= 1 && q.pit_safe <= 1 && q.tornado_push_safe<=initial+1 && pit[e.idx(q.x, q.y)]) {
                        Tornado nt = t; nt.x = u; nt.y = v; nt.heading = hd;
                        int pos = e.throw_target(nt, q);
                        if (pos >= 0 && e.cells[pos].t == PIT) v0 += 24;
                    }
                    if (q.charging || q.chan_el >= 0) v0 += 1.2;
                    if (dist1 == 0) v0 += 2.5;
                    attr += ally ? -v0*1.6 : v0;
                }
                double fee = tax+(turn ? 1.8 : 0);
                if (kind == TK_FIRE) attr += 2;
                if (level>1) attr *= level == 2 ? .61 : .38;
                best = max(best, attr-fee);
                if (level<3 && attr >= -5) rec(rec, u, v, kind, hd, level+1, en-turn, fee);
            }
        };
        pursue(pursue, t.x, t.y, t.kind, t.heading, 1, gusts, 0.);
        return best+guide;
    }

    // Check actual launch cells and throw directions. Proximity to a
    // hole alone does not tell whether the opponent can knock us in.
    double launchRisk(const Engine& e,const Player& p,const Player& q) const {
        bool push=p.root<=1 && p.tornado_push_safe<=1;
        double high=0;
        Tornado t; t.heading=-1; t.owner=q.seat;
        for(int x=p.x-1;x<=p.x+1;x++)for(int y=p.y-1;y<=p.y+1;y++) {
            if(dist(q,x,y)>R.range[WIND] || !e.passable(x,y)) continue;
            bool also=dist(q,x,y)<=1;
            t.x=x;t.y=y;
            int dest=push?e.throw_target(t,p):-1;
            bool hot=e.burning(e.cell(x,y));
            double hurt=0;
            if(hot && p.wet<=1 && p.burning<=4)hurt+=p.energy(WATER)>=6?9:17;
            if(dest>=0) {
                const auto& c=e.cells[dest];
                if(c.t==PIT&&p.pit_safe<=1)hurt+=R.pit_damage;
                if(c.t==MAGMA)hurt+=29;
                if(c.burn)hurt+=7;
            }else if(!push&&p.root>=4)hurt+=5;
            if(also)hurt*=.6;
            high=max(high,hurt);
        }
        return high;
    }

    // Risks and possible follow-up attacks at the next decision.
    double posture(const Engine& e, const Player& p, bool cheap) const {
        if (!p.alive) return 0;
        int x = p.x, y = p.y;
        bool free = firstMove(p) == 0;
        bool casting = active(p);
        bool fire = p.energy(FIRE)>0, jet = p.energy(WATER) >= R.jet_cost;
        bool exposed = p.pit_safe <= 1 && p.root <= 1 && pit[e.idx(x, y)];
        double threat = 0, aim = 0, second = 0;
        int count = 0;
        for (auto& q : e.players) if (q.alive && q.team != p.team) {
            int d = dist(p, q);
            if (d>7) continue;
            double danger = 0, gain = 0;
            bool ready = active(q), slow = firstMove(q)>0;
            bool flames = q.energy(FIRE)>0, gun = q.energy(WATER) >= R.jet_cost;
            int dir = ray(e, q.x, q.y, x, y, R.jet_range, true);
            if (d <= 5 && q.stun <= 1) count++;
            if (ready) {
                if (dir >= 0 && d <= R.flame_range && flames && p.burning<4 && !e.is_water(x, y)) {
                    double val = p.wet>1 && q.energy(FIRE) == 1 ? 4 : 20;
                    if (casting && (jet || p.energy(WIND) >= 2)) val *= .62;
                    danger = max(danger, val*(free ? .21 : .8));
                }
                if (dir >= 0 && gun) {
                    double jetD = 3+(p.root>1 ? 0 : pushedDanger(e, x, y, DX[dir], DY[dir], R.jet_push, p.pit_safe <= 1));
                    if (q.charge >= R.spear_min) jetD += R.spear_damage(q.charge)+4;
                    danger = max(danger, jetD*(free ? .23 : .77));
                }
                if (d <= 1 && q.energy(FIRE) >= R.cost[FIRE]) danger = max(danger, free ? 5. : walk(p)>2 ? 17. : 9.);
                int wq = q.energy(WIND);
                if (wq >= R.cost[WIND] && d<=R.range[WIND]+1) {
                    double hazard=launchRisk(e,p,q);
                    danger=max(danger,hazard*(free?.33:.79));
                }
                if (wq>0 && p.root <= 1 && d <= R.gust_radius(min(wq, R.gust_max))) {
                    int val = pushedDanger(e, x, y, dxs(x-q.x), dxs(y-q.y), R.gust_radius(min(wq, R.gust_max))+1-d, p.pit_safe <= 1);
                    danger = max(danger, val*(free ? .28 : .65));
                }
                if(q.charge>=R.spear_min && d<=R.spear_range(q.charge)) {
                    int u,v;
                    if(spearLine(e,q,p,q.charge,u,v)){
                        int delay=(d-1)/R.spear_speed(q.charge)+1;
                        double val=R.spear_damage(q.charge)*(firstMove(p)>delay?.88:delay<=1?.37:.16);
                        if(casting && p.energy(ICE)>=R.cost[ICE])val*=.68;
                        danger=max(danger,val);
                    }
                }
                if(flames && !p.burning && firstMove(q)<=1 && !e.is_water(x,y) && d<=R.flame_range+1 &&
                   (abs(x-q.x)==1 || abs(y-q.y)==1)) {
                    for(int j=0;j<4;j++) {
                        int u=q.x+DX[j],v=q.y+DY[j];
                        if(!e.passable(u,v)||e.player_at(u,v)>=0)continue;
                        if(ray(e,u,v,x,y,R.flame_range)>=0)danger=max(danger,free?3.5:9.);
                    }
                }
                if (d <= R.chain_range && q.energy(BOLT) >= R.chain_cost)
                    danger = max(danger, (p.wet>1 ? 3.5 : 2.)+(d <= 4 ? 1. : 0.));
                if (d <= 3 && q.energy(FIRE)>0) danger += .6*(4-d);
            }
            if (q.energy(WIND) >= R.cost[WIND] && d <= 6 && exposed && q.cd <= 3) danger += 5;
            if (q.energy(FIRE) >= 4 && d <= 4 && q.cd <= 3 && !free) danger += 1;
            if (ready && !free && p.wet>1 && q.energy(ICE)>0 && d<=R.range[ICE] && foes>1) danger+=1.8;
            if (ready && !free && q.energy(FIRE) >= R.cost[FIRE] && p.energy(WATER)<2 && p.burning == 0){
                if (d <= 3) danger += 2.4;
                if (d == 2 && walk(p) >= 3) danger += 8.;
            }
            if (ready && q.energy(BOLT) >= R.chain_cost && p.hp <= R.chain_damage && d <= R.chain_range)
                danger = max(danger, d == R.chain_range && free ? 10. : 28.);
            if (q.energy(BOLT) >= R.chain_cost && ready && d <= R.chain_range && e.source_near(BOLT, q.x, q.y)) {
                danger += 2.1;
                if (p.hp <= R.chain_damage+2 || p.wet>1) danger += 2.6;
            }
            if(!cheap && ready && d<=R.range[ICE] && q.energy(ICE)>0 && p.root<=1 && (!free||p.wet>1)){
                if (e.layer_of(x,y)<=e.ring_layer+1 && ring[e.idx(x,y)]<=25) danger+=7.5;
                for(auto& t:e.tornadoes)if(t.owner!=p.seat&&dist(p,t.x,t.y)<=2)danger+=4.5;
            }
            if (d <= R.range[ICE] && ready && q.energy(ICE)>0 && p.root <= 1 &&
                  (!free || p.wet>1) && (q.energy(FIRE) >= 4 || q.energy(BOLT) >= 4 || foes >= 3)) {
                danger += foes>2 ? 2.45 : .9;
            }
            if(casting && p.charging && p.charge>=R.spear_min && d<=R.spear_range(p.charge)) {
                int u,v;
                if(spearLine(e,p,q,p.charge,u,v)){
                    int delay=1+(d-1)/R.spear_speed(p.charge);
                    gain=max(gain,R.spear_damage(p.charge)*(firstMove(q)>delay?.44:delay==1?.18:.09));
                }
            }
            if (casting && dir >= 0) {
                if (fire && d <= R.flame_range && q.burning <= 3 && !e.is_water(q.x, q.y)) {
                    gain = (ready && gun ? 1.8 : slow ? 8. : 4.);
                }
                if (jet) {
                    double val = q.root>1 ? 0 : pushedDanger(e, q.x, q.y, -DX[dir], -DY[dir], R.jet_push, q.pit_safe <= 1);
                    gain = max(gain, (val+3)*(slow ? .52 : .18));
                }
            }
            if (casting && d <= R.chain_range && p.energy(BOLT) >= R.chain_cost) {
                gain = max(gain, d <= 4 ? 2.35 : 1.55);
                if (q.hp <= R.chain_damage && !e.is_water(x, y)) gain = max(gain, d<5 ? 16. : 9.);
            }
            if (casting && d <= 4 && p.energy(WIND) >= R.cost[WIND] && q.pit_safe <= 1 && pit[e.idx(q.x, q.y)]) gain = max(gain, slow ? 11. : 5.);
            if (casting && d <= 3 && p.energy(FIRE) >= 4 && q.root >= d+2) gain = max(gain, 8.);
            if(ready && d<=7 && q.energy(WATER)>=R.cost[WATER] && exposed)danger+=4.0;
            if(!cheap && hostileGuns && q.charge>=3 && d<=R.spear_range(q.charge)+2 && active(q,2)){
                int u0,v0;
                if(spearLine(e,q,p,min(R.spear_max,q.charge+2),u0,v0)){
                    if(p.chan_el>=0 || p.charging)danger+=4.5;
                    if(q.charge>=6 && !casting)danger+=3.;
                }
            }
            if (danger>threat) {second = threat; threat = danger; } else second = max(second, danger);
            aim = max(aim, gain);
        }
        double val = aim-threat-.5*second;
        if (count>1) val -= (count-1)*(foes >= 4 ? (contest?2.7:4.7) : 2.6);
        if (foes >= 4 && E.tick<90) {
            double heat = 0;
            for (auto& q : e.players) if (q.team != p.team && q.alive) {
                int d = dist(q, p);
                if (d <= 7) heat += .45*min(5, 8-d)+.15*(q.energy(BOLT) >= 4);
            }
            val -= max(0., heat-1.6)*2.1;
        }
        if (!cheap) {
            if (e.is_water(x, y)) {
                if (count) val -= 1.4;
                for (auto& q : e.players) if (q.alive && q.team != p.team && q.energy(BOLT) >= 4 && dist(q, p) <= 8) {
                    val -= walk(p)>2 ? 4. : 2.;
                    break;
                }
            }
            int i = e.idx(x, y);
            if (!hotAt.empty() && !e.burning(e.cell(x, y)) && hotAt[i] >= e.tick && hotAt[i]<e.tick+5) {
                int etaFire = hotAt[i]-e.tick;
                if (firstMove(p)>etaFire) val -= 3.5*(firstMove(p)-etaFire);
                else val -= etaFire <= 1 ? 1.8 : .75;
            }
            if (outerSources && E.tick>63) {
                val-=max(0,man(x,y,ox,oy)-5)*1.5;
                if (E.tick>80 && dist(p,ox,oy)<=2) val+=2;
                if (e.layer_of(x,y)<=e.ring_layer+1) val-=5.;
                if (e.layer_of(x,y)<=e.ring_layer) val-=12.;
            }
            if (e.layer_of(x,y)<=e.ring_layer+1 && count && e.tick>R.ring_start-26) {
                if(ring[i]<30 && ring[i]>=0)val-=5;
                if(e.layer_of(x,y)==e.ring_layer)val-=2.7;
            }
            if (ring[i] <= 23 && ring[i] >= 0) val -= min(31., (24-ring[i])*1.65);
            if (withdrawing && escape[here]>0 && escape[here]<1000 && i==here && walk(M)<=2)val-=7.;
            if (e.cell(x,y).t!=MAGMA && p.root<=1 && count && ring[i]<50)val-=2.;
            if (e.cell(x, y).t == MAGMA) val -= withdrawing && leaveBy[here] <= 0 ? 11 : 28;
            if (withdrawing && escape[i]<1000 && escape[here]<1000) {
                int gain = escape[here]-escape[i];
                val += clamp(double(gain), -36., 42.);
                if (gain>0 && leaveBy[here] <= 5) val += 9;
                if (gain>0 && leaveBy[here] <= 0 && p.hp>45 && escape[here] <= 103) val += 35;
                if (gain>0 && leaveBy[here] >= 0 && leaveBy[here] <= 24) val += 4;
            }
            if (exposed && count) val -= 1.;
            for (auto& t : e.tornadoes) {
                if (e.players[t.owner].team == p.team || t.end-e.tick <= 3) continue;
                int dr = dist(p, t.x, t.y);
                if (dr>3) continue;
                bool canTurn = e.players[t.owner].alive && e.players[t.owner].energy(WIND)>0 && dist(e.players[t.owner],t.x,t.y)<=R.steer_range;
                bool hot = t.kind == TK_FIRE || e.burning(e.cell(t.x, t.y));
                if (dr <= 1) {
                    int paths = 0;
                    for (int d = 0; d<4; d++) {
                        int u = x+DX[d], v = y+DY[d];
                        if (e.passable(u, v) && !e.burning(e.cell(u, v)) && cheb(t.x, t.y, u, v)>1) paths++;
                    }
                    val -= paths == 0 ? 4. : 1.3;
                    if (hot || exposed) val -= 2.;
                } else if (canTurn && dr == 2) {
                    val -= hot || exposed ? 3. : 1.;
                }
            }
            if (count && foes >= 3 && p.root>1) val -= min(6., p.root*.65);
            if(!allies.empty()) {
                double clump=0;
                for(int id:allies)if(e.players[id].alive){
                    auto& q=e.players[id];int d=dist(q,p);
                    clump+=d==1?3.4:d==2?1.15:0;
                    if(d==1 && q.charging)clump+=1.3;
                    if(d<=3 && e.is_water(q.x,q.y) && e.is_water(p.x,p.y))clump+=2;
                    auto s=radio[id];
                    if(s.kind==0 && p.x==s.x && p.y==s.y && i!=here)clump+=3.;
                    if(s.kind==1 && dist(p,s.x,s.y)<=2)clump+=4.;
                }
                val-=clump*(E.tick<15?.27:1.);
            }
            if(p.wet>1 && p.root<=1 && p.root_safe<=4 && p.energy(WIND)<2){
                for(auto& f:e.pending_freezes)if(dist(p,f.x,f.y)<=1 && firstMove(p)>f.due-e.tick)val-=3.8;
            }
            if (grouped) {
                val -= max(0., focus[i]-.55)*(contest?2.65:4.1);
                if (exposed && count) val -= 2.;
            }
            if (e.is_water(x, y)) {
                if(!shore.empty() && shore[i]<99) {
                    double risk=conductivity[i];
                    if(p.energy(ICE)>0 && p.cd<=3)risk*=.57;
                    if(plan.urgent && dist(p,ox,oy)<=2)risk*=.64;
                    val-=risk*(min(4,shore[i])*2.4+.9*(walk(p)>2));
                }
                int stepAway = 4;
                for (int d = 0; d<4; d++) {
                    int u = x+DX[d], v = y+DY[d];
                    if (e.passable(u, v) && !e.burning(e.cell(u, v)) && !e.is_water(u, v) && e.player_at(u, v)<0) stepAway--;
                }
                double exposure = 0;
                for (auto& q : e.players) if (q.alive && q.team != p.team && dist(p, q) <= 8) {
                    if (q.energy(BOLT) >= 4 || q.charge>0) exposure += .85;
                    if (q.energy(WATER) >= 2 && p.energy(BOLT) >= 4) exposure += .48;
                }
                val -= max(0, stepAway-1)*min(3., exposure);
                if (stepAway >= 3 && exposure>.5 && p.energy(ICE) == 0) val -= 2.2;
                if(exposure>0 && (R.team_count<=2 || hostileGuns) && !(contest && dist(p,ox,oy)<=2 && eta<=8)){
                    val-=min(6.,exposure*2.7);
                    for(auto& q:e.players)if(q.alive && q.team!=p.team && q.charging && dist(p,q)<=R.spear_range(q.charge)+3){
                        val-=q.charge>3?6.:3.;break;
                    }
                }
                if (antiRain && p.energy(ICE) == 0 && exposure>.5) val -= 1.7;
                for (auto& s : e.shots) if (s.skill == SK_STRIKE && s.owner == p.seat) {
                    int distWet = dist(p, s.x, s.y);
                    if (distWet>1) {
                        for (int z : e.water_component(x, y)) distWet = min(distWet, cheb(s.x, s.y, z%w, z/w));
                    }
                    if (distWet <= 2) val -= distWet <= 1 ? 14 : 7;
                }
            }
        }
        return val;
    }

    // The path need not be occupied at the time we decide. Also check
    // positions reachable by allies before the projectile actually passes.
    double allyRisk(Action a)const {
        if(a.k!=SK_JET && a.k!=SK_SPEAR && a.k!=SK_FLAME && a.k!=SK_GUST &&
           a.k!=SK_TORNADO && a.k!=SK_WATERBALL && a.k!=SK_FIREBALL)return 0;
        double risk=0;
        for(int j:allies) {
            const auto& q=E.players[j];
            if(a.k==SK_GUST || a.k==SK_TORNADO) {
                int d=a.k==SK_GUST?dist(q,M)-R.gust_radius(a.a):dist(q,a.a,a.b)-1;
                if(d<=0)risk+=q.charging?10.:q.chan_el>=0?5.:2.;
                if(d==1 && firstMove(q)==0)risk+=1.8;
                if(d==1 && pit[E.idx(q.x,q.y)] && q.pit_safe<=1)risk+=3.;
                continue;
            }
            if(a.k==SK_FIREBALL || a.k==SK_WATERBALL){
                if(dist(q,a.a,a.b)<=1)risk+=a.k==SK_FIREBALL?4.:2.;
                continue;
            }
            int u=M.x,v=M.y;
            if(a.k==SK_FLAME && a.b>0 && firstMove(M)==0) {u+=DX[a.b-1];v+=DY[a.b-1];}
            Shot z;z.x0=u;z.y0=v;
            if(a.k==SK_SPEAR){z.x=a.a;z.y=a.b;}
            else{
                int len=a.k==SK_JET?R.jet_range:R.flame_range;
                z.x=u+DX[a.a]*len;z.y=v+DY[a.a]*len;
            }
            double amount=a.k==SK_FLAME?20:a.k==SK_JET?6.:0.;
            if(a.k!=SK_FLAME && M.charge>=R.spear_min)amount+=R.spear_damage(M.charge);
            double possible=0;
            for(int k=1;k<=z.len();k++) {
                auto [x,y]=z.at(k);
                if(E.stops_beam(x,y))break;
                int dt=a.k==SK_SPEAR?1+(k-1)/R.spear_speed(M.charge):a.k==SK_FLAME?1:0;
                int delta=man(q.x,q.y,x,y),id=E.player_at(x,y);
                int ready=firstMove(q);
                if(delta==0)possible=max(possible,ready<=dt?.58:1.);
                if(delta==1 && ready<=dt && id<0) {
                    int dir=E.face_towards(q.x,q.y,x,y);
                    double prob=clamp(.17+.85*moveChances[j][dir]+.036*dt,.18,.79);
                    if(radio[j].kind==0 && radio[j].x==x && radio[j].y==y)prob=max(prob,.68);
                    if(q.chan_el>=0 && q.energy(q.chan_el)<7)prob*=R.team_count<=2?.91:.84;
                    if(R.team_count<=2 && M.charge>=2)prob=max(prob,.36);
                    if(R.team_count<=2 && M.charge>=2 && q.hp<=amount+3)prob=max(prob,.72);
                    possible=max(possible,prob);
                }
                if(delta==2 && ready+3<=dt)possible=max(possible,.085);
                if(id>=0 && id!=j && id!=me && a.k!=SK_FLAME && firstMove(E.players[id])>dt)break;
            }
            risk+=amount*possible*(R.team_count<=2?(q.hp<=amount?2.36:1.28):(q.hp<=amount?1.95:1.04));
        }
        return risk;
    }
    double actionValue(const Engine& e, const Player& p, const Action& a, bool cheap) const {
        const auto& before = E.players[p.seat];
        int k = a.k;
        double val = 0;
        if ((k == MOVE || (k==SK_FLAME && a.b)) && (p.x != before.x || p.y != before.y)) {
            if (!cheap) {
                int after = e.idx(p.x, p.y);
                double change = plan.toGoal[here]-plan.toGoal[after];
                if (!withdrawing && after == plan.dest) change = max(3., change);
                change = clamp(change, -4., 3.2);
                val += plan.pace*change/3.;
                if (after == mem.last && E.tick-mem.lastChange <= 4) val -= 1.75;
                if (E.tick-mem.visited[after]<14) val -= .6;
                if (E.tick-mem.lastChange>12 && change>0) val += 1.25;
                if (change>0 && mem.stalled>1 && here != center) val += min(7., mem.stalled*1.25);
                if (plan.dest == center && here == center && eta <= 6) val -= 8.;
                if (grouped && eta>10 && plan.el<0 && focus[after]>1.4) val -= 1.5;
            } else {
                int delta = man(before.x, before.y, ox, oy)-man(p.x, p.y, ox, oy);
                val += delta*.7+.4;
            }
        }
        if (!cheap && interior && p.x!=ox && p.y!=oy && k==MOVE){
            int d0=man(before.x,before.y,ox,oy),d1=man(p.x,p.y,ox,oy);
            if (d1>d0 && d1>=7) val-=2.2;
        }
        if (!cheap && sprint && eta>0 && eta<=26 && k != MOVE && walk(before)<=2 && here!=center){
            if (man(before.x,before.y,ox,oy)*3>=eta-4) val-=4.;
        }
        if(!cheap && contest && eta>=2 && eta<=26 && here!=center){
            int d0=man(before.x,before.y,ox,oy),d1=man(p.x,p.y,ox,oy);
            if(d0<=9 && d1<=11)val+=clamp(d0-d1,-2,2)*(eta<12?2.45:.85);
            if(d1==1 && eta<=4)val+=2.6;
        }
        if (!cheap && !plan.urgent && vent && liveWind>5 && !e.source_near(WIND, p.x, p.y) && foes>1) val -= 1.9;
        if (!cheap && grouped && before.burning>3 && p.burning==0)
            val+=min(7.,before.burning*.40);
        if (!cheap && p.x == ox && p.y == oy && eta <= 8) val += eta <= 4 ? 11 : 4;
        if(!cheap && orbRunner==me && eta<=13 && here!=center && !withdrawing && dist(before,ox,oy)<=4) {
            // A disappearing slot will not be refilled. Zero on the very
            // tick we get the orb is still fine: the engine refills first.
            if(before.energy(BOLT)>0 && p.energy(BOLT)==0)val-=12;
            if(before.energy(WIND)>0 && p.energy(WIND)==0)val-=7;
            if(before.energy(WATER)>0 && p.energy(WATER)==0)val-=6;
            if(before.energy(FIRE)>0 && p.energy(FIRE)==0)val-=3;
            int d0=man(before.x,before.y,ox,oy),d1=man(p.x,p.y,ox,oy);
            if(E.player_at(ox,oy)<0 && eta<=d0*3+2){
                if(d1<d0)val+=4.5;
                if(k==DRAW || (k==IDLE&&before.chan_el>=0))val-=4.;
            }
        }
        if (!cheap && orbRunner >= 0 && orbRunner != me && eta <= 12 && dist(E.players[orbRunner], ox, oy) <= 2) {
            if (p.x == ox && p.y == oy && here != center && eta>1) val -= 18;
            if (dist(p, ox, oy) == 1) val -= 2;
        }
        if (!cheap && eta <= 2 && here == center && k == DRAW && before.find_slot(a.a)<0 && before.nslots<R.slot_cap) val += 5.;
        if (!cheap && plan.urgent && eta>0 && eta <= 12 && here != center && k != MOVE && walk(before) <= 2 &&
                plan.toGoal[here] >= eta-1 && E.player_at(ox, oy)<0) val -= 2.5;
        if (eta>0 && eta <= 12 && !cheap) {
            for (int i : enemies) {
                auto& q = e.players[i]; auto& r = E.players[i];
                int r0 = man(r.x, r.y, ox, oy), r1 = man(q.x, q.y, ox, oy);
                if (r0>5 || !q.alive) continue;
                double beforeETA = max(firstMove(r), 0)+max(0, r0-1)*3;
                double afterETA = firstMove(q)+max(0, r1-1)*3;
                if (r1 == 0) val -= eta <= 6 ? 8 : 3;
                if (r0 == 0 && r1>0) val += eta <= 4 ? 15 : 6;
                if (r1>0 && beforeETA <= eta && afterETA+2>eta && (r1>r0 || q.root>r.root || q.stun>r.stun))
                    val += foes == 1 ? 10 : 4;
            }
        }
        if (!cheap && here == center && eta <= 5 && (p.x != ox || p.y != oy)) val -= 7;
        if (!cheap && (k == DRAW || k == IDLE) && (p.chan_el != -1 || before.chan_el != -1 || k == DRAW)) {
            int el = k == DRAW ? a.a : before.chan_el;
            if (el >= 0) {
                val += plan.drawPri[el];
                if (p.energy(el) <= before.energy(el)) val -= 4;
                if (el == BOLT && p.energy(BOLT) >= R.chain_cost && before.energy(BOLT)<R.chain_cost) val += 2.1;
                if (el == FIRE && before.energy(el)<4 && p.energy(el) >= 4) val += 1;
                if (el == WATER && before.energy(el)<8 && p.energy(el) >= 8 && p.energy(BOLT) >= 4) val += 1.2;
                if (el == WIND && before.energy(el)<6 && p.energy(el) >= 6) val += 1.75;
            }
        }

        if(!cheap && sideDest>=0 && e.idx(p.x,p.y)==sideDest && sideETA<=8)val+=sideETA<3?10:4;
        if(!cheap && k==MOVE && (p.x==before.x && p.y==before.y))val-=1.4;
        if(k<SKILL_COUNT) {
            int el=skill_el(k);
            int spent=before.energy(el)-p.energy(el);
            bool refill=E.source_near(el,before.x,before.y) || (!cheap && plan.urgent && eta<7 && p.energy(el)>0);
            if(k!=SK_SPEAR)val-=max(0,spent)*(refill?.12:.42);
            if(k!=SK_FLAME && k!=SK_JET && k!=SK_STEER)val-=2.2;
            if(k==SK_FREEZE)val-=.85;
            if(k==SK_RAIN){
                for(auto& shot:E.shots)if(opensRain(shot,p.seat) && cheb(shot.x,shot.y,a.a,a.b)<=R.rain_radius){
                    if(!E.is_water(shot.x,shot.y))val+=3.8;
                }
                if(before.burning>6)val+=max(0.,min(13.,(before.burning-6)*.52));
            }
            if (k == SK_STEER) {
                val -= .3;
                for (auto& t : E.tornadoes) if (t.owner == p.seat) {
                    if (a.a == t.heading && t.end-E.tick>5) val -= 1.5;
                    if (!cheap && !windPath.empty() && t.next_move<E.tick+2 && e.passable(t.x+DX[a.a], t.y+DY[a.a])) {
                        int old = windPath[E.idx(t.x, t.y)], next = windPath[E.idx(t.x+DX[a.a], t.y+DY[a.a])];
                        if (old>4 && old <= 25 && next<old && a.a != t.heading) val += vent ? 2. : 1.3;
                    }
                }
                for (auto& t : E.tornadoes) if (t.owner == p.seat && t.next_move>E.tick+1) val -= 2.;
            }
            if (k == SK_SHIELD) val -= .8;
            if (k == SK_GUST && !cheap) {
                for (auto& t : E.tornadoes) if (E.players[t.owner].team != p.team &&
                       t.end>E.tick+3 && dist(before, t.x, t.y) <= R.gust_radius(a.a)) {
                    bool gone = true;
                    for (auto& after : e.tornadoes) if (after.id == t.id) {gone = false; break; }
                    if (gone) {
                        if (t.kind==TK_FIRE && t.end-E.tick>7)val+=2.5;
                        if (E.players[t.owner].energy(WIND)>0 && t.end-E.tick>14)val+=.8;
                        val += dist(before, t.x, t.y) <= 2 ? 4. : 1.;
                        if (t.kind == TK_FIRE || pit[here]) val += 3;
                        if (t.end-E.tick >= 18) val += 1.2;
                    }
                }
            }
            if (k == SK_FIREBALL && p.energy(WIND) >= R.cost[WIND]) val += .85;
            if (k == SK_FIREBALL && dist(p, a.a, a.b) >= 5 && before.energy(FIRE) <= 4 && !refill) val -= 1.9;
            if (k == SK_TORNADO) {
                if(!cheap && grouped && p.energy(WIND)<3 && !vent && !refill &&
                   !e.burning(e.cell(a.a,a.b)) && p.dealt==before.dealt){
                    for(int id:enemies)if(dist(p,e.players[id])<=7 && e.players[id].energy(WIND)>=R.gust_max){
                        val-=3.4;break;
                    }
                }
                if (e.burning(e.cell(a.a, a.b))) val += 3.2;
                if (p.energy(WIND) >= R.steer_cost) val += 1.45;
                if (!cheap && vent && !liveWind) val += 1.35;
                if (!cheap && liveWind >= 8 && before.energy(WIND) <= 10) val -= 2.2;
            }
            if (!cheap && (k == SK_FIREBALL || k == SK_STRIKE || k == SK_FREEZE)) {
                for (int id : enemies) {
                    auto& q = E.players[id];
                    auto& history = mem.habits[id];
                    if (history.direction<0 || E.tick-history.lastStep>4 || firstMove(q)>2) continue;
                    if (q.x+DX[history.direction] != a.a || q.y+DY[history.direction] != a.b) continue;
                    double bonus = min(4., (2+history.straight)*history.mobility());
                    if (k == SK_STRIKE && before.energy(WATER) >= R.rain_cost) bonus += 1.15;
                    if(!moveChances.empty() && firstMove(q)<2)bonus*=.4+1.6*moveChances[id][history.direction];
                    val += bonus; break;
                }
            }
            if(!cheap && (k==SK_FIREBALL||k==SK_STRIKE||k==SK_FREEZE)){
                double likelyHit=0;
                for(int id:enemies){
                    auto& q=E.players[id];
                    if(dist(q,a.a,a.b)!=1 || firstMove(q)>1) continue;
                    for(int dir=0;dir<4;++dir)if(q.x+DX[dir]==a.a && q.y+DY[dir]==a.b)
                        likelyHit=max(likelyHit,double(moveChances[id][dir]));
                }
                val+=max(0.,likelyHit-.24)*4.3;
            }
            if (!cheap && k == SK_STRIKE && eta == R.bolt_delay && a.a == ox && a.b == oy) {
                for (int id : enemies) if (dist(E.players[id], ox, oy) <= 2) {val += 7; break; }
            }
            if (!cheap && k == SK_FLAME && e.source_near(FIRE, p.x, p.y)) {
                if (before.energy(FIRE)<4 && !E.source_near(FIRE, p.x, p.y)) val += vent ? 4.7 : 2.1;
                if (before.energy(WIND) >= 6 && !liveWind && !windPath.empty() && closest <= 9) {
                    int lead = 0;
                    for (int i = 1; i <= R.flame_range; i++) {
                        int x = p.x+i*DX[a.a], y = p.y+i*DY[a.a];
                        if (e.stops_beam(x, y)) break;
                        if (i>1 && e.cell(x, y).burn && !E.cell(x, y).burn) {
                            lead = max(lead, windPath[here]-windPath[e.idx(x, y)]);
                        }
                    }
                    if (lead >= 2 && lead <= 7) val += lead*.78;
                }
            }
            if (k == SK_FLAME && p.energy(FIRE) == 0) val -= .45;
            if (k == SK_JET && before.charge == 0) val -= .38;
            if (k == SK_JET && p.burning>0 && e.is_water(p.x+DX[a.a], p.y+DY[a.a]) &&
                !E.source_near(WATER,before.x,before.y)) val += 3;
            if (spent>0 && !p.energy(el) && !cheap && eta<17 && eta>1 && plan.urgent && el != ICE) val -= el == BOLT || el == WIND ? 6. : 3.;
        }
        if(before.charging && !p.charging && k!=SK_SPEAR && k!=SK_JET)val-=(advance||withdrawing?.45:.88)*before.charge;
        if(!cheap && p.alive && !allies.empty())val-=allyRisk(a);
        if(!cheap && mem.avoid>=0 && mem.avoidUntil>E.tick) {
            int dir=k==MOVE?a.a:k==SK_FLAME?a.b-1:-1;
            if(dir>=0 && E.idx(before.x+DX[dir],before.y+DY[dir])==mem.avoid) {
                val-=mem.avoid==center && mem.blockedTimes>=3?62.:14.;
            } else if(k<SKILL_COUNT && k!=SK_SHIELD)val+=3.8;
            else if(k==DRAW || (k==IDLE && before.chan_el>=0))val+=4;
        }
        if(!cheap && R.team_count<=2) {
            if(k==SK_FLAME && p.dealt>before.dealt && p.energy(FIRE)>0)val+=1.2;
            if(k==SK_FREEZE && p.cd>2 && before.energy(ICE)<4 && closest>4 && p.energy(BOLT)<4 && p.energy(FIRE)<4 && p.energy(WIND)<6)val-=2.;
            if(k==SK_SPEAR && before.charge<4 && before.energy(BOLT)>=2 && !before.root && p.dealt==before.dealt)val-=2.2;
            if(k==SK_WATERBALL && !before.burning && p.dealt==before.dealt && before.energy(BOLT)<2 && p.energy(ICE)==0 && closest>3)val-=1.5;
            if(k==CHARGE && before.energy(BOLT)<6 && E.source_near(BOLT,before.x,before.y) && closest>=6)val-=3.8;
            if(k==DRAW || (k==IDLE && before.chan_el>=0)){
                int el=k==DRAW?a.a:before.chan_el;
                if((el==WIND || el==BOLT) && before.energy(el)<8 && M.energy(el)<8 &&
                         !withdrawing && plan.drawPri[el]>1 && p.energy(el)>before.energy(el) &&
                         (closest>5 || walk(M)>2))val+=2.5;
            }
        }
        if(!cheap && grouped && !withdrawing) {
            if(k==SK_CHAIN && before.energy(BOLT)>=R.chain_cost && p.energy(BOLT)<4 &&
                p.kills==before.kills && p.dealt-before.dealt<=10 && before.hp>=36 && !E.source_near(BOLT,M.x,M.y))val-=3.8;
            if(hostileGuns && k==CHARGE && closest>5 && E.source_near(BOLT,M.x,M.y) && before.energy(BOLT)<6)
                val-=3.;
            if(k==SK_SPEAR && sight.empty() && before.charge<4 && before.energy(BOLT)>=4 &&
                p.dealt==before.dealt && E.tick-mem.lastImpact>30)val-=1.4;
        }
        if(k==SK_SPEAR) {
            val+=.65;
            if(!cheap && !sight.empty()){
                double prev=sight[E.idx(a.a,a.b)];
                val+=clamp(prev*.23,-14.,10.);
                if(prev<=.8 && p.dealt==before.dealt && p.kills==before.kills)val-=1.4;
            }
        }
        if(!cheap && (k==SK_SPEAR || (k==SK_JET && before.charging))){
            if(before.charge<4 && before.energy(BOLT)>=2 && p.dealt==before.dealt && (p.hp>=24 || closest>=4))val-=1.9;
            if(p.dealt>before.dealt && !p.charge)val+=1.2;
        }
        if(!cheap && before.burning>5 && e.is_water(p.x,p.y) && p.burning==0)val+=4.;
        if(!cheap && k==SK_WATERBALL && p.energy(WATER)<2 && before.burning<=1 && p.hp>=30 &&
            !E.source_near(WATER,before.x,before.y) && p.dealt==before.dealt && closest>3)val-=1.2;
        if(k==SK_CHAIN){
            val+=1.55;
            if(!cheap && !E.source_near(BOLT,before.x,before.y) && p.dealt-before.dealt<=R.chain_damage && p.hp>22)
                val-=1.7;
        }
        if(k==SK_STRIKE){
            if(!E.is_water(a.a,a.b) && cover(E,before.team,p.seat,a.a,a.b,R.bolt_delay)<.15 &&
                E.cell(a.a,a.b).t!=TOWER)val-=4.;
            if(!cheap && dist(p,a.a,a.b)<=2 && p.energy(ICE)==0)val-=1.4;
        }
        if(k==SK_WATERBALL && before.burning>7 && dist(before,a.a,a.b)<=2)
            val+=min(16.,max(0.,(before.burning-5)*.51));
        if((k==CHARGE || k==IDLE) && p.charging) {
            double power=-1;
            int c=p.charge;
            int cap=min(R.spear_max,c+p.energy(BOLT));
            bool canGrow=c>before.charge;
            bool costly=!E.source_near(BOLT,before.x,before.y);
            int options=0;
            for(auto& q:e.players)if(q.alive && q.team!=p.team){
                int d=dist(q,p);
                if(d>R.spear_range(cap)+1)continue;
                int u,v;
                bool clear=spearLine(e,p,q,cap,u,v);
                bool wet=e.is_water(q.x,q.y) && !e.is_water(p.x,p.y);
                bool jet=p.energy(WATER)>=R.jet_cost && ray(e,p.x,p.y,q.x,q.y,R.jet_range,true)>=0;
                if(!clear && !wet && !jet)continue;
                int delay=(d-1)/R.spear_speed(cap)+1;
                double z=d<=5?5.8:d<=9?4.1:2.9;
                if(wet)z+=4.5;
                if(jet)z+=2.6;
                if(q.chan_el>=0 || q.charging)z+=1.5;
                if(q.root>delay+1 || q.stun>delay+1 || q.move_cd>delay+1)z+=5.;
                if(!clear && !jet)z*=.58;
                if(!cheap && d>6 && !wet && !jet) {
                    if(advance && !before.charging)z-=6.;
                    if(advance && before.charging)z-=1.;
                    if(q.energy(ICE)>=R.cost[ICE] && q.cd<3)z-=1.3;
                    if(!grouped && d>9)z-=.9;
                }
                if(!cheap && !before.charging && !costly && before.energy(BOLT)<8 && d>6 && !wet)z-=3.;
                if(!cheap && !before.charging && d<=5 && cap>=6 && clear && firstMove(q)>1)z+=1.2;
                if(!cheap && p.charge>=4 && q.stun<=1 && d<=5 && !wet && cap>=6 && clear)z+=1.8;
                if(cap<4 && !wet && !jet && costly)z*=.5;
                if(c>=4)z+=min(4.,(c-2)*.7);
                if(p.cd>1)z+=1.3;
                if(canGrow && c>=6)z+=1.4;
                if(q.energy(WIND)>=cap && active(q))z-=1.;
                if(q.hp<=R.spear_damage(cap) && !cheap)z+=1.35;
                power=max(power,z);
                options++;
            }
            if(options>1)power+=min(2.,(options-1)*.8);
            for(int i:towers)if(R.spear_damage(cap)>=e.cells[i].hp && e.cells[i].t==TOWER &&
                dist(p,i%w,i/w)<=R.spear_range(cap) && towerUseful(e,p,i%w,i/w))power=max(power,6.);
            if(!canGrow)power=min((p.cd>1?4.:1.),power);
            if(!cheap && withdrawing && !before.charging)power-=7.;
            if(!cheap && vent && before.energy(WIND)<6 && before.energy(BOLT)<6 && !before.charging)power-=4.;
            if(!cheap && closest>=6 && before.energy(BOLT)+before.charge<=3 && !before.charging && !costly)power-=4.;
            if(!cheap && !before.charging && p.energy(BOLT)==0 && costly && eta>1 && eta<24 && plan.urgent)power-=7;
            if(!cheap && !before.charging && before.energy(BOLT)<=5 && !E.source_near(BOLT,p.x,p.y) &&
                    eta>1 && eta<35 && orbRunner==me && dist(p,ox,oy)<7)power-=4.;
            if(!cheap && !before.charging && p.energy(BOLT)>0 && p.energy(BOLT)<6 && before.energy(BOLT)>=6 && costly)power-=1.3;
            val+=power;
        }
        if(!cheap && k==DRAW && p.nslots==R.slot_cap && before.nslots==R.slot_cap && before.find_slot(a.a)<0 &&
            lost(a.a)>10 && plan.el!=a.a)val-=lost(a.a)*.4;
        return val;
    }
    // Estimate a position relative to the observation. Give credit for
    // kills by any member and count both damage and disruption to allies.
    double evaluate(const Engine& e,int id,Action a,bool cheap,const Engine* initial=nullptr)const{
        auto& p=e.players[id];auto& b=E.players[id];
        bool multi=grouped;
        double selfWeight=multi?(allies.empty()?1.86:1.55):1.17;
        double val=0;
        if(!cheap && R.team_count<=2 && p.alive) {
            if(p.root>2 && b.root<=1) {
                val-=8.;
                for(auto& q:e.players)if(q.alive && q.team!=p.team && dist(p,q)<=7 &&
                   (q.energy(FIRE)>=4||q.energy(WATER)>=6||q.charge>0||q.energy(BOLT)>=5))val-=3.5;
            }
            if(p.root>3 && p.cd>3 && (p.energy(WIND)>=2||p.energy(ICE)>=R.cost[ICE]))val-=3.8;
            if(p.hp<=28 && b.hp>p.hp && p.dealt==b.dealt)val-=4.;
        }
        if(!cheap && !initial && e.cell(p.x,p.y).t==MAGMA && E.cell(M.x,M.y).t!=MAGMA &&
            !e.finished && !(withdrawing && leaveBy[here]<=1))val-=75.;
        if(e.finished && R.team_count==2)val+=(e.ranking()[0]==p.team?260.:-260.);
        int count=int(e.players.size());
        vector<double> future(count);
        for(auto& s:e.shots){
            Flood ff;
            bool zap=s.skill==SK_STRIKE || s.skill==SK_SPEAR;
            if(zap)floodMap(e,s,ff);
            bool mine=e.players[s.owner].team==p.team;
            for(auto& q:e.players)if(q.alive) {
                bool ally=q.team==p.team;
                double cost=zap?electric(e,s,ff,q,ally):ballRisk(e,s,q,ally);
                if(!ally && !mine && multi)cost*=.24;
                if(ally && mine && q.seat!=id)cost*=zap && s.owner==id?1.83:1.32;
                future[q.seat]+=cost;
            }
        }
        for(auto& q:e.players) {
            const auto& prev=E.players[q.seat];
            if(!prev.alive)continue;
            bool mate=q.team==p.team, self=id==q.seat;
            if(mate)val+=(q.kills-prev.kills)*(multi?62.:23.);
            double hurt=prev.hp-q.hp;
            int landed=e.dmg_to[q.seat*count+id]-E.dmg_to[q.seat*count+id];
            if(!q.alive) {
                if(self)hurt+=multi?(allies.empty()?100:57):74;
                else if(mate)hurt+=56;
                else hurt+=multi?11:54;
            }else{
                double rem=condition(e,q);
                double extra=future[q.seat];
                for(auto& f:e.pending_freezes)extra+=iceRisk(e,f,q,mate);
                for(auto& t:e.tornadoes){
                    double x=windCost(e,t,q,mate);
                    if(multi && !mate && e.players[t.owner].team!=p.team)x*=.27;
                    extra+=x;
                }
                extra+=fallWarning(e,q,mate);
                if(!cheap && self && prev.hp<=38 && hurt>=8 && (a.k==DRAW || a.k==IDLE || a.k==CHARGE) &&
                          p.dealt==b.dealt)val-=min(14.,hurt*.71);
                if(q.hp<=extra+.63*rem && q.hp>0)extra+=min(23.,(extra+.6*rem)*.52);
                if(hurt>0 && prev.charging && !q.charging && q.stun>1)hurt+=prev.charge*1.35;
                if(!mate && prev.chan_el>=0 && q.chan_el<0 && q.energy(prev.chan_el)<R.energy_cap)hurt+=1.5;
                if(!mate && multi && q.last_enemy==id && prev.last_enemy!=id) {
                    if(q.hp<=25)hurt+=4;
                    if(e.cell(q.x,q.y).t==MAGMA || q.hp<=extra+.48*rem)hurt+=5.;
                }
                hurt+=rem+extra;
                if(mate && q.hp<25 && hurt>4)hurt+=min(7.,hurt*.21);
            }
            if(self)val-=hurt*selfWeight;
            else if(mate)val-=hurt*(multi?1.18:1.11);
            else{
                if(multi && prev.hp>q.hp)hurt-=.72*max(0,prev.hp-q.hp-landed);
                if(!cheap) {
                    double weight=(multi?.86:1.)+.15*marks[q.seat]+.15*urgency[q.seat];
                    if(q.seat==priority)weight+=.06;
                    if(landed>0 && q.hp<=26 && q.alive)val+=min(5.,landed*.35);
                    val+=weight*hurt;
                }else val+=hurt;
            }
        }
        if(!cheap) {
            val-=(grouped?.88:1.18)*(p.team_dmg-b.team_dmg);
            val-=.18*(p.self_dmg-b.self_dmg);
            if(!initial)for(int j:allies){
                const auto& t=E.players[j];const auto& u=e.players[j];
                if((a.k==SK_GUST && dist(t,b)<=R.gust_radius(a.a)) ||
                   (a.k==SK_TORNADO && dist(t,a.a,a.b)<=1)){
                    val-=3.;
                    if(t.charging && !u.charging)val-=max(5,t.charge*3);
                    if(t.chan_el>=0 && u.chan_el<0)val-=4;
                }
            }
        }else val-=.5*(p.team_dmg-b.team_dmg);
        if(p.alive) {
            if(!cheap && R.team_count<=2 && !withdrawing){
                if(p.wet>1 && p.root<=1 && p.root_safe<=4 && p.energy(WIND)<2){
                    for(auto& q:e.players)if(q.alive && q.team!=p.team && q.energy(ICE)>0 && dist(p,q)<=6 && q.cd<=1) {
                        val-=firstMove(p)==0?1.1:2.7;
                        break;
                    }
                }
            }
            val+=posture(e,p,cheap)*.77;
            if(duelMode && !cheap && !e.finished && (closest<=10 || !E.shots.empty() || !E.tornadoes.empty())){
                auto guess=reads::predict(e,p);
                val+=clamp(guess.position(multi),-72.,53.)*(multi?.36:.29);
            }
            if(initial)val+=actionValue(*initial,initial->players[id],a,cheap);
            else val+=actionValue(e,p,a,cheap);
            if(!cheap)for(auto& t:e.tornadoes)if(t.owner==id)val+=chase(e,p,t)*.68;
        }
        return val;
    }
    struct Scenario{vector<Action> moves;double prob;};
    // Predict the most valuable play, movement alternative and second choice of each nearby actor independently.
    vector<Scenario> predict(clock_t outer,int budget=130)const{
        int count=int(E.players.size());
        vector<Action> none(count),likely(count),mobile(count),other(count);
        vector<Scenario> output;
        Sim next;
        for(int id:others) {
            const auto& q=E.players[id];
            if(q.stun>1 || (dist(q,M)>8 && !q.charging && !E.has_tornado(id)))continue;
            if(budget<=0 || elapsed(outer)>10.0)break;
            auto moves=choices(id,true);
            reads::Outlook prior{};if(duelMode)prior=reads::predict(E,q,true);
            auto& history=mem.habits[id];
            const auto& c=moveChances[id];
            double high=-INF,second=-INF,baseline=-INF,walking=-INF;
            Action step;
            for(Action a:moves) {
                if(--budget<0 || (budget%8==0 && elapsed(outer)>10.0))break;
                none[id]=a; next.run(E,none);
                double v=evaluate(next,id,a,true);
                double freq=prior.likelihood(a.k);
                double correction=2.16*log(.035+freq);
                if(a.k==SK_TORNADO || a.k==SK_GUST || a.k==SK_SPEAR || a.k==SK_FLAME)correction*=.68;
                if(a.k==MOVE)correction*=.86;
                if(duelMode)v+=correction;
                int dir=a.k==MOVE?a.a:a.k==SK_FLAME?a.b-1:-1;
                if(dir>=0){
                    v+=2.9*log(.09+c[dir]*4.5);
                    if(history.direction==dir && E.tick-history.lastStep<=5)v+=min(2.,history.straight*.57);
                    if(q.team==M.team && radio[id].kind==0 &&
                        q.x+DX[dir]==radio[id].x && q.y+DY[dir]==radio[id].y)v+=4;
                    if(q.charging && q.charge>3)v-=2.2;
                }
                if(a.k==IDLE) {
                    if(q.chan_el>=0 && q.energy(q.chan_el)<9)v+=5;
                    if(q.charging && q.charge<6)v+=2.2;
                    v+=1.3*log(.08+c[4]*2.6);
                    baseline=v;
                }
                if(a.k==MOVE && v>walking){step=a;walking=v;}
                if(v>high){
                    second=high;other[id]=likely[id];high=v;likely[id]=a;
                }else if(v>second){second=v;other[id]=a;}
            }
            if(second<high-14)other[id]=likely[id];
            mobile[id]=(walking>=baseline-9 && high-walking<=35)?step:likely[id];
            none[id]={};
        }
        auto put=[&](const vector<Action>& v,double weight){
            for(auto& sc:output)if(sc.moves==v){sc.prob+=weight;return;}
            output.push_back({v,weight});
        };
        if(duelMode){put(likely,.46);put(none,.22);put(mobile,.21);put(other,.11);}
        else {put(likely,.42);put(none,.23);put(mobile,.23);put(other,.12);}
        return output;
    }

    // Search a second simultaneous turn on a short list. In extreme CPU
    // cases discard an unfinished layer rather than compare unequal depths.
    void refine(const vector<Action>& opts,const vector<double>& scores,const Scenario& likely,
        Action& best,double high)const{
        if(nearby>3 || opts.size()<=1 || elapsed(start)>9.)return;
        if((E.tornadoes.size()+E.shots.size()+E.rains.size()>9 && opts.size()>=17) || opts.size()>=45)return;
        if(closest>7 && E.shots.empty() && E.tornadoes.empty() && !M.charging && eta>6)return;
        if(withdrawing && leaveBy[here]<12 && closest>4)return;
        vector<int> order(opts.size());iota(order.begin(),order.end(),0);
        stable_sort(order.begin(),order.end(),[&](int i,int j){return scores[i]>scores[j];});
        int lim=nearby>=2 || opts.size()>24 ? 3:4;
        vector<int> sel;
        for(int cat:{0,1,2})for(int j:order) {
            int k=opts[j].k;
            if(scores[j]<high-15.)break;
            if((cat==0 && k==MOVE)||(cat==1 && k<MOVE)||(cat==2 && k>MOVE)){sel.push_back(j);break;}
        }
        for(int j:order) {
            if(int(sel.size())>=lim || scores[j]<high-11.)break;
            if(find(sel.begin(),sel.end(),j)==sel.end())sel.push_back(j);
        }
        if(sel.size()<2)return;
        Action winner=best; double top=-INF;
        Sim t,nxt;
        for(int j:sel){
            if(elapsed(start)>10.1)return;
            vector<Action> a=likely.moves;
            a[me]=opts[j];t.run(E,a);
            double diff=0;
            if(!t.finished && t.players[me].alive){
                double initial=evaluate(t,me,opts[j],false);
                Brain node(t,me);
                node.strategy(false);node.readMoves();
                auto nexts=node.choices(me,false);
                auto scenarios=node.predict(start,34);
                double h=-INF;int visited=0;
                for(auto b:nexts) {
                    if(++visited>24)break;
                    if((visited%4)==1 && elapsed(start)>10.4)return;
                    double val=0,wt=0;
                    for(int i=0;i<min(2,int(scenarios.size()));i++){
                        auto& sc=scenarios[i];sc.moves[me]=b;
                        nxt.run(t,sc.moves);
                        double z=evaluate(nxt,me,opts[j],false,&t);
                        if(nxt.players[me].alive)z+=.80*node.actionValue(nxt,nxt.players[me],b,false);
                        val+=z*sc.prob;wt+=sc.prob;
                    }
                    h=max(h,val/wt);
                }
                diff=clamp(h-initial,-56.,50.);
            }
            double score=scores[j]+(nearby<=1?.49:.38)*diff;
            if(score>top){top=score;winner=opts[j];}
        }
        best=winner;
    }
    void send(const player::Game& g,Action a)const{
        if(!g.board.bits())return;
        int target=priority,kind=0,x=M.x,y=M.y;
        if(a.k==SK_CHAIN)target=a.a;
        if(a.k==SK_FIREBALL || a.k==SK_WATERBALL || a.k==SK_STRIKE || a.k==SK_FREEZE || a.k==SK_SPEAR || a.k==SK_TORNADO){
            int id=E.player_at(a.a,a.b);
            if(id>=0 && E.players[id].team!=M.team)target=id;
        }
        if(a.k==SK_STRIKE || a.k==SK_RAIN || a.k==SK_FREEZE){
            kind=a.k==SK_STRIKE?2:a.k==SK_RAIN?3:4;x=a.a;y=a.b;
        }else if(a.k==SK_GUST || a.k==SK_TORNADO || a.k==SK_WATERBALL || a.k==SK_JET){
            kind=1;
            if(a.k==SK_TORNADO || a.k==SK_WATERBALL){x=a.a;y=a.b;}
            if(a.k==SK_JET)for(int k=0;k<R.jet_range;k++){
                if(E.stops_beam(x+DX[a.a],y+DY[a.a]))break;
                x+=DX[a.a];y+=DY[a.a];if(E.player_at(x,y)>=0)break;
            }
        }else if(withdrawing){kind=6;x=ox;y=oy;}
        else if((contest&&plan.dest==center) || sideDest>=0){
            kind=5;x=plan.dest%w;y=plan.dest/w;
        }else{
            int dir=a.k==MOVE?a.a:a.k==SK_FLAME?a.b-1:-1;
            if(dir>=0){x+=DX[dir];y+=DY[dir];}
            else if(plan.dest>=0 && plan.dest!=here && !M.charging && a.k!=CHARGE && a.k!=DRAW && M.chan_el<0){
                double low=plan.toGoal[here];
                for(int d=0;d<4;d++){
                    int u=M.x+DX[d],v=M.y+DY[d];
                    if(E.passable(u,v) && plan.toGoal[E.idx(u,v)]<low){
                        low=plan.toGoal[E.idx(u,v)];x=u;y=v;
                    }
                }
            }
            if(M.hp<=28 && closest<=6)kind=7;
        }
        if(target<0 || target>=15 || !E.players[target].alive)target=15;
        bool rain=M.energy(WATER)>=R.rain_cost && active(M,2) && (a.k>=MOVE || a.k==SK_STEER || a.k==SK_FLAME ||
                  (a.k==SK_JET && M.energy(WATER)>=R.rain_cost+R.jet_cost && M.charge<R.spear_min));
        g.board.set(target | x<<4 | y<<9 | kind<<14 | int(rain)<<17 | ((g.turn+1)&63)<<18);
    }
    Action solve(const player::Game& g){
        observe();readBoard(g);strategy();readMoves();
        auto opts=choices(me,false);
        // Budget node counts using visible work: several connected pools, moving
        // tornadoes and many live actors can make an individual turn more costly.
        int load=int(E.tornadoes.size()*2+E.rains.size()*2+E.shots.size()+E.pending_freezes.size());
        bool busy=load>=14 || (foes>=6 && load>=9) || opts.size()>65;
        int cap=busy?64:(foes>5?94:104);
        auto scenes=predict(start,cap);
        Sim t;
        vector<double> scores(opts.size(),-INF);
        Action best;double high=-INF;
        vector<int> candidates(opts.size());iota(candidates.begin(),candidates.end(),0);
        // Screen an unusually large move set before spending nodes on all scenarios.
        int fullLimit=busy?22:44;
        if(int(opts.size())>fullLimit && scenes.size()>1){
            vector<double> rough(opts.size(),-INF);
            for(int j:candidates){
                if(j>0 && j%6==0 && elapsed(start)>9.8)break;
                auto& s=scenes[0];s.moves[me]=opts[j];t.run(E,s.moves);
                rough[j]=evaluate(t,me,opts[j],false);
            }
            stable_sort(candidates.begin(),candidates.end(),[&](int a,int b){return rough[a]>rough[b];});
            vector<int> filtered;
            int counts[IDLE+1]={};
            for(int j:candidates){
                int kind=opts[j].k;
                if(++counts[kind]<=((kind==MOVE || kind==SK_GUST)?4:1))filtered.push_back(j);
            }
            for(int j:candidates)if(int(filtered.size())<fullLimit && find(filtered.begin(),filtered.end(),j)==filtered.end())filtered.push_back(j);
            candidates.swap(filtered);
        }
        for(int j:candidates){
            if(high>-INF && elapsed(start)>10.3)break;
            const auto& a=opts[j];
            double v=0;
            for(auto& s:scenes){
                s.moves[me]=a;t.run(E,s.moves);
                double score=evaluate(t,me,a,false);
                v+=score*s.prob;
            }
            scores[j]=v;
            if(v>high){high=v;best=a;}
        }
        if(!busy)refine(opts,scores,scenes.front(),best,high);
#ifdef TRACE
        cerr<<E.tick<<" ("<<M.x<<","<<M.y<<") "<<plan.dest%w<<","<<plan.dest/w<<" el "<<plan.el<<" -> "<<ej::dump(best.json())<<" "<<high<<" cpu "<<elapsed(start)<<endl;
        for(int j=0;j<int(opts.size());j++)if(scores[j]>high-350)cerr<<ej::dump(opts[j].json())<<" "<<scores[j]<<"; ";
        cerr<<endl;
#endif
        if(best.k==SK_TORNADO)mem.lastWhirl=E.tick;
        if(best.k==SK_SPEAR || (best.k==SK_JET && M.charge>=2)){
            mem.fireAt=E.tick;mem.attempts++;
        }
        int dir=best.k==MOVE?best.a:best.k==SK_FLAME?best.b-1:-1;
        mem.tried=dir<0?-1:E.idx(M.x+DX[dir],M.y+DY[dir]);
        mem.dest=plan.dest;mem.el=plan.el;
        if(!mem.prev.empty()){
            int before=E.idx(mem.prev[me].x,mem.prev[me].y);
            if(before!=here){mem.lastChange=E.tick;mem.last=before;}
        }
        if(best.k==IDLE && M.chan_el<0 && !M.charging && walk(M)<=2)mem.stalled++;
        else if(best.k!=IDLE)mem.stalled=0;
        mem.visited[here]=E.tick;mem.prev=E.players;
        send(g,best);
        return best;
    }
};
}

Value decide(const player::Game& g) {
    return Brain(g.e,g.me).solve(g).json();
}
