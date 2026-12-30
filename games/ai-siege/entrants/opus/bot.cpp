// AI Siege unit library: one process per unit or turret (`bot --unit`, protocol siege-unit-1).
// The behaviour lives in brain.hpp; this file only translates JSON observations and answers.
#include <iostream>
#include <string>

#include "brain.hpp"

namespace {
int proj_kind(const std::string& s) { return s == "bomb" ? K_BOMB : find_name(P_NAMES, P_COUNT, s); }

Obs read_obs(const sj::Value& v, bool turret, bool attack) {
    Obs o;
    o.tick = int(v.get_int("tick", 0));
    o.money = int(v.get_int("money", 0));
    const std::string mine = attack ? "attack" : "defense";
    if (const sj::Value* s = v.find("self")) {
        o.x = double(s->get_int(turret ? "cx" : "x", 0));
        o.y = double(s->get_int(turret ? "cy" : "y", 0));
        o.vx = double(s->get_int("vx", 0));
        o.vy = double(s->get_int("vy", 0));
        o.hp = int(s->get_int("hp", 1));
        o.cd = int(s->get_int("cooldown", 0));
        o.aim = int(s->get_int("aim", 0));
        o.left = int(s->get_int("buildLeft", 0));
        o.throttle = int(s->get_int("throttle", 150));
        o.limit = int(s->get_int("speedLimit", 0));
        const sj::Value* b = s->find("bomb");
        o.bomb = b && b->is_bool() && b->b;
    }
    if (const sj::Value* l = v.find("units"))
        for (const sj::Value& u : l->a) {
            OUnit q;
            q.id = int(u.get_int("id", 0));
            q.type = find_name(U_NAMES, U_COUNT, u.get_string("type", ""));
            if (q.type < 0) continue;
            q.enemy = u.get_string("side", "") != mine;
            q.x = double(u.get_int("x", 0));
            q.y = double(u.get_int("y", 0));
            q.vx = double(u.get_int("vx", 0));
            q.vy = double(u.get_int("vy", 0));
            q.hp = int(u.get_int("hp", 1));
            q.cd = int(u.get_int("cooldown", 0));
            const sj::Value* b = u.find("bomb");
            q.bomb = b && b->is_bool() && b->b;
            if (q.type == U_TRUCK) q.module = find_name(B_NAMES, B_COUNT, u.get_string("module", ""));
            o.units.push_back(q);
        }
    if (const sj::Value* l = v.find("buildings"))
        for (const sj::Value& b : l->a) {
            OBld q;
            q.id = int(b.get_int("id", 0));
            q.type = find_name(B_NAMES, B_COUNT, b.get_string("type", ""));
            if (q.type < 0) continue;
            q.x = int(b.get_int("x", 0));
            q.y = int(b.get_int("y", 0));
            q.size = int(b.get_int("size", 1));
            q.hp = int(b.get_int("hp", 1));
            q.left = int(b.get_int("buildLeft", 0));
            o.blds.push_back(q);
        }
    if (const sj::Value* l = v.find("projectiles"))
        for (const sj::Value& p : l->a) {
            OProj q;
            q.id = int(p.get_int("id", 0));
            q.kind = proj_kind(p.get_string("kind", ""));
            q.enemy = p.get_string("side", "") != mine;
            q.x = double(p.get_int("x", 0));
            q.y = double(p.get_int("y", 0));
            q.vx = double(p.get_int("vx", 0));
            q.vy = double(p.get_int("vy", 0));
            q.impact = int(p.get_int("impactTick", -1));
            q.target = int(p.get_int("target", -1));
            const sj::Value* b = p.find("locked");
            q.locked = b && b->is_bool() && b->b;
            o.projs.push_back(q);
        }
    if (const sj::Value* l = v.find("inbox"))
        for (const sj::Value& m : l->a) o.inbox.push_back({int(m.get_int("from", 0)), m.get_string("text", "")});
    if (const sj::Value* l = v.find("memory"))
        for (const sj::Value& m : l->a)
            o.mem.push_back({int(m.get_int("slot", 0)), int(m.get_int("from", 0)), int(m.get_int("tick", 0)), m.get_string("text", "")});
    return o;
}

sj::Value write_act(const Act& a) {
    sj::Value v = sj::Value::object();
    if (a.has_move) v.set("move", sj::ints({a.mx, a.my}));
    if (a.throttle >= 150 && a.throttle <= 250) v.set("throttle", sj::Value::integer(a.throttle));
    if (a.aim) v.set("aimAt", sj::ints({a.ax, a.ay}));
    if (a.layer >= 0) v.set("layer", sj::Value::str(a.layer == L_AIR ? "air" : "ground"));
    if (a.fire) v.set("fire", sj::Value::boolean(true));
    if (a.target >= 0) v.set("target", sj::Value::integer(a.target));
    if (a.intercept > 0) v.set("intercept", sj::Value::integer(a.intercept));
    if (a.drop) v.set("dropBomb", sj::Value::boolean(true));
    if (!a.say.empty()) v.set("say", sj::Value::str(a.say));
    if (a.slot >= 0) {
        sj::Value m = sj::Value::object();
        m.set("slot", sj::Value::integer(a.slot));
        m.set("text", sj::Value::str(a.mem));
        v.set("remember", m);
    }
    return v;
}
}  // namespace

#ifndef BRAIN_NO_MAIN
int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    bool unit = false;
    for (int i = 1; i < argc; ++i) unit = unit || std::string(argv[i]) == "--unit";
    if (!unit) {
        std::cerr << "usage: bot --unit\n";
        return 0;
    }
    Rules rules;
    Brain brain;
    bool ready = false;
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty() || line == "\r") continue;
        sj::Value msg;
        try {
            msg = sj::parse(line);
        } catch (...) {
            continue;
        }
        const std::string t = msg.get_string("t", "");
        if (t == "init") {
            try {
                rules = Rules::from_json(*msg.find("rules"));
                brain.init(&rules, *msg.find("self"));
                ready = true;
            } catch (const std::exception& ex) {
                std::cerr << "init: " << ex.what() << "\n";
            }
            std::cout << "{\"t\":\"ready\"}\n" << std::flush;
        } else if (t == "obs") {
            sj::Value act = sj::Value::object();
            try {
                const sj::Value* ob = msg.find("obs");
                if (ready && ob) act = write_act(brain.decide(read_obs(*ob, brain.turret, brain.attack)));
            } catch (const std::exception& ex) {
                std::cerr << "obs: " << ex.what() << "\n";
            }
            std::string out = "{\"t\":\"act\",\"turn\":" + std::to_string(msg.get_int("turn", 0)) + ",\"act\":";
            sj::write(out, act);
            out += "}\n";
            std::cout << out << std::flush;
        } else if (t == "end") {
            break;
        }
    }
    return 0;
}
#endif
