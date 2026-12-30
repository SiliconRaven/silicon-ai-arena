#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <iostream>
#include <limits>
#include <queue>
#include <string>
#include <utility>
#include <vector>

#include "engine.hpp"

namespace {
using namespace siege;

struct Point {
    i64 x = 0, y = 0;
    Point operator+(Point b) const { return {x+b.x, y+b.y}; }
    Point operator-(Point b) const { return {x-b.x, y-b.y}; }
    Point operator*(i64 k) const { return {x*k, y*k}; }
    Point operator/(i64 k) const { return {x/k,y/k}; }
    bool operator==(Point b) const { return x == b.x && y == b.y; }
    bool operator!=(Point b) const { return !(*this == b); }
};

i64 dot(Point a, Point b) { return a.x*b.x + a.y*b.y; }
i64 cross(Point a, Point b) { return a.x*b.y - a.y*b.x; }
i64 sq(Point a) { return dot(a, a); }
double length(Point a) { return std::sqrt(static_cast<double>(sq(a))); }
i64 dist(Point a, Point b) { return isqrt(sq(a-b)); }
bool near(Point a, Point b, i64 r) { return r >= 0 && sq(a-b) <= r*r; }

Point scale(Point a, double s) {
    return {static_cast<i64>(std::lround(a.x*s)), static_cast<i64>(std::lround(a.y*s))};
}

Point sized(Point a, double size) {
    const double n = length(a);
    return n > 0 ? scale(a, size/n) : Point{};
}

Point direction(int angle, i64 size) {
    return {size*cos_deg(angle)/10000, size*sin_deg(angle)/10000};
}

int bearing(Point a) {
    // atan2 locates a small arc; the engine's integer trig table settles its ties.
    const int center = (static_cast<int>(std::lround(std::atan2(a.y, a.x)*57.29577951308232))+360)%360;
    int best = center;
    i64 value = std::numeric_limits<i64>::min();
    for (int k = center-2; k <= center+2; ++k) {
        const int angle = (k+360)%360;
        const i64 next = a.x*cos_deg(angle) + a.y*sin_deg(angle);
        if (next > value || (next == value && angle < best)) {
            value = next;
            best = angle;
        }
    }
    return best;
}

uint32_t mix(uint32_t n) {
    n ^= n >> 16;
    n *= 0x7feb352du;
    n ^= n >> 15;
    n *= 0x846ca68bu;
    return n ^ (n >> 16);
}

double noise(int a, int b) {
    return (mix(static_cast<uint32_t>(a)*197941u + static_cast<uint32_t>(b)) & 1023)/1023.0;
}

const sj::Value& field(const sj::Value& o, const char* key) {
    static const sj::Value empty;
    const auto* v = o.find(key);
    return v ? *v : empty;
}
int num(const sj::Value& o, const char* key, int fallback = 0) {
    return static_cast<int>(o.get_int(key, fallback));
}
bool flag(const sj::Value& o, const char* key, bool fallback = false) {
    const auto& v = field(o, key);
    return v.is_bool() ? v.b : fallback;
}
Point pos(const sj::Value& o, const char* x = "x", const char* y = "y") {
    return {o.get_int(x, 0), o.get_int(y, 0)};
}
sj::Value pair_json(Point p) { return sj::ints({p.x,p.y}); }

bool numeric(const sj::Value& value, double& out) {
    if (value.is_int()) out = static_cast<double>(value.i);
    else if (value.type == sj::Type::Float) out = value.d;
    else return false;
    return std::isfinite(out);
}

struct Box {
    i64 x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    Point nearest(Point p) const {
        return {std::clamp(p.x, x0, x1), std::clamp(p.y, y0, y1)};
    }
    Point center() const { return {(x0+x1)/2,(y0+y1)/2}; }
    i64 distance2(Point p) const { return sq(p-nearest(p)); }

    // Earliest intersection parameter of a finite segment, or >1 on a miss.
    double entry(Point start, Point delta, int pad = 0) const {
        double lo = 0, hi = 1;
        const auto axis = [&](i64 v, i64 dv, i64 a, i64 b) {
            if (dv == 0) return v >= a && v <= b;
            double t = static_cast<double>(a-v)/dv, u = static_cast<double>(b-v)/dv;
            if (t > u) std::swap(t,u);
            lo = std::max(lo,t);
            hi = std::min(hi,u);
            return lo <= hi;
        };
        return axis(start.x,delta.x,x0-pad,x1+pad) && axis(start.y,delta.y,y0-pad,y1+pad) ? lo : 2;
    }
};

struct Body {
    Point p, v;
};
struct UnitSeen {
    Body body;
    int id, type, module, hp, cd, aim, speed;
    bool enemy, bomb;
    double turn = 0, accel = 0;
};
struct Structure {
    Box box;
    int type = -1, hp = 0, build = 0, last = -1;
    bool alive = false;
};
struct Round {
    Body body;
    int id, kind, target, impact;
    bool enemy, locked;
};
struct Shot {
    Point aim;
    double merit = -1e20;
    int id = -1;
    bool air = false;
};
struct Course {
    Point move;
    int throttle;
};
struct Trace {
    double at = 2;
    int id = -1;  // -1 clear, -2 rock
};
struct Alert {
    Point p, v;
    int tick, count;
};
struct Risk {
    Point p;
    i64 radius;
    int cost;
};

class Bot {
public:
    explicit Bot(const sj::Value& init);
    sj::Value act(const sj::Value& obs);

private:
    Rules r;
    sj::Value params;
    std::string mode, priority, strike;
    int id = 0, type = -1, mount = -1;
    int range = 0, shotSpeed = 0, turnDeg = 0, vision = 0, siegeDamage = 0;
    int width = 0, height = 0, tick = 0, cd = 0, angle = 0, hp = 0, speed = 0;
    int leash, standoff, startTick, releaseTick, cruise, combatCruise, bombMin, dispersion;
    int corePriority, initialAngle, gunBias, spreadFire, arrival, breachCost;
    int passDistance, breakDistance, rocketMin, scatter, caution, unitStandoff, buildLeft = 0;
    bool fixed = false, attack = false, armedBomb = false;
    bool radio = false, listen = false, hold = false, bombEnabled = true, interceptEscort = false;
    bool hasGoal = false, hasAimHome = false, hasRally = false, hasExplicitPost = false;
    bool hardAim = false, press = false, routeBreach = false, protectCore = false;
    int followType = -1, followModule = -1;
    i64 radius = 0, cell = 1000, worldW = 0, worldH = 0;
    Body me;
    Point currentMove, home, goal, rally, aimHome;
    bool hasMove = false;

    std::vector<Point> waypoints, patrol;
    size_t waypoint = 0, patrolIndex = 0;
    std::vector<int> focus;
    std::vector<Box> rocks, peaks;
    std::vector<Risk> risks;
    std::vector<unsigned char> rockGrid, airCost;
    std::vector<int> occupancy, riskGrid;
    std::vector<Structure> known;
    std::vector<int> knownIds, visibleBuildings;
    std::vector<UnitSeen> units, previous;
    std::vector<Round> rounds;
    std::vector<Alert> alerts;
    int lastObservation = -999;
    int mapVersion = 0, routeVersion = -1, routeAt = -999;
    int blocker = -1, lastFoe = -1, lastShot = -1, lastShotAt = -999;
    Point routeGoal{-99999,-99999};
    std::vector<int> route;
    size_t routeIndex = 0;
    Point progressAt;
    int progressTick = -999;
    bool egress = false;
    Point away;
    int egressTick = -999, rocketAt = -999;
    int perchAt = -999, perchTarget = -1;
    Point perch;
    bool usePerch = false;
    bool lastWantedMove = false;
    std::vector<Box> nearbyPeaks;

    int setting(const char* key, int fallback, int low, int high) const {
        return static_cast<int>(std::clamp<i64>(params.get_int(key, fallback), low, high));
    }
    Box box(Rect value) const {
        return {value.x0*cell,value.y0*cell,value.x1*cell,value.y1*cell};
    }
    Box box(int x, int y, int size) const { return box({x,y,x+size,y+size}); }
    const Box& core() const { return known[0].box; }
    Point clamp(Point p, i64 margin = 0) const {
        return {std::clamp(p.x,-margin,worldW+margin),std::clamp(p.y,-margin,worldH+margin)};
    }
    bool gridPoint(const sj::Value& v, Point& out, bool air = false) const;
    void readRoute(const sj::Value& v, std::vector<Point>& points, bool air);
    int index(int x, int y) const { return y*width+x; }
    int index(Point p, int margin = 0) const;
    Point at(int index, int margin = 0) const;
    bool onGrid(int x, int y) const { return x >= 0 && y >= 0 && x < width && y < height; }
    void mark(int id);
    void setupMap();
    Point safeWaypoint(Point p) const;
    bool canHit(int targetType) const;
    int damage(int targetType) const;
    void readObs(const sj::Value& obs);
    void readBuildings(const sj::Value& obs);
    void writeAlert(sj::Value& action) const;

    bool blocked(Point p, int padding = 0) const;
    bool groundClear(Point start, Point end, int padding = 14) const;
    bool airClear(Point start, Point end, int padding) const;
    void search(Point goal, bool air, bool canBreach);
    Point path(Point goal, bool air = false, bool canBreach = false);
    Point stage(bool& active);
    void move(sj::Value& a, Point p) const;
    void stop(sj::Value& a) const;
    Body groundStep(Body body, Point dest, bool moving) const;
    Body airStep(Body body, Course course, bool drop) const;

    Trace trace(Point start, Point end, bool structures, bool hammer = false, int intended = -1) const;
    Point prediction(const UnitSeen& unit, double time) const;
    Point lead(const UnitSeen& unit, Point muzzle, int delay, int projectileSpeed) const;
    Point aimVector(Point muzzle, Point impact, int slack = 10) const;
    Point buildImpact(int building, Point hint) const;
    int focusRank(int building) const;
    double threat(const UnitSeen& unit) const;
    double unitMerit(const UnitSeen& unit, Point muzzle, int turns, bool estimateDamage = true) const;
    double incomingDamage(const UnitSeen& target, bool missileOnly) const;
    Shot gunShot(Body fireFrom, int delay, bool buildings, bool forMovement = false) const;
    Shot hammerShot(Body fireFrom, int delay) const;
    void gun(sj::Value& a, const Shot& shot, bool fire) const;
    void intercept(sj::Value& a) const;

    const UnitSeen* getFoe(bool gunOnly, bool forDefense) const;
    double fireExposure(Point p) const;
    Point firingPerch(int selected, bool& found);
    Point groundOrder();
    Point scatterFromAir(Point dest) const;
    void ground(sj::Value& a);
    double blastValue(Point impact, int delay, bool bomb, bool accountLaunched) const;
    Point airObjective();
    Course flightCourse(Point dest);
    Shot rocketShot(Course course, bool drop) const;
    void air(sj::Value& a, const sj::Value& self);
};

bool Bot::gridPoint(const sj::Value& v, Point& out, bool air) const {
    double x = 0, y = 0;
    if (!v.is_array() || v.a.size() != 2 || !numeric(v.a[0],x) || !numeric(v.a[1],y)) return false;
    const double margin = air ? static_cast<double>(r.air_margin)/cell : 0;
    if (x < -margin-0.5 || x > width+margin-0.5 || y < -margin-0.5 || y > height+margin-0.5) return false;
    out = clamp({static_cast<i64>(std::lround((x+0.5)*cell)),
                 static_cast<i64>(std::lround((y+0.5)*cell))}, air ? r.air_margin : 0);
    return true;
}

void Bot::readRoute(const sj::Value& v, std::vector<Point>& points, bool air) {
    Point p;
    if (gridPoint(v,p,air)) {
        points.push_back(p);
        return;
    }
    if (v.is_array())
        for (const auto& entry : v.a)
            if (points.size() < 36 && gridPoint(entry,p,air)) points.push_back(p);
}

int Bot::index(Point p, int margin) const {
    const int w = width+2*margin, h = height+2*margin;
    const int x = static_cast<int>((p.x+margin*cell)/cell);
    const int y = static_cast<int>((p.y+margin*cell)/cell);
    return std::clamp(y,0,h-1)*w+std::clamp(x,0,w-1);
}

Point Bot::at(int slot, int margin) const {
    const int w = width+2*margin;
    return {(slot%w-margin)*cell+cell/2,(slot/w-margin)*cell+cell/2};
}

Bot::Bot(const sj::Value& init) : r(Rules::from_json(field(init,"rules"))) {
    const auto& self = field(init,"self");
    mode = self.get_string("program","");
    params = field(self,"params");
    type = find_name(U_NAMES,U_COUNT,self.get_string("type",""));
    fixed = type < 0;
    attack = self.get_string("side","defense") == "attack";
    mount = find_name(B_NAMES,B_COUNT,self.get_string(fixed ? "type" : "module",""));
    id = num(self,"id");
    priority = params.get_string("priority",self.get_string("priority","nearest"));
    cell = r.cell;
    width = r.map.w;
    height = r.map.h;
    worldW = width*cell;
    worldH = height*cell;
    home = fixed ? pos(self,"cx","cy") : pos(self);
    radius = fixed ? 0 : r.u[type].radius;
    const auto& chassis = r.u[fixed ? U_TANK : type];
    const auto& weapon = r.b[mount < 0 ? B_CORE : mount];
    range = num(self,"range",mount >= 0 ? weapon.range : chassis.range);
    shotSpeed = num(self,"shotSpeed",mount >= 0 ? weapon.shot_speed : chassis.shot_speed);
    turnDeg = num(self,"turnDeg",mount >= 0 ? weapon.turn_deg : 0);
    vision = fixed ? weapon.vision : std::max(chassis.vision,weapon.vision);
    siegeDamage = attack ? (mount >= 0 ? weapon.damage_building : chassis.damage_building) : 0;

    // Programs choose defaults. Explicit order parameters can tune each unit.
    if (fixed) mode = "sentry";
    else if (type == U_JET && mode != "bomber" && mode != "patrol" && mode != "raid")
        mode = attack ? "bomber" : "patrol";
    else if (type != U_JET && mode != "assault" && mode != "breach" && mode != "escort" &&
             mode != "guard" && mode != "screen" && mode != "sapper" && mode != "artillery")
        mode = attack ? "assault" : "guard";
    strike = params.get_string("strike",attack ? (mode == "raid" ? "core" : "guns") : "armor");
    hold = flag(params,"hold",false);
    radio = flag(params,"radio",false);
    listen = flag(params,"listen",!attack && !fixed && type == U_JET);
    interceptEscort = mount == B_INTERCEPTOR && !fixed;
    hardAim = flag(params,"hard_focus",false);
    press = flag(params,"press",false);
    protectCore = !attack && flag(params,"protect_core",false);
    leash = setting("leash", mode == "screen" ? 14 : (type == U_JET ? 17 : 6),0,65)*cell;
    const int projectileMargin = mount == B_MISSILE ? 0 : r.extra_range;
    const int normalStandoff = type == U_MECH ? 1050 :
        (interceptEscort ? 5400 : std::max(500,range+projectileMargin-(mode == "artillery" ? 205 : 520)));
    standoff = setting("standoff",normalStandoff,450,18000);
    unitStandoff = setting("unit_standoff",mode == "artillery" ? std::max(standoff,range+projectileMargin+(mount == B_MISSILE ? -220 : 125)) : standoff,450,18000);
    scatter = setting("scatter",0,0,2400);
    caution = setting("caution",mode == "artillery" ? 2 : 0,0,9);
    startTick = setting("start",0,0,89)*r.tick_rate;
    releaseTick = setting("release",0,0,89)*r.tick_rate;
    cruise = setting("cruise",r.u[U_JET].speed,r.u[U_JET].min_speed,r.u[U_JET].speed);
    combatCruise = setting("combat_cruise",cruise,r.u[U_JET].min_speed,r.u[U_JET].speed);
    arrival = setting("arrival",type == U_JET ? 1150 : 405,100,2300);
    breachCost = setting("breach_cost",100,0,500);
    passDistance = setting("pass",mode == "raid" ? 5600 : 1750,700,7800);
    breakDistance = setting("egress",mode == "raid" ? 4100 : 5700,2400,10500);
    rocketMin = setting("rocket_min",mode == "raid" ? 55 : 0,0,1000);
    bombMin = setting("bomb_min", attack ? 95 : 75, 0, 1000);
    bombEnabled = flag(params,"auto_bomb",true);
    dispersion = setting("spread",0,0,7);
    corePriority = setting("core_bias",mode == "breach" ? 3 : 1,-4,12);
    gunBias = setting("air_bias",0,-6,9);
    spreadFire = setting("spread_fire",2,0,12);
    initialAngle = setting("face",attack ? 0 : 180,0,359);
    followType = find_name(U_NAMES,U_COUNT,params.get_string("follow",""));
    followModule = find_name(B_NAMES,B_COUNT,params.get_string("follow_module",""));
    if (!fixed) {
        hasExplicitPost = gridPoint(field(params,"post"),home,type == U_JET);
        hasGoal = gridPoint(field(params,"goal"),goal,type == U_JET);
        hasRally = gridPoint(field(params,"rally"),rally,type == U_JET);
        readRoute(field(params,"via"),waypoints,type == U_JET);
        readRoute(field(params,"patrol"),patrol,type == U_JET);
    }
    hasAimHome = gridPoint(field(params,"look"),aimHome,type == U_JET);
    for (const char* key : {"focus","first"}) {
        const auto& f = field(params,key);
        if (f.is_int() && f.i >= 0 && f.i < r.first_unit_id) focus.push_back(static_cast<int>(f.i));
        for (const auto& item : f.a)
            if (item.is_int() && item.i >= 0 && item.i < r.first_unit_id) focus.push_back(static_cast<int>(item.i));
    }
    setupMap();
    if (!fixed) {
        for (auto& p : waypoints) p = safeWaypoint(p);
        for (auto& p : patrol) p = safeWaypoint(p);
        if (hasRally) rally = safeWaypoint(rally);
        if (hasGoal) goal = safeWaypoint(goal);
        if (!attack && hasExplicitPost) home = safeWaypoint(home);
    }
}

void Bot::setupMap() {
    known.resize(r.first_unit_id);
    known[0] = {box(r.map.core_x,r.map.core_y,r.b[B_CORE].size),B_CORE,r.b[B_CORE].hp,0,-1,true};
    knownIds.push_back(0);
    if (fixed) {
        for (Rect q : r.map.rocks) rocks.push_back(box(q));
        return;
    }
    for (Rect q : r.map.rocks) rocks.push_back(box(q));
    for (Rect q : r.map.peaks) peaks.push_back(box(q));
    if (type == U_JET) {
        const int margin = static_cast<int>(r.air_margin/cell);
        const int w = width+2*margin, h = height+2*margin;
        airCost.assign(w*h,0);
        for (const Box& q : peaks) {
            const int x0 = std::max<i64>(0,q.x0/cell+margin-3);
            const int y0 = std::max<i64>(0,q.y0/cell+margin-3);
            const int x1 = std::min<i64>(w-1,q.x1/cell+margin+2);
            const int y1 = std::min<i64>(h-1,q.y1/cell+margin+2);
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    const int g = y*w+x;
                    const i64 d2 = q.distance2(at(g,margin));
                    const int cost = d2 < 700*700 ? 255 :
                        (d2 < 1050*1050 ? 70 : (d2 < 1650*1650 ? 15 : 0));
                    airCost[g] = std::max<int>(airCost[g],cost);
                }
            }
        }
        return;
    }
    rockGrid.assign(width*height,0);
    occupancy.assign(width*height,-1);
    riskGrid.assign(width*height,0);
    for (Rect q : r.map.rocks)
        for (int y = std::max(0,q.y0); y < std::min(height,q.y1); ++y)
            for (int x = std::max(0,q.x0); x < std::min(width,q.x1); ++x) rockGrid[index(x,y)] = 1;
    mark(0);
    for (const auto& row : field(params,"layout").a) {
        if (row.a.size() != 4) continue;
        i64 j, x, y;
        if (!row.a[0].as_int(j) || !row.a[1].as_int(x) || !row.a[2].as_int(y) || !row.a[3].is_string()) continue;
        const int b = find_name(B_NAMES,B_COUNT,row.a[3].s);
        if (j <= 0 || j >= r.first_unit_id || b < 0 || b == B_MINE || b == B_CORE) continue;
        const int s = r.b[b].size;
        if (x < 0 || y < 0 || x > width-s || y > height-s || known[j].alive) continue;
        known[j] = {box(x,y,s),b,r.b[b].hp,0,-1,true};
        knownIds.push_back(j);
        mark(j);
    }
    for (const auto& row : field(params,"risk").a) {
        if (!row.is_array() || row.a.size() != 4) continue;
        Point p;
        double rad = 0, cost = 0;
        if (!numeric(row.a[2],rad) || !numeric(row.a[3],cost)) continue;
        sj::Value center = sj::Value::array();
        center.push(row.a[0]);
        center.push(row.a[1]);
        if (!gridPoint(center,p)) continue;
        risks.push_back({p,static_cast<i64>(std::clamp(rad,0.0,30.0)*cell),
                         static_cast<int>(std::clamp(cost,0.0,200.0))});
    }
    for (const Risk& risk : risks)
        for (int g = 0; g < width*height; ++g)
            if (near(at(g),risk.p,risk.radius)) riskGrid[g] += risk.cost;
}

Point Bot::safeWaypoint(Point p) const {
    const bool air = type == U_JET;
    const int m = air ? static_cast<int>(r.air_margin/cell) : 0;
    const int w = width+2*m;
    const int h = height+2*m;
    const int request = index(p,m);
    const auto legal = [&](int slot) { return air ? airCost[slot] < 255 : !rockGrid[slot]; };
    bool safe = legal(request);
    if (safe && air) {
        for (const Box& q : peaks)
            if (q.distance2(p) < 730*730) { safe = false; break; }
    }
    if (safe) return p;
    i64 closest = std::numeric_limits<i64>::max();
    int best = request;
    for (int y = std::max(0,request/w-5); y <= std::min(h-1,request/w+5); ++y)
        for (int x = std::max(0,request%w-5); x <= std::min(w-1,request%w+5); ++x) {
            const int slot = y*w+x;
            const i64 d = sq(at(slot,m)-p);
            if (legal(slot) && d < closest) {
                best = slot;
                closest = d;
            }
        }
    return closest == std::numeric_limits<i64>::max() ? p : at(best,m);
}

void Bot::mark(int j) {
    const Box& b = known[j].box;
    for (int y = b.y0/cell; y < b.y1/cell; ++y)
        for (int x = b.x0/cell; x < b.x1/cell; ++x) occupancy[index(x,y)] = j;
}

bool Bot::canHit(int targetType) const { return damage(targetType) > 0; }

int Bot::damage(int targetType) const {
    if (targetType < 0 || targetType >= U_COUNT) return 0;
    return mount >= 0 ? r.b[mount].damage[targetType] : (type >= 0 ? r.u[type].damage[targetType] : 0);
}

void Bot::readBuildings(const sj::Value& obs) {
    visibleBuildings.clear();
    if (fixed) return;
    bool changed = false;
    for (const auto& raw : field(obs,"buildings").a) {
        const int j = num(raw,"id",-1);
        const int b = find_name(B_NAMES,B_COUNT,raw.get_string("type",""));
        if (j < 0 || j >= r.first_unit_id || b < 0 || b == B_MINE) continue;
        const int x = num(raw,"x"), y = num(raw,"y"), size = num(raw,"size",1);
        if (x < 0 || y < 0 || size <= 0 || size > 4 || x+size > width || y+size > height) continue;
        auto& old = known[j];
        const Box rect = box(x,y,size);
        if (old.type < 0) knownIds.push_back(j);
        changed |= !old.alive || old.box.x0 != rect.x0 || old.box.y0 != rect.y0 || old.type != b;
        old = {rect,b,num(raw,"hp"),num(raw,"buildLeft"),tick,true};
        visibleBuildings.push_back(j);
    }
    for (const int j : knownIds) {
        auto& b = known[j];
        if (b.alive && b.last != tick && b.box.distance2(me.p) <= static_cast<i64>(vision)*vision) {
            b.alive = false;
            changed = true;
        }
    }
    if (changed && type != U_JET) {
        ++mapVersion;
        std::fill(occupancy.begin(),occupancy.end(),-1);
        for (const int j : knownIds)
            if (known[j].alive) mark(j);
    }
}

void Bot::readObs(const sj::Value& obs) {
    units.swap(previous);
    units.clear();
    const int elapsed = std::max(1,tick-lastObservation);
    size_t old = 0;
    const char* ownSide = SIDE_NAMES[attack ? SIDE_ATK : SIDE_DEF];
    for (const auto& raw : field(obs,"units").a) {
        const int u = find_name(U_NAMES,U_COUNT,raw.get_string("type",""));
        if (u < 0) continue;
        const int module = u == U_TRUCK ? find_name(B_NAMES,B_COUNT,raw.get_string("module","")) : -1;
        UnitSeen next{{pos(raw),pos(raw,"vx","vy")},num(raw,"id"),u,module,num(raw,"hp"),num(raw,"cooldown"),
                      num(raw,"aim",-1),num(raw,"speedLimit",r.u[u].speed),raw.get_string("side","") != ownSide,
                      u == U_JET && flag(raw,"bomb")};
        if (u == U_JET && elapsed <= 6) {
            // Purchase order is stable, but a plane can enter or leave sight.
            const UnitSeen* last = nullptr;
            if (old < previous.size() && previous[old].id == next.id) last = &previous[old];
            else for (const auto& candidate : previous)
                if (candidate.id == next.id) { last = &candidate; break; }
            if (last) {
                next.turn = std::clamp(std::atan2(cross(last->body.v,next.body.v),dot(last->body.v,next.body.v))/elapsed,-0.15,0.15);
                next.accel = (length(next.body.v)-length(last->body.v))/elapsed;
                if (last->turn*next.turn > 0.00015)
                    next.turn = 0.76*next.turn + 0.24*last->turn;
            }
        }
        units.push_back(next);
        ++old;
    }
    lastObservation = tick;
    rounds.clear();
    const bool parseShots = fixed ? (mount == B_INTERCEPTOR || mount == B_MISSILE || cd <= 3) :
        (mount == B_INTERCEPTOR || mount == B_MISSILE || type == U_JET || cd <= 3);
    if (!fixed || parseShots) {
        for (const auto& raw : field(obs,"projectiles").a) {
            const auto& name = field(raw,"kind");
            if (!name.is_string() || (!parseShots && name.s != "bomb")) continue;
            const int kind = name.s == "bomb" ? P_COUNT : find_name(P_NAMES,P_COUNT,name.s);
            if (kind < 0) continue;
            const bool enemy = raw.get_string("side","") != ownSide;
            if (mount == B_INTERCEPTOR && (!enemy || (kind != P_MISSILE && kind != P_ROCKET && kind != P_COUNT))) continue;
            if (mount == B_MISSILE && (enemy || kind != P_MISSILE)) continue;
            rounds.push_back({{pos(raw),pos(raw,"vx","vy")},num(raw,"id"),kind,num(raw,"target",-1),
                              num(raw,"impactTick",-1),enemy,flag(raw,"locked")});
        }
    }
    alerts.clear();
    if (listen) {
        for (const auto& raw : field(obs,"memory").a) {
            const int stamp = num(raw,"tick",-1000), slot = num(raw,"slot",-1);
            if (slot < 0 || slot >= 8 || stamp < tick-105 || stamp >= tick) continue;
            int x, y, vx, vy, count;
            if (std::sscanf(raw.get_string("text","").c_str(),"g %d %d %d %d %d",&x,&y,&vx,&vy,&count) == 5)
                alerts.push_back({{x,y},{vx,vy},stamp,count});
        }
    }
    readBuildings(obs);
}

void Bot::writeAlert(sj::Value& a) const {
    if (!radio || (tick/r.decision_ticks+id)%4 != 0) return;
    const UnitSeen* best = nullptr;
    i64 bestValue = std::numeric_limits<i64>::max();
    int count = 0;
    for (const auto& u : units) {
        if (!u.enemy || u.type == U_JET) continue;
        ++count;
        const i64 value = core().distance2(u.body.p);
        if (value < bestValue) { best = &u; bestValue = value; }
    }
    if (!best) return;
    const int slot = ((bearing(best->body.p-core().center())+22)%360)/45;
    char buffer[62];
    std::snprintf(buffer,sizeof(buffer),"g %lld %lld %lld %lld %d",static_cast<long long>(best->body.p.x),
                  static_cast<long long>(best->body.p.y),static_cast<long long>(best->body.v.x),
                  static_cast<long long>(best->body.v.y),count);
    auto message = sj::Value::object();
    message.set("slot",sj::Value::integer(slot));
    message.set("text",sj::Value::str(buffer));
    a.set("remember",std::move(message));
}

bool Bot::blocked(Point p, int padding) const {
    const i64 extent = radius+padding;
    if (p.x < extent || p.y < extent || p.x > worldW-extent || p.y > worldH-extent) return true;
    const int x0 = (p.x-extent)/cell, y0 = (p.y-extent)/cell;
    const int x1 = std::min<i64>(width-1,(p.x+extent)/cell), y1 = std::min<i64>(height-1,(p.y+extent)/cell);
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const int g = index(x,y);
            if ((rockGrid[g] || occupancy[g] >= 0) && box(x,y,1).distance2(p) < extent*extent) return true;
        }
    }
    return false;
}

bool Bot::groundClear(Point start, Point end, int padding) const {
    const Point delta = end-start;
    const i64 n = std::max<i64>(1,(std::max(std::abs(delta.x),std::abs(delta.y))+214)/215);
    for (i64 k = 1; k <= n; ++k)
        if (blocked(start+(delta*k)/n,padding)) return false;
    return true;
}

bool Bot::airClear(Point start, Point end, int padding) const {
    for (const Box& q : peaks)
        if (q.entry(start,end-start,padding) <= 1) return false;
    return true;
}

void Bot::search(Point dest, bool air, bool canBreach) {
    const int m = air ? static_cast<int>(r.air_margin/cell) : 0;
    const int w = width+2*m, h = height+2*m, size = w*h;
    const int start = index(me.p,m), finish = index(dest,m);
    const int gx = finish%w, gy = finish/w;
    static constexpr int neighbors[8][2] = {{1,0},{-1,0},{0,1},{0,-1},{1,1},{1,-1},{-1,1},{-1,-1}};
    const auto estimate = [&](int p) {
        const int dx = std::abs(p%w-gx), dy = std::abs(p/w-gy);
        return 10*std::max(dx,dy)+4*std::min(dx,dy);
    };
    const auto open = [&](int p) {
        if (air) return airCost[p] != 255;
        return !rockGrid[p] && (occupancy[p] < 0 || canBreach);
    };
    using Node = std::pair<int,int>;
    std::priority_queue<Node,std::vector<Node>,std::greater<Node>> frontier;
    std::vector<int> weight(size,100000000), parent(size,-1);
    weight[start] = 0;
    frontier.emplace(estimate(start),start);
    int end = start, minEstimate = estimate(start);
    while (!frontier.empty()) {
        const auto [v,p] = frontier.top();
        frontier.pop();
        const int hCost = estimate(p);
        if (v != weight[p]+hCost) continue;
        if (hCost < minEstimate || (hCost == minEstimate && weight[p] < weight[end])) {
            end = p;
            minEstimate = hCost;
        }
        if (p == finish) break;
        const int x = p%w, y = p/w;
        for (const auto& d : neighbors) {
            const int nx = x+d[0], ny = y+d[1];
            if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
            const int n = ny*w+nx;
            if (!open(n)) continue;
            const bool diagonal = d[0] && d[1];
            if (diagonal) {
                const int horizontal = y*w+nx, vertical = ny*w+x;
                if (!open(horizontal) || !open(vertical)) continue;
                if (!air && ((occupancy[horizontal] >= 0 && occupancy[horizontal] != occupancy[n]) ||
                             (occupancy[vertical] >= 0 && occupancy[vertical] != occupancy[n]))) continue;
            }
            int next = weight[p]+(diagonal ? 14 : 10);
            if (air) next += airCost[n]/4;
            else {
                next += riskGrid[n];
                if (occupancy[n] >= 0 && occupancy[n] != occupancy[p] && occupancy[n] != 0)
                    next += (13+known[occupancy[n]].hp/12)*breachCost/100;
            }
            if (next < weight[n]) {
                weight[n] = next;
                parent[n] = p;
                frontier.emplace(next+estimate(n),n);
            }
        }
    }
    route.clear();
    for (int p = end; p >= 0 && p != start; p = parent[p]) route.push_back(p);
    std::reverse(route.begin(),route.end());
    routeIndex = 0;
    routeGoal = dest;
    routeVersion = mapVersion;
    routeBreach = canBreach;
    routeAt = tick;
}

Point Bot::path(Point dest, bool air, bool canBreach) {
    blocker = -1;
    dest = clamp(dest,air ? r.air_margin : 0);
    if (air && (peaks.empty() || airClear(me.p,dest,950))) return dest;
    if (!air && risks.empty() && near(me.p,dest,10000) && groundClear(me.p,dest)) return dest;
    const int m = air ? static_cast<int>(r.air_margin/cell) : 0;
    const int expiration = air ? 54 : 86;
    if (routeVersion != mapVersion || routeBreach != canBreach || !near(routeGoal,dest,air ? 1300 : 930) ||
        tick-routeAt > expiration+(id%7)*3 || (!air && tick-progressTick > 48 && tick-routeAt > 12)) {
        search(dest,air,canBreach);
    }

    const int here = index(me.p,m);
    const i64 reach = air ? 740 : 270;
    while (routeIndex < route.size() && near(me.p,at(route[routeIndex],m),reach))
        ++routeIndex;
    if (routeIndex >= route.size()) {
        if (air) return at(here,m);
        if (canBreach && blocked(dest)) blocker = occupancy[index(dest)];
        return at(here);
    }

    const size_t limit = std::min(route.size(),routeIndex+(air ? 12 : 8));
    size_t chosen = routeIndex;
    Point target = at(route[routeIndex],m);
    bool found = false;
    for (size_t j = routeIndex; j < limit; ++j) {
        const int slot = route[j];
        const Point next = at(slot,m);
        if (!air && occupancy[slot] >= 0) {
            blocker = occupancy[slot];
            break;
        }
        if (air && j > routeIndex && !airClear(me.p,next,850)) break;
        if (!air && !groundClear(me.p,next,j == routeIndex ? 0 : 14)) break;
        if (!air && !risks.empty() && j > routeIndex+1) break;
        target = next;
        chosen = j;
        found = true;
    }
    if (!air && !found && occupancy[route[routeIndex]] < 0) return at(route[routeIndex]);
    if (!air && !found) return at(here);
    // Keep the immediate waypoint while close to an inside corner.
    if (chosen > routeIndex && near(me.p,target,air ? 900 : 330)) routeIndex = chosen;
    return target;
}

Point Bot::stage(bool& active) {
    active = true;
    if (tick < startTick) return home;
    while (waypoint < waypoints.size()) {
        const Point w = waypoints[waypoint];
        bool reached = near(me.p,w,arrival);
        if (!reached && type != U_JET && siegeDamage == 0) {
            const int j = occupancy[index(w)];
            const i64 reach = radius+arrival+125;
            reached = j >= 0 && known[j].box.distance2(me.p) <= reach*reach;
        }
        if (!reached) return w;
        ++waypoint;
    }
    if (tick < releaseTick && hasRally) return rally;
    active = false;
    return {};
}

void Bot::move(sj::Value& a, Point p) const {
    p = clamp(p,type == U_JET ? r.air_margin : 0);
    if (!hasMove || p != currentMove) a.set("move",pair_json(p));
}

void Bot::stop(sj::Value& a) const {
    if (hasMove) a.set("move",sj::Value::null());
}

Body Bot::groundStep(Body body, Point dest, bool moving) const {
    Point desired;
    const Point dx = dest-body.p;
    const i64 d = isqrt(sq(dx));
    if (moving && d > r.arrive_dist) {
        const i64 s = std::min<i64>(speed,d);
        desired = {dx.x*s/d,dx.y*s/d};
    }
    Point change = desired-body.v;
    const i64 accel = r.u[type].accel, e = isqrt(sq(change));
    if (e > accel) change = {change.x*accel/e,change.y*accel/e};
    body.v = body.v+change;
    const i64 s = isqrt(sq(body.v));
    if (s > speed) body.v = {body.v.x*speed/s,body.v.y*speed/s};
    if (body.v.x && blocked(body.p+Point{body.v.x,0})) body.v.x = 0;
    body.p.x += body.v.x;
    if (body.v.y && blocked(body.p+Point{0,body.v.y})) body.v.y = 0;
    body.p.y += body.v.y;
    return body;
}

Body Bot::airStep(Body body, Course course, bool drop) const {
    const Point delta = course.move-body.p;
    Engine::step_air_velocity(body.v.x,body.v.y,delta.x,delta.y,course.throttle,drop ? r.u[U_JET].speed : speed,r.u[U_JET]);
    body.p = clamp(body.p+body.v,r.air_margin);
    return body;
}

Trace Bot::trace(Point start, Point end, bool structures, bool hammer, int intended) const {
    Trace out;
    const Point delta = end-start;
    for (const Box& q : rocks) {
        const double hit = q.entry(start,delta,hammer ? 0 : -1);
        if (hit < out.at && hit < (hammer ? 0.99999 : 1.0)) out = {hit,-2};
    }
    if (!structures) return out;
    const int padding = hammer ? 0 : std::max<i64>(0,r.proj_radius-30);
    for (const int j : knownIds) {
        if (!known[j].alive || (hammer && j == intended)) continue;
        const double hit = known[j].box.entry(start,delta,padding);
        if (hit < out.at && hit < (hammer ? 0.99999 : 1.00001)) out = {hit,j};
    }
    return out;
}

Point Bot::prediction(const UnitSeen& u, double time) const {
    time = std::clamp(time,0.0,45.0);
    if (u.type != U_JET) return clamp(u.body.p+scale(u.body.v,time));
    const double rotation = u.turn*0.78;
    if (std::abs(rotation) < 0.012) {
        const double speedNow = length(u.body.v);
        const double speedThen = std::clamp(speedNow+u.accel*time*0.55,
                                             static_cast<double>(r.u[U_JET].min_speed),static_cast<double>(u.speed));
        return clamp(u.body.p+scale(u.body.v,time*(speedNow+speedThen)/(2*std::max(1.0,speedNow))),r.air_margin);
    }
    const double arc = std::clamp(time*rotation,-1.7,1.7);
    const double along = std::sin(arc)/rotation, across = (1-std::cos(arc))/rotation;
    const Point lateral{-u.body.v.y,u.body.v.x};
    Point result = u.body.p+scale(u.body.v,along)+scale(lateral,across);
    const double rest = time-arc/rotation;
    if (rest > 0) result = result+scale(u.body.v,std::cos(arc)*rest)+scale(lateral,std::sin(arc)*rest);
    return clamp(result,r.air_margin);
}

Point Bot::lead(const UnitSeen& target, Point muzzle, int delay, int projectileSpeed) const {
    const double initial = std::max(0.0,delay-0.60);
    double flight = length(target.body.p-muzzle)/std::max(1,projectileSpeed);
    Point guess = target.body.p;
    for (int k = 0; k < 3; ++k) {
        guess = prediction(target,initial+flight);
        flight = length(guess-muzzle)/std::max(1,projectileSpeed);
    }
    return guess;
}

Point Bot::aimVector(Point muzzle, Point impact, int slack) const {
    const Point delta = impact-muzzle;
    const int limit = std::max(1,range-slack);
    if (sq(delta) > static_cast<i64>(limit)*limit) return clamp(muzzle+sized(delta,limit),r.air_margin);
    if (!sq(delta)) return clamp(muzzle+direction(angle < 0 ? initialAngle : angle,100),r.air_margin);
    return clamp(impact,r.air_margin);
}

Point Bot::buildImpact(int j, Point hint) const {
    const Box& b = known[j].box;
    const Point closest = b.nearest(hint);
    const i64 inset = 95;
    return {std::clamp(closest.x,b.x0+inset,b.x1-inset),std::clamp(closest.y,b.y0+inset,b.y1-inset)};
}

int Bot::focusRank(int building) const {
    for (size_t j = 0; j < focus.size(); ++j)
        if (focus[j] == building) return static_cast<int>(j);
    return -1;
}

double Bot::threat(const UnitSeen& u) const {
    static constexpr double base[U_COUNT] = {4.0,1.3,4.0,2.0,4.7};
    double v = base[u.type];
    if (u.type == U_TRUCK) {
        if (u.module == B_AT) v = 5.0;
        if (u.module == B_AUTOCANNON) v = 5.7;
        if (u.module == B_MISSILE) v = 4.0;
        if (u.module == B_AA) v = attack ? 3.2 : 1.0;
        if (u.module == B_INTERCEPTOR) v = attack ? 2.2 : 0.6;
    }
    if (u.type == U_JET) v += (u.bomb ? 3.4 : 0.0)+gunBias;
    if (!attack) {
        const i64 d = isqrt(core().distance2(u.body.p));
        if (u.type != U_JET && d < 8800) {
            v += (8800-d)/1700.0;
            if (u.type == U_MECH && d < 2500) v += 4.0;
        }
    }
    return v;
}

double Bot::incomingDamage(const UnitSeen& target, bool missileOnly) const {
    double sum = 0;
    for (const Round& p : rounds) {
        if (p.enemy || p.locked) continue;
        if (p.kind == P_MISSILE) {
            if (p.target == target.id) sum += r.b[B_MISSILE].damage[target.type];
            continue;
        }
        if (missileOnly) continue;
        if (p.kind == P_COUNT) {
            if (target.type != U_JET && p.impact >= tick &&
                near(prediction(target,p.impact-tick+1),p.body.p,r.u[U_JET].bomb.splash-100))
                sum += r.u[U_JET].bomb.damage[target.type];
            continue;
        }
        if (p.kind == P_ROCKET || (target.type == U_JET && p.kind != P_AA) ||
            (target.type != U_JET && p.kind == P_AA)) continue;
        const Point delta = target.body.p-p.body.p, relative = p.body.v-target.body.v;
        if (sq(delta) > 2500*2500 || dot(delta,relative) <= 0) continue;
        const i64 vel2 = sq(relative);
        const double time = static_cast<double>(dot(delta,relative))/std::max<i64>(1,vel2);
        if (time > 3.4 || !near(delta,scale(relative,time),r.u[target.type].radius+70)) continue;
        static constexpr int moduleForKind[P_COUNT] = {-1,-1,-1,B_AT,B_MG,B_AA,B_MISSILE,B_AUTOCANNON};
        const int module = moduleForKind[p.kind];
        sum += module >= 0 ? r.b[module].damage[target.type] : r.u[p.kind == P_TANK ? U_TANK : U_CAR].damage[target.type];
    }
    return sum;
}

double Bot::unitMerit(const UnitSeen& u, Point muzzle, int turns, bool estimateDamage) const {
    const int hit = damage(u.type);
    const double d = length(u.body.p-muzzle);
    const double inFlight = estimateDamage && (cd <= 3 || mount == B_MISSILE) ? incomingDamage(u,mount == B_MISSILE) : 0;
    const double hpLeft = std::max(1.0,u.hp-inFlight);
    double value = 20.0+threat(u)-d/1550.0;
    value += std::min<double>(hit,hpLeft)/std::max(10,hit)*2.5;
    value += 3.0/(0.7+hpLeft/std::max(1,hit));
    if (u.hp <= hit) value += 0.8;
    if (inFlight >= u.hp) value -= mount == B_MISSILE ? 17.0 : 7.0;
    if (priority == U_NAMES[u.type]) value += 3.6;
    if (priority == "weakest") value += 2.4/(0.7+u.hp/90.0);
    if (priority == "nearest") value -= d/5700.0;
    if (u.id == lastShot && tick-lastShotAt <= 21) value += 0.6;
    if (turns > 3) value -= 0.35*(turns-3);
    value += spreadFire*noise(id,u.id);
    return value;
}

Shot Bot::gunShot(Body fireFrom, int delay, bool buildings, bool forMovement) const {
    Shot best;
    const bool missile = mount == B_MISSILE;
    const int extra = missile ? 0 : r.extra_range;
    const auto turnsTo = [&](Point aim) {
        return turnDeg > 0 ? (std::abs(angle_diff(angle,bearing(aim-fireFrom.p)))+turnDeg-1)/turnDeg : 0;
    };
    for (const auto& u : units) {
        if (!u.enemy || !canHit(u.type)) continue;
        const bool air = u.type == U_JET;
        const int rTarget = r.u[u.type].radius+r.proj_radius;
        if (!near(fireFrom.p,u.body.p,range+extra+rTarget+500)) continue;
        const Point initial = missile ? prediction(u,std::min(delay,3)) : lead(u,fireFrom.p,delay,shotSpeed);
        Point impact = initial;
        int turns = turnsTo(impact);
        if (!missile && turns != delay && turns <= 3 && turns > delay) {
            impact = lead(u,fireFrom.p,turns,shotSpeed);
            turns = turnsTo(impact);
        }
        const int limit = range+extra+(missile ? 0 : rTarget-110);
        if (!near(fireFrom.p,impact,limit)) continue;
        if (!air && !missile) {
            const Point edge = impact+sized(fireFrom.p-impact,std::min(rTarget*0.55,length(impact-fireFrom.p)*0.45));
            if (trace(fireFrom.p,edge,attack).id != -1) continue;
        }
        double value = unitMerit(u,fireFrom.p,turns,!forMovement);
        if (missile && air) {
            const Point v = u.body.v, delta = u.body.p-fireFrom.p;
            const double n = std::max(1.0,length(delta));
            const double outward = dot(delta,v)/n;
            const double tail = std::max(1.0,shotSpeed-std::max(0.0,outward));
            if (outward > 30 && n*shotSpeed/tail > 15500) value -= 8;
            // Do not lead a crossing plane so far that the mount cannot bear in time.
            impact = prediction(u,std::min(5.0,1+n/2700));
        }
        if (value > best.merit)
            best = {aimVector(fireFrom.p,impact,type == U_TRUCK ? 25 : 12),value,u.id,air};
    }
    if (!buildings || siegeDamage <= 0) return best;

    for (const int j : visibleBuildings) {
        const auto& b = known[j];
        const i64 near2 = b.box.distance2(fireFrom.p);
        if (near2 > static_cast<i64>(range+extra-60)*(range+extra-60)) continue;
        const Point prev = buildImpact(j,fireFrom.p);
        std::array<Point,4> sample{prev,b.box.center(),
            buildImpact(j,{b.box.x0+140,b.box.y1-140}),
            buildImpact(j,{b.box.x1-140,b.box.y0+140})};
        Point aim;
        bool clear = false;
        Point front;
        for (const Point p : sample) {
            if (!near(fireFrom.p,p,range+extra+90)) continue;
            const Trace hit = trace(fireFrom.p,p,true);
            if (hit.id == j) {
                aim = aimVector(fireFrom.p,p,type == U_TRUCK ? 30 : 14);
                front = p;
                clear = true;
                break;
            }
        }
        if (!clear) continue;
        static constexpr double important[B_COUNT] = {-3,2,-0.5,-1,0,3.8,0,0.5,4.1};
        double value = 15.0+important[b.type]-isqrt(near2)/2300.0;
        if (j == 0) value += 7.6+corePriority*1.25+(b.hp < 1800 ? 2.2 : 0);
        if (j == blocker) value += 5.4;
        if (b.build > 0) value += 0.65;
        if (b.hp <= siegeDamage) value += 1.55;
        if (b.hp <= 2*siegeDamage) value += 0.6;
        if (b.type == B_AA && !forMovement) value += gunBias*0.6;
        const int f = focusRank(j);
        if (f >= 0) value += (hardAim ? 22.0 : 7.5)/(1+0.24*f);
        if (hasAimHome) value += std::max(0.0,4.0-length(front-aimHome)/1600);
        value += spreadFire*noise(id,j);
        if (turnDeg > 0) value -= 0.26*std::max(0,turnsTo(aim)-3);
        if (value > best.merit) best = {aim,value,j,false};
    }
    return best;
}

Shot Bot::hammerShot(Body fireFrom, int delay) const {
    Shot best;
    for (const auto& u : units) {
        if (!u.enemy || !canHit(u.type)) continue;
        const Point target = prediction(u,delay);
        if (!near(fireFrom.p,target,range) || trace(fireFrom.p,target,true,true).id != -1) continue;
        const double score = unitMerit(u,fireFrom.p,0);
        if (score > best.merit) best = {target,score,u.id,false};
    }
    if (attack) {
        for (const int j : visibleBuildings) {
            const auto& b = known[j];
            const Point target = b.box.nearest(fireFrom.p);
            if (!near(fireFrom.p,target,range) || trace(fireFrom.p,target,true,true,j).id != -1) continue;
            double score = 23.0+spreadFire*noise(id,j)-length(fireFrom.p-target)/1200;
            if (j == 0) score += 12+corePriority;
            if (j == blocker) score += 3.6;
            if (b.type == B_WALL) score -= 2.3;
            if (b.hp <= 150) score += 2.7;
            const int f = focusRank(j);
            if (f >= 0) score += (hardAim ? 21 : 8)/(1+0.25*f);
            if (score > best.merit) best = {target,score,j,false};
        }
    }
    return best;
}

void Bot::gun(sj::Value& a, const Shot& shot, bool fire) const {
    a.set("aimAt",pair_json(shot.aim));
    if (!fire) return;
    a.set("fire",sj::Value::boolean(true));
    a.set("layer",sj::Value::str(shot.air ? "air" : "ground"));
    if (mount == B_MISSILE) a.set("target",sj::Value::integer(shot.id));
}

void Bot::intercept(sj::Value& a) const {
    if (cd > r.decision_ticks || buildLeft > r.decision_ticks) return;
    const int wait = std::max(0,cd-1);
    double best = -1e20;
    int target = -1;
    for (const Round& p : rounds) {
        if (p.locked) continue;
        const Point atFire = p.body.p+p.body.v*wait;
        const i64 d = dist(me.p,atFire);
        if (d > range) continue;
        const int flight = std::max<i64>(1,(d+shotSpeed-1)/shotSpeed);
        double value = 0;
        if (p.kind == P_COUNT) {
            if (p.impact < tick+wait+flight) continue;
            const bool coreBlast = !attack && core().distance2(p.body.p) <= r.u[U_JET].bomb.splash*r.u[U_JET].bomb.splash;
            if (protectCore && !coreBlast) continue;
            value = 30.0-0.62*(p.impact-tick)+(coreBlast ? 27 : 0);
        } else if (p.kind == P_MISSILE) {
            if (protectCore) continue;
            value = 23.5;
            for (const auto& u : units) {
                if (u.id != p.target || u.enemy) continue;
                const i64 now = dist(u.body.p,atFire);
                if (now < 410*flight-170) value -= 12;
                if (u.type == U_JET) value += 3.5;
                if (u.hp <= r.b[B_MISSILE].damage[u.type]) value += 4;
                break;
            }
            if (p.target == id) value += 4.4;
        } else {
            value = 16.0;
            if (!attack) {
                const double eta = core().entry(atFire,p.body.v*12,900)*12;
                const bool towardCore = eta <= 12 && dot(p.body.v,core().center()-atFire) > 0;
                if (protectCore && (!towardCore || eta+1 < flight)) continue;
                if (towardCore) value += eta >= flight ? 20.0-eta*0.55 : 1.5;
                else if (core().distance2(atFire) < 1100*1100) value -= 8;
            }
            for (const auto& u : units) {
                if (u.enemy || u.type == U_JET) continue;
                if (near(u.body.p,p.body.p+p.body.v*4,1600)) { value += 4.5; break; }
            }
        }
        const uint32_t key = static_cast<uint32_t>(p.body.p.x*331+p.body.p.y*1129+p.body.v.x*7+p.body.v.y*17);
        value += 7.3*(mix(key+static_cast<uint32_t>(id)*17737u)%1024)/1023.0;
        value -= d/3400.0;
        if (value > best) { best = value; target = p.id; }
    }
    if (target >= 0) {
        a.set("fire",sj::Value::boolean(true));
        a.set("intercept",sj::Value::integer(target));
    }
}

const UnitSeen* Bot::getFoe(bool gunOnly, bool forDefense) const {
    const UnitSeen* best = nullptr;
    double bestScore = -1e20;
    for (const auto& u : units) {
        if (!u.enemy || (gunOnly && !canHit(u.type))) continue;
        const i64 d = dist(me.p,u.body.p);
        double score = threat(u)-d/1350.0+noise(id,u.id);
        if (forDefense) score -= dist(home,u.body.p)/3500.0;
        if (u.id == lastFoe) score += 0.55;
        if (u.type == U_JET && type != U_JET) score -= 1.5;
        if (score > bestScore) { bestScore = score; best = &u; }
    }
    return best;
}

double Bot::fireExposure(Point p) const {
    double exposure = 0;
    for (const int j : knownIds) {
        const Structure& b = known[j];
        if (!b.alive || b.type < 0 || !is_turret(b.type)) continue;
        const BuildingRule& gun = r.b[b.type];
        const int harm = gun.damage[type];
        if (!harm) continue;
        const Point muzzle = b.box.center();
        const i64 reach = gun.range+(b.type == B_MISSILE ? 0 : r.extra_range+radius+r.proj_radius/2);
        if (!near(p,muzzle,std::min(reach,gun.vision+200))) continue;
        if (b.type != B_MISSILE && trace(muzzle,p,false).id == -2) continue;
        exposure += 7.0*harm/std::max(1,gun.cooldown);
    }
    return exposure;
}

Point Bot::firingPerch(int selected, bool& found) {
    found = false;
    if (selected < 0 || selected >= r.first_unit_id || !known[selected].alive) return me.p;
    if (selected == perchTarget && tick-perchAt < 25+(id%5)*3 && (!usePerch || !blocked(perch))) {
        found = usePerch;
        return perch;
    }
    perchAt = tick;
    perchTarget = selected;
    usePerch = false;

    const Box& b = known[selected].box;
    const i64 reach = range+r.extra_range;
    if (b.distance2(me.p) > (reach+5000)*(reach+5000)) return me.p;
    const Point center = b.center();
    const i64 distance = dist(center,me.p);
    const int baseAngle = bearing(me.p-center);
    double best = -1e20;
    const auto test = [&](Point p) {
        if (blocked(p) || !near(p,b.nearest(p),reach-55) || !near(p,me.p,9300)) return;
        const Point hit = buildImpact(selected,p);
        if (trace(p,hit,true).id != selected && trace(p,center,true).id != selected) return;
        const double comfort = std::min<double>(standoff,isqrt(b.distance2(p)))/600.0;
        const double danger = caution*fireExposure(p);
        const double travel = length(p-me.p)/480.0;
        const double score = comfort-danger-travel;
        if (score > best) {
            best = score;
            usePerch = true;
            perch = p;
        }
    };
    test(me.p);
    const i64 edge = distance-isqrt(b.distance2(me.p));
    const i64 desired = std::min<i64>(standoff,reach-140)+edge;
    for (int angleOffset : {0,-16,16,-32,32,-49,49,-69,69}) {
        test(clamp(center+direction(baseAngle+angleOffset,desired)));
        if (std::abs(angleOffset) <= 32)
            test(clamp(center+direction(baseAngle+angleOffset,desired-1300)));
    }
    found = usePerch;
    return perch;
}

Point Bot::groundOrder() {
    bool staged;
    const Point waypointGoal = stage(staged);
    if (staged) {
        if (near(me.p,waypointGoal,140)) return me.p;
        return path(waypointGoal,false,attack && siegeDamage > 0);
    }

    const UnitSeen* foe = getFoe(!interceptEscort,!attack);
    lastFoe = foe ? foe->id : -1;
    if (!attack && hold) return near(me.p,home,160) ? me.p : path(home);

    if (interceptEscort || mode == "escort") {
        const UnitSeen* ally = nullptr;
        double best = -1e20;
        for (const auto& u : units) {
            if (u.enemy || u.type == U_JET || u.id == id) continue;
            if (followType >= 0 && u.type != followType) continue;
            if (followModule >= 0 && u.module != followModule) continue;
            if (followType < 0 && followModule < 0 && u.type != U_MECH && u.type != U_TANK &&
                u.module != B_AT && u.module != B_AUTOCANNON) continue;
            if (!attack && !near(home,u.body.p,leash+1400)) continue;
            const double score = -length(u.body.p-me.p)/1400.0
                -(attack ? length(u.body.p-core().center())/5000.0 : 0.0)+noise(id,u.id)*0.55;
            if (score > best) { best = score; ally = &u; }
        }
        if (ally) {
            const Point toward = attack ? core().center()-ally->body.p :
                (foe ? foe->body.p-ally->body.p : Point{-5000,0});
            const int offset = setting("offset",-1500,-12000,10000);
            const Point lateral{-toward.y,toward.x};
            const Point dest = clamp(ally->body.p+sized(toward,offset)+
                sized(lateral,dispersion*cell*(noise(id,41)-0.5)));
            return near(me.p,dest,530) ? me.p : path(dest);
        }
    }

    if (!attack) {
        if (!foe || leash <= 0 || !near(foe->body.p,home,leash+standoff)) {
            const Alert* report = nullptr;
            double best = -1e20;
            if (listen && leash > 0) {
                for (const Alert& contact : alerts) {
                    const Point p = clamp(contact.p+contact.v*std::min(tick-contact.tick,60));
                    if (!near(home,p,leash+standoff) || near(me.p,p,vision-900)) continue;
                    const double score = 1.1*std::min(contact.count,12)-length(me.p-p)/1200-(tick-contact.tick)/14.0;
                    if (score > best) { best = score; report = &contact; }
                }
            }
            if (report) {
                const Point p = clamp(report->p+report->v*std::min(tick-report->tick,60));
                Point rendezvous = p+sized(home-p,std::max(1600,standoff-420));
                if (!near(home,rendezvous,leash)) rendezvous = home+sized(rendezvous-home,leash);
                return near(me.p,rendezvous,350) ? me.p : path(rendezvous);
            }
            return near(me.p,home,155) ? me.p : path(home);
        }
        const Point target = prediction(*foe,foe->type == U_JET ? 12 : 4);
        const i64 gap = dist(target,me.p);
        const bool groundLOS = foe->type == U_JET || mount == B_MISSILE ||
            trace(me.p,target,type == U_MECH,type == U_MECH).id == -1;
        if (gap <= unitStandoff && groundLOS) return me.p;
        if (foe->type == U_JET && gap <= standoff+650) return me.p;
        Point dest = target+sized(me.p-target,std::max(0,standoff-520));
        if (!groundLOS && gap <= standoff) dest = target+sized(home-target,std::max(0,standoff/3));
        if (!near(dest,home,leash)) dest = home+sized(dest-home,leash);
        return near(dest,me.p,260) ? me.p : path(dest);
    }

    Point dest = hasGoal ? goal : core().center();
    if (dispersion && !hasGoal) {
        const i64 delta = static_cast<i64>((noise(id,99)-0.5)*2*dispersion*cell);
        dest.y = core().center().y+delta;
    }
    if (mode == "sapper") return path(dest,false,siegeDamage > 0);
    if (hasGoal && near(me.p,goal,420) && hold) return me.p;

    // Plan the route first so the fire control knows which structure bars it.
    if (!hasGoal) {
        for (const int j : focus) {
            if (known[j].alive && j != 0 && (hardAim || near(me.p,known[j].box.center(),9000))) {
                dest = known[j].box.center();
                break;
            }
        }
    }
    Point drive = path(dest,false,siegeDamage > 0);
    if (hasGoal && !hold && near(me.p,goal,420)) drive = path(core().center(),false,siegeDamage > 0);

    if (type == U_MECH) {
        const Shot shot = hammerShot(me,1);
        if (shot.id == 0 || (shot.id >= 0 && shot.id < r.first_unit_id && (shot.id == blocker || focusRank(shot.id) >= 0)))
            return me.p;
        if (foe && !near(me.p,core().center(),4200) && near(me.p,foe->body.p,1700) &&
            trace(me.p,foe->body.p,true,true).id == -1 && blocker < 0 && mode != "breach")
            return near(me.p,foe->body.p,1250) ? me.p : path(prediction(*foe,4),false);
        return drive;
    }

    if (press || (hasGoal && !near(me.p,goal,1000))) return drive;
    const int minContact = mode == "breach" ? standoff-1300 : standoff;
    const Shot shot = gunShot(me,1,attack,true);
    if (caution > 0 && siegeDamage > 0 && mount != B_INTERCEPTOR) {
        int selected = shot.id >= 0 && shot.id < r.first_unit_id ? shot.id : blocker;
        if (selected < 0 && known[0].last == tick) selected = 0;
        if (selected < 0) {
            for (const int j : focus)
                if (known[j].alive && known[j].last == tick) { selected = j; break; }
        }
        bool found;
        const Point pos = firingPerch(selected,found);
        if (found) return near(me.p,pos,320) ? me.p : path(pos);
    }
    if (shot.id >= 0 && shot.id < r.first_unit_id && known[shot.id].box.distance2(me.p) <= static_cast<i64>(minContact)*minContact)
        return me.p;
    if (shot.id >= r.first_unit_id && foe && mode != "breach" && near(me.p,foe->body.p,unitStandoff)) return me.p;
    if (foe && siegeDamage <= 0 && !interceptEscort) {
        if (near(me.p,foe->body.p,minContact)) return me.p;
        if (foe->type != U_JET) return path(foe->body.p);
    }
    return drive;
}

Point Bot::scatterFromAir(Point dest) const {
    if (!scatter || hold || tick < startTick || waypoint < waypoints.size()) return dest;
    const UnitSeen* plane = nullptr;
    for (const auto& u : units)
        if (u.enemy && u.bomb && near(u.body.p,me.p,7300) && dot(u.body.v,me.p-u.body.p)>0 &&
            (!plane || sq(u.body.p-me.p) < sq(plane->body.p-me.p))) plane = &u;
    if (!plane) return dest;
    Point awayFromAllies;
    int contacts = 0;
    for (const auto& u : units) {
        if (u.enemy || u.type == U_JET || !near(u.body.p,me.p,1450)) continue;
        ++contacts;
        awayFromAllies = awayFromAllies + sized(me.p-u.body.p,1000);
    }
    if (!contacts) return dest;
    Point heading = dest-me.p;
    if (sq(heading) < 300*300) heading = attack ? core().center()-me.p : me.p-plane->body.p;
    Point side{-heading.y,heading.x};
    if (dot(side,awayFromAllies) < 0 || (dot(side,awayFromAllies) == 0 && id%2)) side = side*(-1);
    const Point shifted = clamp(me.p+sized(side,scatter)+sized(heading,std::min(550,scatter/3)));
    return groundClear(me.p,shifted,15) ? shifted : dest;
}

void Bot::ground(sj::Value& a) {
    if (!near(me.p,progressAt,280) || !lastWantedMove) {
        progressAt = me.p;
        progressTick = tick;
    }
    Point dest = scatterFromAir(groundOrder());
    // Try to step clear of the edge of a predicted bomb impact.
    for (const auto& p : rounds) {
        if (!p.enemy || p.locked || p.kind != P_COUNT || p.impact < tick ||
            !near(p.body.p,me.p,r.u[U_JET].bomb.splash+350)) continue;
        const i64 distance = dist(p.body.p,me.p);
        const i64 blast = r.u[U_JET].bomb.splash;
        if (distance < blast-std::max(0,p.impact-tick-2)*speed || distance > blast+260) continue;
        const Point escape = clamp(me.p+sized(me.p-p.body.p,1800));
        if (groundClear(me.p,escape,0)) dest = escape;
    }
    const bool moving = !near(dest,me.p,95);
    lastWantedMove = moving;
    if (moving) move(a,dest);
    else stop(a);

    if (mount == B_INTERCEPTOR) { intercept(a); return; }
    if (!turnDeg && cd > r.decision_ticks) return;
    const int delay = std::clamp(cd,1,r.decision_ticks);
    Body from = me;
    for (int i = 0; i < delay; ++i) from = groundStep(from,dest,moving);

    const Shot shot = type == U_MECH ? hammerShot(from,delay) : gunShot(from,delay,true);
    if (shot.id < 0) {
        if (turnDeg != 0) {
            const UnitSeen* foe = getFoe(true,false);
            if (foe) a.set("aimAt",pair_json(aimVector(from.p,foe->body.p,120)));
            else if (angle != initialAngle) a.set("aimAt",pair_json(aimVector(from.p,from.p+direction(initialAngle,4200),120)));
        }
        return;
    }
    if (type == U_MECH) {
        a.set("fire",sj::Value::boolean(true));
        a.set("target",sj::Value::integer(shot.id));
    } else gun(a,shot,cd <= r.decision_ticks);
    lastShot = shot.id;
    lastShotAt = tick;
}

double Bot::blastValue(Point impact, int delay, bool bomb, bool accountLaunched) const {
    const auto& jr = r.u[U_JET];
    const int reach = bomb ? jr.bomb.splash : jr.splash;
    double score = 0;
    for (const auto& u : units) {
        if (!u.enemy || u.type == U_JET) continue;
        const Point target = prediction(u,delay);
        if (!near(target,impact,reach-70)) continue;
        int left = u.hp;
        if (bomb && accountLaunched) {
            for (const auto& p : rounds) {
                if (p.enemy || p.locked || p.kind != P_COUNT || p.impact < tick) continue;
                if (near(prediction(u,p.impact-tick+1),p.body.p,reach-140)) left -= jr.bomb.damage[u.type];
            }
        }
        const int harm = bomb ? jr.bomb.damage[u.type] : jr.damage[u.type];
        double value = 0.9+0.07*threat(u);
        if (u.type == U_CAR) value *= 0.75;
        if (u.type == U_TRUCK) value *= 1.14;
        if (strike == "armor") value *= 1.4;
        score += value*(std::min(harm,std::max(left,0))+(left > 0 && left <= harm ? harm*0.24 : 0));
    }
    if (!attack) return score;
    for (const int j : visibleBuildings) {
        const auto& b = known[j];
        const i64 d2 = b.box.distance2(impact);
        if (d2 > static_cast<i64>(reach-30)*(reach-30)) continue;
        int left = b.hp;
        const int harm = b.type == B_CORE ? (bomb ? jr.bomb.damage_core : jr.damage_core) :
            (bomb ? (b.type == B_WALL ? jr.bomb.damage_wall : jr.bomb.damage_building) : jr.damage_building);
        if (bomb && accountLaunched) {
            for (const auto& p : rounds)
                if (!p.enemy && !p.locked && p.kind == P_COUNT && b.box.distance2(p.body.p) < static_cast<i64>(reach-60)*(reach-60))
                    left -= harm;
        }
        static constexpr double worth[B_COUNT] = {0.38,1.3,1.2,1.9,0,1.65,1.55,1.5,1.85};
        double value = worth[b.type];
        if (b.type == B_CORE) value += corePriority*0.38+(strike == "core" ? 4.7 : 0);
        if ((b.type == B_AA || b.type == B_MISSILE || b.type == B_AUTOCANNON) && strike == "air_defense") value *= 1.55;
        if (b.type != B_CORE && b.type != B_WALL && strike == "guns") value *= 1.14;
        const int f = focusRank(j);
        if (f >= 0) value *= (hardAim ? 4 : 2.3)/(1+0.25*f);
        score += value*(std::min(harm,std::max(left,0))+(left > 0 && left <= harm ? harm*0.25 : 0));
    }
    return score;
}

Point Bot::airObjective() {
    bool staged;
    const Point nav = stage(staged);
    if (staged) {
        if (tick >= startTick && (waypoint < waypoints.size() || !near(me.p,nav,2100))) return nav;
        const int phase = (tick/10+id*59)%360;
        return nav+direction(phase,2600);
    }
    if (egress) {
        if (tick-egressTick <= 39 && !near(me.p,away,1900)) return away;
        egress = false;
    }

    Point chosen = hasGoal ? goal : (attack ? core().center() : home);
    if (attack && hasAimHome && !hasGoal) chosen = aimHome;
    bool active = attack;
    double best = -1e20;
    if (attack) {
        for (const int j : visibleBuildings) {
            const auto& b = known[j];
            if (b.type == B_WALL && focusRank(j) < 0) continue;
            Point point = b.box.center();
            const int f = focusRank(j);
            double merit = blastValue(point,r.u[U_JET].bomb.fall_ticks,armedBomb,false);
            if (b.type == B_CORE && (strike == "core" || b.hp < 600)) merit += armedBomb ? 360 : 190;
            merit -= length(point-me.p)/(armedBomb ? 105 : 210);
            if (hasGoal) merit -= length(point-goal)/(armedBomb ? 55 : 95);
            if (f >= 0) merit += (hardAim ? 660 : 240)/(1+0.25*f);
            if (hasAimHome) merit -= length(point-aimHome)/160;
            merit += noise(id,j)*(armedBomb ? 40 : 18);
            if (merit > best) { best = merit; chosen = point; }
        }
    }

    for (const auto& u : units) {
        if (!u.enemy || u.type == U_JET) continue;
        if (!attack && !near(u.body.p,home,leash)) continue;
        const int arrival = static_cast<int>(std::clamp<i64>(dist(u.body.p,me.p)/180,0,38));
        const Point point = prediction(u,arrival+(armedBomb ? r.u[U_JET].bomb.fall_ticks : 5));
        double merit = blastValue(prediction(u,armedBomb ? 12 : 7),armedBomb ? 12 : 7,armedBomb,false);
        merit -= length(point-me.p)/(armedBomb ? 105 : 210);
        if (!attack) merit -= length(point-core().center())/(armedBomb ? 120 : 180);
        if (attack && strike == "core") merit -= 220;
        if (hasGoal) merit -= length(point-goal)/125;
        merit += noise(id,u.id)*(armedBomb ? 32 : 14);
        if (merit > best) { best = merit; chosen = point; active = true; }
    }

    if (!active && listen) {
        for (const Alert& alert : alerts) {
            const Point dst = clamp(alert.p+alert.v*std::min(70,tick-alert.tick+18),r.air_margin);
            if (!near(home,dst,leash+3500)) continue;
            if (near(me.p,dst,3200)) continue;
            const double merit = 2.5*std::min(15,alert.count)-length(me.p-dst)/2200-(tick-alert.tick)/10.0;
            if (merit > best) { best = merit; chosen = dst; active = true; }
        }
    }
    if (!active) {
        if (!patrol.empty()) {
            while (patrolIndex < patrol.size() && near(me.p,patrol[patrolIndex],1500)) ++patrolIndex;
            if (patrolIndex == patrol.size()) patrolIndex = 0;
            return patrol[patrolIndex];
        }
        const i64 ring = r.map.id == "summits" ? 2850 : 3500;
        const int phase = (tick/10+id*73)%360;
        return (hasGoal ? goal : home)+direction(phase,ring);
    }

    if (dispersion && attack && !hasGoal)
        chosen.y += static_cast<i64>(dispersion*cell*(noise(id,41)-0.5)*1.25);
    const bool released = tick-rocketAt <= 25 && cd > 12;
    const i64 turnDistance = armedBomb ? 480 : (released ? passDistance : std::min(passDistance,1600));
    if (near(me.p,chosen,turnDistance)) {
        egress = true;
        egressTick = tick;
        const int heading = bearing(me.v);
        int awayHeading = heading;
        if (!armedBomb && passDistance > 3000) {
            const int left = heading-75, right = heading+75;
            const Point from = me.p-chosen;
            const double a = dot(from,direction(left,1000));
            const double b = dot(from,direction(right,1000));
            awayHeading = a > b || (a == b && id%2) ? left : right;
        }
        away = clamp(me.p+direction(awayHeading,breakDistance),r.air_margin);
        if (!near(me.p,away,2200)) return away;
        away = clamp(me.p+direction(heading+(id%2 ? 85 : -85),breakDistance),r.air_margin);
        return away;
    }
    return chosen;
}

Course Bot::flightCourse(Point dest) {
    Point guide = path(dest,true);
    if (near(me.p,guide,260)) guide = me.p+sized(me.v,3200);
    guide = clamp(guide,r.air_margin);
    const int desired = bearing(guide-me.p);
    const int facing = bearing(me.v);
    nearbyPeaks.clear();
    for (const Box& q : peaks)
        if (q.distance2(me.p) <= 7100*7100) nearbyPeaks.push_back(q);

    std::array<const Round*,8> hazards{};
    int nHazards = 0;
    for (const auto& p : rounds) {
        if (!p.enemy || (p.kind != P_AA && p.kind != P_AUTOCANNON && p.kind != P_MG)) continue;
        if (!near(me.p,p.body.p,8300)) continue;
        const Point delta = me.p-p.body.p, movement = p.body.v-me.v;
        const i64 v2 = sq(movement);
        if (v2 == 0 || dot(delta,movement) <= 0) continue;
        const double time = static_cast<double>(dot(delta,movement))/v2;
        if (time > 7 || !near(delta,scale(movement,time),1150)) continue;
        hazards[nHazards++] = &p;
        if (nHazards == static_cast<int>(hazards.size())) break;
    }
    const int breakTurn = std::abs(angle_diff(facing,desired));
    const int minSpeed = r.u[U_JET].min_speed;
    int throttle = cruise;
    if (combatCruise != cruise) {
        const Point combat = attack ? core().center() : home;
        if (near(me.p,combat,9800) || (egress && !near(me.p,dest,2500)))
            throttle = combatCruise;
    }
    const int cap = (nearbyPeaks.empty() || (breakTurn < 14 && airClear(me.p,guide,1450))) ?
        throttle : std::min(throttle,breakTurn > 29 ? minSpeed : 176);
    const Course direct{guide,breakTurn > 51 ? minSpeed : cap};
    if (nearbyPeaks.empty() && nHazards == 0) return direct;

    const int horizon = nearbyPeaks.empty() ? 9 : 23;
    const Point desiredVector = sized(guide-me.p,1000);
    const i64 startingDistance = dist(me.p,guide);
    const auto evaluate = [&](Course course, double deviation) {
        Body p = me;
        int close = 3000;
        double hits = 0.0;
        for (int step = 1; step <= horizon; ++step) {
            p = airStep(p,course,false);
            for (const Box& q : nearbyPeaks) {
                const i64 d2 = q.distance2(p.p);
                if (d2 < radius*radius) return -100000.0+step*2600-deviation;
                if (d2 < static_cast<i64>(close)*close) close = isqrt(d2);
            }
            if (step <= 8) {
                for (int j = 0; j < nHazards; ++j) {
                    const Round& hazard = *hazards[j];
                    const Point first = hazard.body.p+hazard.body.v*(step-1);
                    const Point delta = p.p-first;
                    const double time = std::clamp(static_cast<double>(dot(delta,hazard.body.v))/std::max<i64>(1,sq(hazard.body.v)),0.0,1.0);
                    if (near(delta,scale(hazard.body.v,time),radius+r.proj_radius)) hits += 1.0/(0.7+step*0.2);
                }
            }
        }
        const i64 d = dist(p.p,guide);
        const double advance = std::min<i64>(3300,startingDistance-d);
        return advance+dot(p.v,desiredVector)*0.004+(std::min(close,1050)-1050)*2.1
            -deviation*3.3-hits*1380;
    };

    double bestValue = evaluate(direct,0);
    Course best = direct;
    if (bestValue > 250 && nHazards == 0) return best;
    static constexpr int offsets[] = {0,18,-18,35,-35,57,-57,80,-80,112,-112,148,-148,180};
    for (const int offset : offsets) {
        const Point p = clamp(me.p+direction(desired+offset,10500),r.air_margin);
        const Course candidate{p,minSpeed};
        const double score = evaluate(candidate,std::abs(offset));
        if (score > bestValue) { bestValue = score; best = candidate; }
    }
    return best;
}

Shot Bot::rocketShot(Course course, bool drop) const {
    Shot best;
    if (cd > r.decision_ticks) return best;
    const auto& jr = r.u[U_JET];
    const int splash = jr.splash;
    Body from = me;
    for (int step = 1; step <= r.decision_ticks; ++step) {
        from = airStep(from,course,drop);
        if (step < cd) continue;
        const auto tryPoint = [&](Point impact, int j, bool unit) {
            const Point aim = aimVector(from.p,impact,20);
            const Point delta = aim-from.p;
            if (!in_fire_cone(from.v.x,from.v.y,delta.x,delta.y,jr.fire_cone_deg)) return;
            if (!unit && known[j].box.distance2(aim) > static_cast<i64>(splash)*splash) return;
            if (unit && !near(aim,impact,splash+80)) return;
            const int eta = step+std::max<i64>(0,(dist(from.p,aim)+shotSpeed-1)/shotSpeed-1);
            double score = blastValue(aim,eta,false,false);
            if (score <= 0 || score < rocketMin) return;
            score += noise(id,j)*3.2;
            if (score > best.merit) best = {aim,score,j,false};
        };
        for (const auto& u : units) {
            if (!u.enemy || u.type == U_JET || !near(from.p,u.body.p,range+splash+950)) continue;
            tryPoint(lead(u,from.p,step,shotSpeed),u.id,true);
        }
        if (attack) {
            for (const int j : visibleBuildings) {
                if (known[j].box.distance2(from.p) > static_cast<i64>(range+splash)*(range+splash)) continue;
                const Point nearest = known[j].box.nearest(from.p);
                const Point center = known[j].box.center();
                tryPoint(nearest+sized(center-nearest,350),j,false);
                if (near(from.p,center,range+700)) tryPoint(center,j,false);
            }
        }
        if (best.id >= 0) break;
    }
    return best;
}

void Bot::air(sj::Value& a, const sj::Value& self) {
    const Point dest = airObjective();
    const Course course = flightCourse(dest);
    move(a,course.move);
    if (course.throttle != num(self,"throttle",r.u[U_JET].min_speed))
        a.set("throttle",sj::Value::integer(course.throttle));

    bool drop = false;
    if (armedBomb && bombEnabled && tick >= startTick) {
        const int delay = r.u[U_JET].bomb.fall_ticks;
        const double now = blastValue(me.p,delay+1,true,true);
        if (now >= bombMin && now > 0) {
            Body next = me;
            for (int i = 0; i < r.decision_ticks; ++i) next = airStep(next,course,false);
            const double later = blastValue(next.p,delay+r.decision_ticks+1,true,true);
            drop = now*1.23 >= later || hp <= 60;
            if (drop) a.set("dropBomb",sj::Value::boolean(true));
        }
    }
    const Shot shot = rocketShot(course,drop);
    if (shot.id >= 0) {
        rocketAt = tick;
        gun(a,shot,true);
    }
}

sj::Value Bot::act(const sj::Value& obs) {
    const auto& self = field(obs,"self");
    tick = num(obs,"tick");
    hp = num(self,"hp");
    cd = num(self,"cooldown");
    angle = num(self,"aim",initialAngle);
    buildLeft = num(self,"buildLeft");
    if (fixed) {
        me = {pos(self,"cx","cy"),{}};
    } else {
        me = {pos(self),pos(self,"vx","vy")};
        speed = num(self,"speedLimit",r.u[type].speed);
        const auto& old = field(self,"move");
        hasMove = old.is_array() && old.a.size() == 2;
        if (hasMove) currentMove = {old.a[0].i,old.a[1].i};
        armedBomb = type == U_JET && flag(self,"bomb");
    }
    readObs(obs);
    auto a = sj::Value::object();
    writeAlert(a);
    if (!fixed) {
        if (type == U_JET) air(a,self);
        else ground(a);
        return a;
    }
    if (mount == B_INTERCEPTOR) {
        intercept(a);
        return a;
    }
    const Shot shot = gunShot(me,std::clamp(cd,1,r.decision_ticks),false);
    if (shot.id >= 0) {
        gun(a,shot,cd <= r.decision_ticks && buildLeft <= r.decision_ticks);
        lastShot = shot.id;
        lastShotAt = tick;
    } else if (turnDeg > 0) {
        const UnitSeen* foe = getFoe(true,false);
        if (foe) a.set("aimAt",pair_json(aimVector(me.p,foe->body.p,55)));
        else if (hasAimHome || angle != initialAngle)
            a.set("aimAt",pair_json(aimVector(me.p,hasAimHome ? aimHome : me.p+direction(initialAngle,4200),70)));
    }
    return a;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2 || std::string(argv[1]) != "--unit") return 0;
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::string line;
    if (!std::getline(std::cin,line)) return 0;
    try {
        const auto init = sj::Parser(line).parse();
        Bot bot(init);
        std::cout << "{\"t\":\"ready\"}\n" << std::flush;
        while (std::getline(std::cin,line)) {
            const auto message = sj::Parser(line).parse();
            const auto t = message.get_string("t","");
            if (t == "end") break;
            if (t != "obs") continue;
            auto reply = sj::Value::object();
            reply.set("t",sj::Value::str("act"));
            reply.set("turn",field(message,"turn"));
            try {
                reply.set("act",bot.act(field(message,"obs")));
            } catch (const std::exception& e) {
                std::cerr << "decision: " << e.what() << '\n';
                reply.set("act",sj::Value::object());
            }
            std::cout << sj::dump(reply) << '\n' << std::flush;
        }
    } catch (const std::exception& e) {
        std::cerr << "protocol: " << e.what() << '\n';
    }
    return 0;
}
