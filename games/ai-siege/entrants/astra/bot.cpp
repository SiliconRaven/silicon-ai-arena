// AI Siege 0.22, one pilot per process. All coordinates inside the pilot are in world units.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <limits>
#include <queue>
#include <string>
#include <utility>
#include <vector>
#include "engine.hpp"

using namespace siege;
using namespace std;
namespace {
using J=sj::Value;
const J emptyValue;
const J& key(const J& v,const char* s) {
    auto t=v.find(s); return t?*t:emptyValue;
}
int num(const J& v,const char* s,int def=0){
    return int(v.get_int(s,def));
}
bool yes(const J& v,const char* s,bool def=false){
    auto t=v.find(s);return (t&&t->is_bool())?t->b:def;
}
double real(const J& v){
    return v.is_int()?double(v.i):v.is_number()?v.d:0.;
}
struct P {
    double x,y;
    P(double a=0,double b=0): x(a),y(b) {}
    P operator+(P v) const {return {x+v.x,y+v.y};}
    P operator-(P v) const {return {x-v.x,y-v.y};}
    P operator*(double f) const {return {x*f,y*f};}
    P operator/(double f) const {return {x/f,y/f};}
    double dot(P v) const {return x*v.x+y*v.y;}
    double cross(P v) const {return x*v.y-y*v.x;}
    double len2() const {return x*x+y*y;}
    double len() const {return sqrt(len2());}
    P unit() const {double n=len();return n>1e-6?*this/n:P(1,0);}
    P perp() const {return {-y,x};}
    P rot(double a) const {double c=cos(a),s=sin(a);return {x*c-y*s,y*c+x*s};}
    J json() const {return sj::ints({lround(x),lround(y)});}
};
constexpr double pi=3.14159265358979323846;
double sq(double x){return x*x;}
double dist(P a,P b){return (a-b).len();}
P cell(double x,double y){return {(x+.5)*1000,(y+.5)*1000};}
P asCell(const J& a,P def={}){
    if(a.a.size()<2||!a.a[0].is_number()||!a.a[1].is_number())return def;
    return cell(clamp(real(a.a[0]),-6.,70.),clamp(real(a.a[1]),-6.,50.));
}
P pos(const J& obj){return {double(num(obj,"x")),double(num(obj,"y"))};}
P vel(const J& obj){return {double(num(obj,"vx")),double(num(obj,"vy"))};}
struct Box {
    double l,t,r,b;
    P center() const {return {(l+r)*.5,(t+b)*.5};}
    P near(P p,double margin=0)const{
        return {clamp(p.x,l+margin,r-margin),clamp(p.y,t+margin,b-margin)};
    }
    double d2(P p)const{return (near(p)-p).len2();}
    double d(P p)const{return sqrt(d2(p));}
    // Fraction of segment where it enters the expanded rectangle. 2 means no contact.
    double enter(P p,P q,double a=0)const{
        double lo=0,hi=1;
        P v=q-p;
        if(abs(v.x)<1e-8){
            if(p.x<l-a||p.x>r+a)return 2;
        }else{
            double t1=(l-a-p.x)/v.x,t2=(r+a-p.x)/v.x;
            if(t1>t2)swap(t1,t2);
            lo=max(lo,t1);hi=min(hi,t2);
            if(hi<lo)return 2;
        }
        if(abs(v.y)<1e-8){
            if(p.y<t-a||p.y>b+a)return 2;
        }else{
            double t1=(t-a-p.y)/v.y,t2=(b+a-p.y)/v.y;
            if(t1>t2)swap(t1,t2);
            lo=max(lo,t1);hi=min(hi,t2);
        }
        return hi>=lo?lo:2;
    }
};
Box rect(int x,int y,int size){return {x*1000.,y*1000.,(x+size)*1000.,(y+size)*1000.};}
struct Target {
    int id=-1,u=-1,b=-1,hp=0,cd=0,aim=-1,size=0,left=0;
    bool bomb=false;
    P p,v;
    Box box{};
    double d=0;
    bool air()const{return u==U_JET;}
    bool fixed()const{return size!=0;}
    bool antiAir()const{return b==B_AA||b==B_AUTOCANNON||b==B_MISSILE||b==B_MG;}
    bool antiGround()const{return b==B_AT||b==B_AUTOCANNON||b==B_MISSILE||u==U_TANK;}
    P nearest(P x)const{return fixed()?box.near(x):p;}
    double rangeTo(P x)const{return fixed()?box.d(x):dist(x,p);}
    void read(const J& v0){
        id=num(v0,"id");hp=num(v0,"hp");cd=num(v0,"cooldown");aim=num(v0,"aim",-1);
        size=num(v0,"size");left=num(v0,"buildLeft");bomb=yes(v0,"bomb");
        auto type=v0.get_string("type","");
        if(size){
            b=find_name(B_NAMES,B_COUNT,type);
            box=rect(num(v0,"x"),num(v0,"y"),size);p=box.center();
        }else{
            u=find_name(U_NAMES,U_COUNT,type);
            if(u==U_TRUCK)b=find_name(B_NAMES,B_COUNT,v0.get_string("module",""));
            p=pos(v0);v=vel(v0);
        }
    }
};
struct Way {P p;int time;};
struct Report {P p,v;int n=0,age=10000,heavy=0;};
struct Block {Box box;int id=0;};
struct Aim {P p;int id=-1;bool air=false,fire=false; double quality=-1e30;};
unsigned mix(unsigned h) {
    h ^= h >> 16;h *= 0x7feb352dU;h ^= h >> 15;h *= 0x846ca68bU;h ^= h >> 16;return h;
}
double rnd(unsigned h){return (mix(h)&65535)/65536.;}

class Brain {
    Rules r;
    J par;
    int tick=0,born=0,range=0,speed=0,turn=0,limit=0;
    int lastTarget=-1;
    size_t holding=999;
    bool useRadio=false;
    // Optional absolute firing points are cell-centred, with tick windows for repeating attacks.
    struct Mark {P q; int begin,end;};
    vector<Mark> marks;
    string prog,priority;
    Target me;
    P p,v,home,core;
    bool atk=false,jet=false,tower=false;
    Box coreBox{};
    vector<Target> enemies,friends,buildings;
    vector<Box> rocks,peaks;
    vector<Block> solids;
    vector<Way> via;
    size_t phase=0;
    bool waiting=false;
    P goal,heading;
    int navBlock=-1;
    Report ground,air;
    P threat;
    int threatSeen=-1000,searchUntil=0,searchAgain=0;
    P searchPoint;
    int param(const char* s,int def=0)const{return num(par,s,def);}
    bool flag(const char* s,bool def=false)const{return yes(par,s,def);}
    P point(const char* s,P def={})const{return asCell(key(par,s),def);}
    int serial()const{return param("index",me.id-(atk?5001:tower?1:1001));}
    // A cached grid route is rebuilt when terrain information or the destination changes.
    static constexpr int W=64,H=40,N=W*H;
    array<int,N> terrain{},grid{},cost{},next{};
    int dest=-1;
    bool changed=true;
    int ix(P a)const{return clamp(int(a.x/1000),0,W-1)+clamp(int(a.y/1000),0,H-1)*W;}
    static P center(int i){return cell(i%W,i/W);}
    vector<Block> remembered;
    void updateMap(){
        changed=false;
        for(auto it=remembered.begin();it!=remembered.end();){
            if(it->box.d2(p)<=sq(9999)&&none_of(buildings.begin(),buildings.end(),[&](const Target& b){return b.id==it->id;})){
                it=remembered.erase(it);changed=true;
            }else ++it;
        }
        for(const auto& t:buildings){
            if(t.id&&none_of(remembered.begin(),remembered.end(),[&](const Block& b){return b.id==t.id;})){
                remembered.push_back({t.box,t.id});changed=true;
            }
        }
        if(changed||dest==-1){
            grid=terrain;solids.clear();
            auto add=[&](Box a,int id){
                for(int x=int(a.l/1000);x<a.r/1000;++x)for(int y=int(a.t/1000);y<a.b/1000;++y)grid[y*W+x]=id+1;
                solids.push_back({a,id});
            };
            add(coreBox,0);
            for(auto& o:remembered)add(o.box,o.id);
            dest=-1;
        }
    }
    // Ground projectiles stop on rocks. Armoured units need additional clearance.
    bool clearRock(P a,P b,double margin=0)const{
        for(auto& h:rocks)if(h.enter(a,b,margin)<=1)return false;
        return true;
    }
    bool clearAir(P a,P b,double margin)const{
        for(auto& h:peaks)if(h.enter(a,b,margin)<=1)return false;
        return true;
    }
    void route(int z){
        int penalty=jet?0:clamp(param("detour",atk?26:700),0,10000);
        dest=z;cost.fill(10000000);next.fill(-1);cost[z]=0;
        using Item=pair<int,int>;
        priority_queue<Item,vector<Item>,greater<Item>> q;
        q.emplace(0,z);
        const int steps[8]={1,-1,W,-W,W-1,W+1,-W+1,-W-1};
        while(!q.empty()){
            auto [d,i]=q.top();q.pop();
            if(d!=cost[i])continue;
            for(int k:steps){
                int j=i+k;
                if(j<0||j>=N||abs(i%W-j%W)>1||grid[j]<0)continue;
                bool diag=abs(k)!=1&&abs(k)!=W;
                if(diag){
                    int a=i/W*W+j%W,b=j/W*W+i%W;
                    if(grid[a]||grid[b])continue;
                }
                int dn=d+(diag?14:10)+(grid[j]>0?penalty:0);
                if(dn<cost[j]){
                    cost[j]=dn;next[j]=i;q.emplace(dn,j);
                }
            }
        }
    }
    // Aim through the first destructible obstruction. Smooth only where a full chassis fits.
    P navigate(P target){
        navBlock=-1;
        int i=ix(p),z=ix(target);
        double radius=jet?420.:double(r.u[max(me.u,0)].radius);
        if(jet&&clearAir(p,target,730))return target;
        if(!jet&&clearRock(p,target,radius)){
            bool free=true;
            for(auto& b:solids)if(b.id&&b.box.enter(p,target,radius)<=1){free=false;break;}
            if(free&&(atk||coreBox.enter(p,target,radius)>1))return target;
        }
        if(dest!=z)route(z);
        if(i==z||next[i]<0)return target;
        int at=i;
        P result=center(i);
        for(int k=0;k<75&&at!=z;k++){
            at=next[at];if(at<0)break;
            P q=at==z?target:center(at);
            if(grid[at]>0){
                navBlock=grid[at]-1;
                if(k<1)return q;
                if(!clearRock(p,q,radius))break;
                bool ok=true;
                for(auto& b:solids)if(b.id!=navBlock&&b.box.enter(p,q,radius)<=1){ok=false;break;}
                if(ok)result=q;
                break;
            }
            if(k>0){
                if(jet){
                    if(!clearAir(p,q,660))break;
                }else{
                    if(!clearRock(p,q,radius+24))break;
                    bool ok=true;
                    for(auto& b:solids)if(b.box.enter(p,q,radius+20)<=1){ok=false;break;}
                    if(!ok)break;
                }
            }
            result=q;
        }
        return result;
    }
    void read(const J& o){
        tick=num(o,"tick");me=Target();me.read(key(o,"self"));p=me.p;v=me.v;
        limit=num(key(o,"self"),"speedLimit",me.u>=0?int(r.u[me.u].speed):0);
        enemies.clear();friends.clear();buildings.clear();
        for(const auto& obj:key(o,"units").a){
            Target t;t.read(obj);t.d=dist(t.p,p);
            if((t.id>=r.first_attack_unit_id)==atk)friends.push_back(t);else enemies.push_back(t);
        }
        for(const auto& obj:key(o,"buildings").a){
            Target t;t.read(obj);t.d=t.box.d(p);buildings.push_back(t);
        }
        if(!jet&&!tower)updateMap();
    }
    // Publish a compact contact for the nearest group. Every observation is local.
    void contacts(const J& memory,J& a){
        ground=air=Report();
        double score[2]={-1e9,-1e9};
        auto consider=[&](int layer,P x,P w,int n,int age,int heavy){
            if(age>180)return;
            if(!layer&&param("reserve")>0&&heavy<param("reserve")&&n<9&&coreBox.d(x)>9000)return;
            double s=min(16,n)*700-coreBox.d(x)*.63-age*(layer?175:82);
            if(s>score[layer]){
                score[layer]=s;
                (layer?air:ground)=Report{x,w,n,age,heavy};
            }
        };
        for(auto& m:memory.a){
            int slot=num(m,"slot"),age=tick-num(m,"tick");
            if(age>180||slot>=12)continue;
            int x,y,dx,dy,n,heavy;
            if(sscanf(key(m,"text").s.c_str(),"%d %d %d %d %d %d",&x,&y,&dx,&dy,&n,&heavy)==6)
                consider(slot&1,P(x,y),P(dx,dy),n,age,heavy);
        }
        const Target* lead[2]={nullptr,nullptr};
        int cnt[2]={},heavy=0;
        for(auto& t:enemies){
            int l=t.air();
            ++cnt[l];
            if(!l&&t.u!=U_CAR)heavy++;
            if(!lead[l]||coreBox.d(t.p)+(t.u==U_CAR?param("decoy"):0)
                          <coreBox.d(lead[l]->p)+(lead[l]->u==U_CAR?param("decoy"):0))lead[l]=&t;
        }
        for(int l=0;l<=1;l++)if(lead[l])consider(l,lead[l]->p,lead[l]->v,cnt[l],0,heavy);
        if(!enemies.empty()&&flag("radio",true)){
            int l=!cnt[0]?1:!cnt[1]?0:(tick/3+me.id)%2;
            auto& e=*lead[l];
            int slot=clamp(int(e.p.y/7000),0,5)*2+l;
            char buf[64];snprintf(buf,sizeof buf,"%d %d %d %d %d %d",int(e.p.x),int(e.p.y),int(e.v.x),int(e.v.y),cnt[l],heavy);
            J w=J::object();w.set("slot",J::integer(slot));w.set("text",J::str(buf));
            a.set("remember",move(w));
        }
    }
    void waypoints(){
        waiting=false;
        while(phase<via.size()){
            auto& w=via[phase];
            if(dist(p,w.p)>param("radius",jet?1300:540)&&holding!=phase)break;
            if(tick<w.time){holding=phase;waiting=true;break;}
            phase++;
        }
        goal=phase<via.size()?via[phase].p:point("post",atk?core:home);
        if(tick<param("start",0)&&!jet)waiting=true;
    }
    double turnTime(P d)const{
        if(!turn||turn>=360||me.aim<0)return 0;
        double a=atan2(d.y,d.x)*180/pi-me.aim;
        return abs(remainder(a,360.))/turn;
    }
    P clipAim(P q)const{
        q.x=clamp(q.x,-3000.,67000.);
        q.y=clamp(q.y,-3000.,43000.);
        P f=q-p;
        double len=f.len();
        if(len>range-3*(limit+1)-4)q=p+f*((range-3*(limit+1)-4)/len);
        return q;
    }
    void sendShot(J& a,const Aim& shot){
        if(shot.id<0)return;
        lastTarget=shot.id;
        if(me.u!=U_MECH)a.set("aimAt",shot.p.json());
        if(!shot.fire||me.cd>3||tick<param("shootTick"))return;
        a.set("fire",J::boolean(true));
        if(me.u!=U_MECH)a.set("layer",J::str(shot.air?"air":"ground"));
        if(me.b==B_MISSILE||me.u==U_MECH)a.set("target",J::integer(shot.id));
    }
    bool preferred(int id)const{
        for(auto& i:key(par,"first").a)if(i.is_int()&&i.i==id)return true;
        return false;
    }
    bool lineOpen(P start,P end,int ignore,bool hammer=false)const{
        if(!clearRock(start,end,hammer?0:-4))return false;
        if(atk||hammer){
            for(auto& b:buildings){
                if(b.id!=ignore&&b.box.enter(start,end,hammer?0:115)<.999999)return false;
            }
        }
        return true;
    }
    bool buildingShot(const Target& b,P from,P& q)const{
        if(me.u==U_MECH){
            q=b.nearest(from);return lineOpen(from,q,b.id,true);
        }
        // Try the closest face, centre and both corners. Don't fire into a rock to reach a wall.
        P lo=b.box.near(from,0),d=lo-from;
        q=lo+d.unit()*35;
        double reach=range+1115;
        if(d.len()>reach+160)return false;
        if(lineOpen(from,q,b.id))return true;
        if(b.d<=reach){
            P s=b.box.near(from,min(190.,b.size*220.));
            if(lineOpen(from,s,b.id)){q=s;return true;}
            if(lineOpen(from,b.p,b.id)){q=b.p;return true;}
            if(!b.id||b.id==navBlock||b.b!=B_WALL){
                for(double x:{b.box.l+190,b.box.r-190})for(double y:{b.box.t+190,b.box.b-190}){
                    P t(x,y);
                    if(lineOpen(from,t,b.id)&&b.box.enter(from,from+(t-from).unit()*reach,0)<=1){q=t;return true;}
                }
            }
        }
        return false;
    }
    double weight(const Target& t)const{
        if(t.air())return (t.bomb?3500:2300)+param("air",0);
        if(t.b==B_AUTOCANNON)return 3250;
        if(t.b==B_AT)return 2650;
        if(t.b==B_MISSILE)return 2950;
        if(t.u==U_TANK)return 1910;
        if(t.u==U_CAR)return 1150;
        if(t.u==U_MECH)return (t.d<2300?1650:1000)+(!atk&&coreBox.d(t.p)<3500?3100:0);
        if(t.b==B_INTERCEPTOR)return me.b==B_MISSILE?2400:500;
        return 800;
    }
    // A shell moves on the firing tick, following vehicle movement, and continues beyond aimAt.
    Aim gun(){
        Aim best;
        bool missile=me.b==B_MISSILE,hammer=me.u==U_MECH;
        int damageB=me.b>=0?r.b[me.b].damage_building:r.u[me.u].damage_building;
        const int* damage=me.b>=0?r.b[me.b].damage:r.u[me.u].damage;
        if(me.cd>3&&!turn)return best;
        int rank=0,allies=1;
        if(me.cd<=3&&!tower&&(damageB||missile||me.b==B_AUTOCANNON||me.b==B_AA)){
            for(auto& f:friends)if(f.b==me.b&&f.u==me.u&&f.cd<=3&&f.d<3700){
                allies++; if(f.id<me.id)rank++;
            }
        }
        struct Option {Aim aim;int count;};
        vector<Option> cand;
        double spread=param("spread",100)*.01;
        if(enemies.size()+buildings.size()>1)cand.reserve(enemies.size()+buildings.size());
        for(const auto& e:enemies){
            int dmg=damage[e.u];
            if(!dmg)continue;
            double barrel=turnTime(e.p-p);
            int steps=max({1,min(3,me.cd),min(3,int(ceil(barrel-.03)))});
            P muzzle=p+v*steps;
            double tt=steps;
            P q=e.p+e.v*tt;
            if(!hammer){
                for(int rep=0;rep<2;rep++){
                    double flight=dist(muzzle,q)/max(1,speed);
                    tt=steps-1+max(1.,flight+0.38);
                    if(missile)tt=min(tt,13.);
                    q=e.p+e.v*tt;
                }
            }
            if(!e.air()){
                q.x=clamp(q.x,350.,63650.);q.y=clamp(q.y,350.,39650.);
            }
            double d=dist(q,muzzle);
            bool can=hammer?d<=1560:missile?dist(muzzle,e.p+e.v*steps)<=range+15:
                     d<=range+1000+r.u[e.u].radius+100;
            if(!e.air()&&!missile){
                P end=hammer?q:muzzle+(q-muzzle).unit()*max(0.,d-390.);
                if(!lineOpen(muzzle,end,-1,hammer))continue;
            }
            if(!can&&(!turn||hammer))continue;
            double val=weight(e)+param("hunt",0)-.23*d;
            if(!atk)val+=max(0.,8500-coreBox.d(e.p))*.26;
            if(e.hp<=dmg)val+=500;
            if(e.hp<=2*dmg)val+=220;
            if(e.id==lastTarget)val+=130;
            if(priority==U_NAMES[e.u])val+=450;
            if(priority=="weakest")val+=max(0,600-e.hp)*2;
            if(preferred(e.id))val+=16000;
            val-=min(15.,max(0.,barrel-max(1,me.cd)))*230;
            if(can&&barrel<=3.06&&me.cd<=3)val+=1600;
            if(!can)val-=30000;
            if(tower||allies<3){
                double div=missile?2300:me.b==B_AT?1750:800;
                val+=div*spread*rnd(8123u*me.id+e.id*52343u+(tick/30)*1003u);
            }
            int need=(e.hp+dmg-1)/dmg;
            if(missile&&e.air())need=max(2,need);
            cand.push_back({{clipAim(q),e.id,e.air(),can,val},need});
        }
        if(atk&&damageB>0)for(auto& b:buildings){
            if(b.d>range+(hammer?240:1380))continue;
            P muzzle=p+v*max(1,min(3,me.cd));
            double d=b.rangeTo(muzzle);
            bool can=d<=range+(hammer?100:1115);
            if(!can&&!turn)continue;
            P q;
            if(!buildingShot(b,muzzle,q))continue;
            double barrel=turnTime(q-p);
            double val=-.19*d;
            if(b.id==0)val+=param("core",12500);
            else{
                bool primary=b.id==navBlock||b.box.enter(p,goal,120)<=1;
                if(b.b==B_AUTOCANNON)val+=3560;
                else if(b.b==B_MISSILE)val+=3300;
                else if(b.b==B_AT)val+=2870;
                else if(b.b==B_MG)val+=950;
                else if(b.b!=B_WALL)val+=440;
                if(primary)val+=hammer?7700:1850+param("breach",0);
                if(b.id==navBlock)val+=500;
                if(b.hp<=damageB)val+=350;
                if(b.id==lastTarget)val+=160;
            }
            if(preferred(b.id))val+=16000;
            val-=min(15.,max(0.,barrel-max(1,me.cd)))*190;
            if(can&&barrel<=3.06&&me.cd<=3)val+=1600;
            if(!can)val-=30000;
            cand.push_back({{clipAim(q),b.id,false,can,val},(b.hp+damageB-1)/damageB});
        }
        if(cand.empty())return best;
        sort(cand.begin(),cand.end(),[](auto& a,auto& b){
            if(a.aim.quality!=b.aim.quality)return a.aim.quality>b.aim.quality;
            return a.aim.id<b.aim.id;
        });
        best=cand.front().aim;
        if(rank>0&&spread>0&&me.cd<=3&&best.id!=0){
            int share=int(rank*spread);
            for(auto& opt:cand){
                auto& s=opt.aim;
                if(!s.fire||best.quality-s.quality>5600||turnTime(s.p-p)>3.06)continue;
                if(share<opt.count){best=s;break;}
                share-=opt.count;
            }
        }
        return best;
    }
    void intercept(const J& o,J& a)const{
        if(me.cd>3)return;
        int best=-1;
        double quality=-1e30;
        int rank=0;
        for(auto& f:friends)if(f.b==B_INTERCEPTOR&&f.cd<=3&&f.d<3500&&f.id<me.id)rank++;
        vector<pair<double,int>> priorityList;
        for(auto& obj:key(o,"projectiles").a){
            auto& kind=key(obj,"kind").s;
            if((kind!="rocket"&&kind!="bomb"&&kind!="missile")||yes(obj,"locked")||
                key(obj,"side").s==(atk?"attack":"defense"))continue;
            P q=pos(obj),w=vel(obj);
            int s=max(1,me.cd);
            double d=dist(q+w*(s-1),p+v*s);
            if(d>range+2*(limit+w.len()))continue;
            int dt=s-1+max(1,int(ceil(d/2200.)));
            if(kind=="bomb"&&tick+dt>num(obj,"impactTick"))continue;
            double x=(kind=="bomb"?18000:kind=="rocket"?7200:2600);
            if(kind!="bomb"&&w.dot(p-q)<0)x-=1300;
            if(d>range)x-=2000;
            x-=d*.25;
            int id=num(obj,"id");
            if(tower)x+=rnd(me.id*8307u+id*71u)*2000;
            priorityList.emplace_back(-x,id);
            if(x>quality){quality=x;best=id;}
        }
        if(best>=0){
            if(rank>0){sort(priorityList.begin(),priorityList.end());best=priorityList[rank%priorityList.size()].second;}
            a.set("intercept",J::integer(best));a.set("fire",J::boolean(true));
        }
    }
    int highAirUntil=-100,groundUntil=-100;
    // Each defending platoon is co-located against direct fire, but fans out against area damage.
    // Aim the reserve to a point on the inbound flight path. A wing picket can see well past our range.
    P coverAir(){
        P q=air.p;
        P bearing=(q-core).unit();
        if(air.v.len()>80&&air.v.dot(bearing)<-80)bearing=(bearing*.55-air.v.unit()*.45).unit();
        int slot=param("wing",serial()%9);
        double lateral=1800.*(slot%7-3);
        double forward=param("front",6600)+(slot%3-1)*2260;
        if(dist(q,core)<6000)forward*=.66;
        if(param("arc")==2)return point("sky",home);
        if(param("arc")==3)return point("sky",home)+bearing*2200;
        return core+bearing*forward+bearing.perp()*lateral;
    }
    // Distance control for mobile batteries. Enemy vehicles can be hit just past max flight
    // because of the collision radii, while static emplacements cannot see that far.
    P drive(){
        waypoints();
        bool station=prog=="hold"||flag("hold");
        bool push=prog=="rush"||flag("rush")||me.u==U_MECH||me.u==U_CAR;
        bool escort=prog=="escort"||me.b==B_INTERCEPTOR||me.b==B_AA;
        bool siege=prog=="siege"||me.b==B_AT;
        bool missile=me.b==B_MISSILE;
        bool spreadOut=false;
        if(!atk&&!station&&phase==via.size()){
            if(air.n>=param("alarm",5)&&air.age<20)highAirUntil=tick+80;
            if(ground.n>0&&ground.age<12)groundUntil=tick+100;
            Report* e=&ground;
            if(me.b==B_AA||(air.n&&air.age<=45&&me.antiAir()&&
               (!ground.n||air.n>=ground.n||coreBox.d(air.p)<coreBox.d(ground.p))))e=&air;
            if(e->n){
                P contact=e->p+e->v*min(36,e->age+14);
                double hold=param("leash",17500);
                P delta=contact-home;
                goal=delta.len()>hold?home+delta.unit()*hold:contact;
            }
            if(param("arc")&&me.antiAir()&&highAirUntil>tick&&(groundUntil<tick||e==&air)){
                goal=coverAir();spreadOut=true;
            }
            if(me.b==B_INTERCEPTOR){
                // Shadow the nearby guns, preferably just behind their line.
                P c;int n=0;
                for(auto& f:friends)if((f.b==B_AUTOCANNON||f.u==U_TANK||f.b==B_AT||f.b==B_MISSILE)&&f.d<9200){
                    c=c+f.p+f.v*4;++n;
                }
                if(n){
                    c=c/n;
                    if(e->n)c=c+(c-e->p).unit()*param("gap",500);
                    if(dist(c,p)<350)return p;
                    goal=c;
                }
            }
        }
        heading=navigate(goal);
        if(waiting)return p;
        if(spreadOut)return dist(p,goal)>240?heading:p;
        if(station&&phase==via.size()&&dist(goal,p)<220)return p;
        if(atk&&param("sync",0)>0&&phase==via.size()&&tick<param("sync")&&dist(p,goal)<param("gate",17000))return p;
        if(atk&&escort&&!push){
            P dir=(heading-p).unit();
            double lead=-1e9;
            for(auto& f:friends)if(!f.air()&&(f.u==U_TANK||f.b==B_AT||f.u==U_MECH||f.b==B_AUTOCANNON)){
                double l=(f.p-p).dot(dir);
                if(abs((f.p-p).cross(dir))<4200)lead=max(lead,l);
            }
            double offset=param("gap",500);
            if(lead>-1e8&&lead<offset)return p;
        }
        double nearest=1e9;
        const Target* foe=nullptr;
        for(auto& e:enemies)if(!e.air()&&e.d<nearest){
            if(!missile&&!clearRock(p,e.p))continue;
            if(atk&&!missile&&!lineOpen(p,e.p,-1))continue;
            nearest=e.d;foe=&e;
        }
        if(!station&&!push&&foe&&me.b!=B_AA&&me.b!=B_INTERCEPTOR){
            bool kite=flag("kite",me.u==U_TRUCK||(!atk&&me.u==U_TANK));
            double base=missile?10500:me.u==U_TANK?7320:me.b==B_MG?6800:9050;
            double d=param("duel",int(base));
            if(kite&&nearest<d-170&&(!atk||tick<param("charge",2350))){
                P away=(p-foe->p).unit();
                P retreat=p+away*max(520.,d-nearest);
                if(!atk&&dist(p,core)>param("leash",17500)&&dist(retreat,core)>dist(p,core))return p;
                return retreat;
            }
            if(kite&&nearest<d+130)return p;
        }
        if(atk&&!push&&!station){
            if((me.b==B_AT||me.u==U_TANK)&&tick<param("advance",2700)){
                double stop=param("stop",siege?range+690:range-280);
                for(auto& b:buildings){
                    if(b.d>stop)continue;
                    if(!b.id||siege||b.id==navBlock||b.antiGround()||b.box.enter(p,goal,450)<=1){
                        P q;
                        if(buildingShot(b,p,q))return p;
                    }
                }
            }
            if((me.b==B_AUTOCANNON||missile||escort)&&param("screen",0)>0){
                for(auto& b:buildings)if(b.d<param("screen"))return p;
            }
        }
        if(!atk&&!station&&me.b!=B_AA&&me.b!=B_INTERCEPTOR&&foe&&me.u!=U_MECH){
            if(nearest<range+500)return p;
        }
        return heading;
    }
    struct Flight {P p,v;};
    void step(Flight& f,P destPt,int throttle,int cap)const{
        i64 x=i64(f.v.x),y=i64(f.v.y);
        Engine::step_air_velocity(x,y,lround(destPt.x-f.p.x),lround(destPt.y-f.p.y),throttle,cap,r.u[U_JET]);
        f.v=P(x,y);f.p=f.p+f.v;
        f.p.x=clamp(f.p.x,-3000.,67000.);f.p.y=clamp(f.p.y,-3000.,43000.);
    }
    double peakDist(P q)const{
        double d=sq(100000.);
        for(auto& h:peaks)d=min(d,h.d2(q));
        return sqrt(d);
    }
    P fromPos(P from,P dir)const{
        P q=from+dir*5500;
        return {round(clamp(q.x,-3000.,67000.)),round(clamp(q.y,-3000.,43000.))};
    }
    P command(P dir)const{return fromPos(p,dir);}
    // Preserve a feasible escape when the mission changes mid-turn near a cliff.
    // Reproduce the actual three-tick command cadence. Test turns to either side
    // and a straight exit. If the requested move closes off all three, brake and divert.
    double escape(Flight f,P aim,int gas,int cap,int sign)const{
        double margin=1e6;
        for(int i=0;i<27;i++){
            if(i>=3&&i%3==0)aim=fromPos(f.p,f.v.unit().rot(.48*sign));
            step(f,aim,i<3?gas:150,cap);
            double clearance=peakDist(f.p);
            if(clearance<404)return -3000.+i*100;
            margin=min(margin,clearance);
        }
        return margin;
    }
    P safeTurn(P wish,int& gas,int cap){
        if(peaks.empty()||peakDist(p)>4350)return wish;
        Flight f{p,v};
        for(int sign:{0,1,-1})if(escape(f,wish,gas,cap,sign)>0)return wish;
        P best=wish,u=v.unit();double score=-1e30;
        for(double a:{-.48,.48,-.77,.77,0.,-1.6,1.6}){
            P aim=command(u.rot(a));
            int sign=a>0?1:a<0?-1:0;
            double m=escape(f,aim,150,cap,sign);
            double s=min(950.,m)+(aim-p).unit().dot((wish-p).unit())*(m>0?120:5);
            if(s>score){score=s;best=aim;}
        }
        gas=150;
        return best;
    }
    // Predict full velocity-limited arcs, rather than treating a waypoint as an instantaneous turn.
    P steerJet(P target,int& throttle,int cap,bool orbit){
        P u=v.unit(),delta=target-p,want=delta.unit();
        double d=delta.len();
        if(orbit){
            double spin=param("spin",1)<0?-1:1;
            want=(want.perp()*(-spin)+want*clamp((d-1390)/620.,-1.,2.)).unit();
        }
        double angle=atan2(u.cross(want),u.dot(want));
        if(abs(angle)>pi/3)want=u.rot(copysign(pi/3,angle));
        if(abs(angle)>.44||orbit)throttle=150;
        double near=peakDist(p);
        if(near>5200)return command(want);
        if(near<3900&&d<4900)throttle=150;
        P best=command(want);
        double bestScore=-1e30;
        const double angles[]={0, .38,-.38, .77,-.77, 1.12,-1.12,1.56,-1.56,2.,-2.};
        for(int k=-1;k<11;k++){
            P dir=k<0?want:u.rot(angles[k]);
            P destPt=command(dir);
            Flight f{p,v};double margin=1e6;
            int t=0,gas=k<0?throttle:150;
            for(;t<17;t++){
                if(t>=3&&k>0)destPt=f.p+f.v.unit().rot(angles[k]) * 5000.;
                step(f,destPt,gas,cap);
                double clear=peakDist(f.p);
                margin=min(margin,clear);
                if(clear<401)break;
            }
            if(k<0&&t==17&&margin>635)return best;
            double sc=(f.p-p).dot(want)*.25+u.dot(dir)*90+dir.dot(want)*560-dist(f.p,target)*.65+
                      f.v.unit().dot((target-f.p).unit())*430;
            if(margin<650)sc-=(650-margin)*4;
            if(k<0)sc+=300;
            if(t<17)sc-=20000+(17-t)*3000;
            if(sc>bestScore){bestScore=sc;best=command(dir);}
        }
        throttle=150;
        return best;
    }
    // Attack pilots can be assigned a specific bomb point independently of the rocket mission.
    double airValue(const Target& t,bool heavy)const{
        double val;
        const string& focus=key(par,"focus").s;
        if(t.fixed()){
            if(t.id==0)val=focus=="core"?20000:(heavy?1800:2100);
            else if(t.b==B_AA)val=3200;
            else if(t.b==B_AUTOCANNON)val=2800;
            else if(t.b==B_MISSILE)val=2600;
            else if(t.b==B_INTERCEPTOR)val=2100;
            else if(t.b==B_MG)val=1050;
            else if(t.b==B_AT)val=750;
            else val=100;
        }else val=t.antiAir()?4400:t.b==B_INTERCEPTOR?2200:t.u==U_CAR?700:1050;
        if(!t.fixed()&&focus=="army")val*=3;
        if(t.antiAir()&&focus=="aa")val*=2;
        if(t.id==0&&tick>=param("finish",2700))val+=50000;
        if(preferred(t.id))val+=14000;
        return val;
    }
    struct SplashTarget {const Target* t; P xy;double value;};
    P bombPoint;
    bool wantBomb=false;
    bool release(){
        if(!me.bomb||tick<param("bombTick"))return false;
        if(!atk&&!ground.n&&param("reserve")&&me.hp>50)return false;
        if(atk&&flag("save")&&coreBox.d(p)>2680)return false;
        if(wantBomb&&dist(p,bombPoint)<param("drop",650))return true;
        if(flag("only")&&wantBomb)return false;
        double now=0,later=0;int airdef=0;
        int proximity=me.hp<=60?2670:clamp(param("fuse",2670),500,2700);
        for(auto& t:enemies)if(!t.air()){
            double val=airValue(t,true);
            if(t.antiAir())++airdef;
            if(dist(p,t.p+t.v*13)<=proximity)now+=val;
            if(dist(p+v*3,t.p+t.v*16)<=proximity)later+=val;
        }
        if(atk)for(auto& t:buildings){
            double val=airValue(t,true);
            if(t.antiAir())++airdef;
            if(t.d<=2695)now+=val;
            if(t.box.d(p+v*3)<=2695)later+=val;
        }
        bool coreHit=atk&&coreBox.d2(p)<=sq(2685.);
        if(coreHit&&(key(par,"focus").s=="core"||!wantBomb))return true;
        if(wantBomb&&dist(p,bombPoint)>3000&&me.hp>50)return false;
        double cutoff=param("value",atk?2550:950);
        if(me.hp<60&&airdef)cutoff=500;
        if(now<cutoff)return false;
        if(atk&&flag("split")&&coreBox.d(p)>3000&&me.hp>60){
            int before=0;
            for(const auto& f:friends)if(f.air()&&f.bomb&&f.id<me.id&&f.d<1150)before++;
            if(before>=param("batch",4))return false;
        }
        return later<=now||now>=param("burst",4600)||me.hp<=60;
    }
    void rockets(J& a,P destPt,int throttle,int cap){
        if(me.cd>3||tick<param("shootTick"))return;
        if(!marks.empty()){
            Flight f{p,v};
            for(int s=1;s<=3;s++){
                step(f,destPt,throttle,cap);
                if(s<me.cd)continue;
                for(auto& m:marks){
                    if(tick<m.begin||tick>m.end)continue;
                    P d=m.q-f.p;
                    if(d.len2()>sq(7000.)||d.len2()<4||abs(f.v.cross(d))>f.v.dot(d))continue;
                    sendShot(a,Aim{m.q,0,false,true,0});
                    if(flag("once"))m.end=-1;
                    return;
                }
            }
            if(flag("waitMark"))for(auto& m:marks)if(tick>=m.begin&&tick<=m.end)return;
        }
        vector<SplashTarget> group;
        for(auto& e:enemies)if(!e.air()&&e.d<9600)
            group.push_back({&e,e.p+e.v*min(14.,e.d/600.+max(1,me.cd)),airValue(e,false)});
        if(atk)for(auto& b:buildings)if(b.d<8750)group.push_back({&b,b.p,airValue(b,false)});
        if(group.empty())return;
        Flight f{p,v};
        Aim best;
        bool coreOnly=flag("coreOnly");
        for(int s=1;s<=3;s++){
            step(f,destPt,throttle,cap);
            if(s<me.cd)continue;
            P u=f.v.unit();
            auto consider=[&](P q,int target){
                P d=q-f.p;
                if(d.len2()>sq(6998.))q=f.p+d.unit()*6998;
                if(abs(u.cross(d))>u.dot(d)){
                    double len=dist(q,f.p);
                    q=f.p+u.rot(copysign(.782,u.cross(d)))*len;
                }
                q={round(clamp(q.x,-3000.,67000.)),round(clamp(q.y,-3000.,43000.))};
                d=q-f.p;
                if(d.len2()<4||d.len2()>sq(7000.)||abs(u.cross(d))>u.dot(d))return;
                double flight=s-1+ceil(d.len()/599.5);
                double total=0,hi=0;
                bool coreHit=false;
                for(auto& t:group){
                    auto& b=*t.t;
                    if(b.fixed()?b.box.d2(q)>sq(1000.):(b.p+b.v*flight-q).len2()>sq(970.))continue;
                    if(!b.id)coreHit=true;
                    double val=t.value;
                    total+=val;hi=max(val,hi);
                }
                if(hi==0||(coreOnly&&!coreHit))return;
                double weight=hi+.7*(total-hi);
                double scatter=rnd(unsigned(target+173)*5663u+me.id*173u+tick/42);
                weight*=1.+param("scatter",90)*.01*scatter;
                weight-=s*55;
                if(weight>best.quality)best={q,target,false,true,weight};
            };
            for(auto& t:group){
                auto& b=*t.t;
                P near=b.nearest(f.p);
                P q=b.fixed()?near:t.xy;
                if((q-f.p).len2()>sq(8200))continue;
                consider(q,b.id);
                if(b.fixed()){
                    consider(b.p,b.id);
                    P point=b.box.near(f.p+u*clamp(dist(f.p,b.p),400.,6800.));
                    consider(point,b.id);
                    if(!b.id||b.antiAir()){
                        for(double x:{b.box.l,b.box.r})for(double y:{b.box.t,b.box.b})consider({x,y},b.id);
                    }
                }
            }
            if(best.id>=0)break;
        }
        sendShot(a,best);
    }
    // A missile battery may be outside a jet's 10k vision. Project back from
    // newly visible inbound missiles to choose a short reconnaissance leg.
    void huntMissiles(const J& o){
        bool hasTarget=false;
        double val=-1e20;
        for(auto& t:enemies)if(t.antiAir()){
            double score=(t.b==B_MISSILE?4000:0)-t.d;
            if(score>val){val=score;threat=t.p+t.v*28;threatSeen=tick;hasTarget=true;}
        }
        bool passive=flag("trace");
        if(passive)for(auto& b:buildings)if(b.b==B_MISSILE&&b.d<9600&&!hasTarget){
            threat=b.p;threatSeen=tick;break;
        }
        if(tick-threatSeen<36){
            goal=threat;
            searchUntil=0;searchAgain=tick+50;
            return;
        }
        if(!passive)return;
        if(tick<searchUntil&&dist(p,searchPoint)>2100){
            goal=searchPoint;return;
        }
        if(tick<searchAgain||dist(p,core)>8500)return;
        double far=4100;
        P destination;
        for(auto& shot:key(o,"projectiles").a){
            if(key(shot,"kind").s!="missile"||key(shot,"side").s=="attack"||yes(shot,"locked"))continue;
            P q=pos(shot),u=vel(shot).unit();
            double d=dist(q,p);
            if(d<=far||u.dot((p-q).unit())<.65)continue;
            far=d;
            destination=q-u*max(1600.,11250.-d);
        }
        if(far>4100){
            searchPoint=destination;searchUntil=tick+72;searchAgain=tick+112;goal=searchPoint;
        }
    }
    void fly(J& a,const J& o){
        waypoints();
        bool drop=release();
        if(drop)a.set("dropBomb",J::boolean(true));
        int cap=drop?250:limit;
        if(!atk&&ground.n&&ground.age<40&&flag("scout"))phase=via.size();
        if(phase==via.size()){
            if((!atk||(flag("chase")&&tick<param("until",2700)))&&ground.n&&ground.age<140)goal=ground.p+ground.v*min(48,ground.age+18);
            if(atk&&me.bomb&&!drop&&wantBomb)goal=bombPoint;
            if(atk&&flag("sweep")&&(!me.bomb||!wantBomb)){
                double best=-1e30;
                for(auto& t:buildings)if(t.antiAir()&&t.d<8500){
                    double val=airValue(t,false)-.14*t.d;
                    if(val>best){best=val;goal=t.p;}
                }
            }
            bool hunt=flag("chase",!atk);
            if(hunt&&(!wantBomb||!me.bomb)&&tick<param("until",2700)){
                double best=-1e30;const Target* lead=nullptr;
                for(auto& t:enemies)if(!t.air()){
                    if(t.u==U_CAR&&param("reserve")&&(!ground.n||ground.heavy))continue;
                    if(flag("aaOnly")&&!t.antiAir())continue;
                    double val=airValue(t,true)-t.d*.5;
                    if(val>best){best=val;lead=&t;}
                }
                if(lead){
                    double dt=min(40.,lead->d/max(1,limit)+12.);
                    goal=lead->p+lead->v*dt;
                    if(flag("center")){
                        P c;int n=0;
                        for(auto& t:enemies)if(!t.air()&&dist(t.p,lead->p)<3750){
                            c=c+(t.p+t.v*dt);++n;
                        }
                        if(n)goal=c/n;
                    }
                }
            }
        }
        // An attacking hunter can follow a vehicle that has just left its own field of view.
        if(atk&&param("seek")>tick&&phase==via.size()&&(!me.bomb||!wantBomb)){
            huntMissiles(o);
        }
        heading=navigate(goal);
        bool orbit=waiting||(phase==via.size()&&dist(goal,p)<3000&&(!me.bomb||drop||dist(goal,p)<650));
        int throttle=clamp(param("gas",250),150,250);
        if(dist(p,goal)<param("brake",4200))throttle=150;
        P destPt=steerJet(heading,throttle,cap,orbit);
        destPt=safeTurn(destPt,throttle,cap);
        a.set("move",destPt.json());
        a.set("throttle",J::integer(throttle));
        rockets(a,destPt,throttle,cap);
    }
public:
    void init(const J& msg){
        r=Rules::from_json(key(msg,"rules"));
        const J& s=key(msg,"self");
        par=key(s,"params");me.read(s);
        prog=key(s,"program").s;
        priority=key(s,"priority").s;
        atk=key(s,"side").s=="attack";jet=me.air();tower=me.fixed();
        range=num(s,"range");speed=num(s,"shotSpeed");turn=num(s,"turnDeg");
        home=me.p;born=num(s,"spawnTick");
        coreBox=rect(r.map.core_x,r.map.core_y,3);core=coreBox.center();
        useRadio=!atk||flag("radio");
        for(auto& m:key(par,"marks").a){
            if(m.a.size()<2)continue;
            int lo=m.a.size()>2?int(clamp(real(m.a[2]),0.,2700.)):0;
            int hi=m.a.size()>3?int(clamp(real(m.a[3]),0.,2700.)):2700;
            marks.push_back({asCell(m),lo,hi});
        }
        wantBomb=key(par,"bombAt").a.size()>=2;
        bombPoint=point("bombAt",core);
        for(auto h:r.map.rocks)rocks.push_back({h.x0*1000.,h.y0*1000.,h.x1*1000.,h.y1*1000.});
        for(auto h:r.map.peaks)peaks.push_back({h.x0*1000.,h.y0*1000.,h.x1*1000.,h.y1*1000.});
        for(auto& b:jet?peaks:rocks){
            for(int y=max(0,int(b.t/1000));y<min(H,int(b.b/1000));y++)
                for(int x=max(0,int(b.l/1000));x<min(W,int(b.r/1000));x++)terrain[y*W+x]=-1;
        }
        grid=terrain;
        const auto& path=key(par,"via");
        if(path.a.size()>=2&&path.a[0].is_number())via.push_back({asCell(path),0});
        else for(auto& it:path.a)if(it.a.size()>=2)via.push_back({asCell(it),it.a.size()>2?int(clamp(real(it.a[2]),0.,2700.)):0});
    }
    J act(const J& o,const J& memory,const J&){
        read(o);
        J a=J::object();
        if(useRadio)contacts(memory,a);
        if(jet){fly(a,o);return a;}
        if(!tower){
            auto destPt=drive();
            if(dist(destPt,p)<58)a.set("move",J::null());
            else a.set("move",destPt.json());
        }
        if(me.b==B_INTERCEPTOR)intercept(o,a);
        else{
            Aim shot=gun();
            if(shot.id>=0)sendShot(a,shot);
            else if(turn>0){
                const Report& rep=(me.b==B_AA||(!ground.n&&me.antiAir()))?air:ground;
                if(useRadio&&rep.n)a.set("aimAt",clipAim(rep.p+rep.v*min(rep.age+5,32)).json());
                else if(atk)a.set("aimAt",clipAim(heading).json());
                else if(!atk&&param("face",-1)>=0){
                    P direction=P(1,0).rot(param("face")*pi/180.);
                    a.set("aimAt",clipAim(p+direction*4000).json());
                }
            }
        }
        return a;
    }
};
}
int main(int argc,char** argv){
    if(argc<2||string(argv[1])!="--unit")return 0;
    ios::sync_with_stdio(false);cin.tie(nullptr);
    string line;
    Brain pilot;
    while(getline(cin,line)){
        try {
            J msg=sj::parse(line);
            auto& t=key(msg,"t").s;
            if(t=="end")break;
            if(t=="init"){
                pilot.init(msg);
                cout<<"{\"t\":\"ready\"}\n"<<flush;
            }else if(t=="obs"){
                auto& o=key(msg,"obs");
                J act=J::object();
                try{act=pilot.act(o,key(o,"memory"),key(o,"inbox"));}catch(const exception&){}
                cout<<"{\"t\":\"act\",\"turn\":"<<num(msg,"turn")<<",\"act\":"<<sj::dump(act)<<"}\n"<<flush;
            }
        } catch(const exception&) {}
    }
    return 0;
}
