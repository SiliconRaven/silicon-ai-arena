// AI Siege referee for aae-step-1: reads init/step/end lines from the aae runner, answers one JSON line each.
#include <iostream>
#include <string>
#include <vector>

#include "engine.hpp"

using namespace siege;

static sj::Value obs_by_seat(const Engine& eng) {
    sj::Value m = sj::Value::object();
    for (int s = 0; s < eng.R.seat_count; ++s) m.set(std::to_string(s), eng.observation(s));
    return m;
}

static sj::Value events_array(const Engine& eng) {
    sj::Value a = sj::Value::array();
    for (const sj::Value& e : eng.events) a.push(e);
    return a;
}

static void reply(const sj::Value& v) { std::cout << sj::dump(v) << '\n' << std::flush; }

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    Engine eng;
    bool ready = false;
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty() || line == "\r") continue;
        sj::Value req;
        try {
            req = sj::parse(line);
        } catch (const std::exception& ex) {
            std::cerr << "referee: bad request: " << ex.what() << '\n';
            return 2;
        }
        const std::string t = req.get_string("t", "");
        if (t == "init") {
            const sj::Value* rv = req.find("rules");
            if (!rv || !rv->is_object()) {
                std::cerr << "referee: init without rules\n";
                return 2;
            }
            try {
                Rules rules = Rules::from_json(*rv);
                eng.init(rules, static_cast<uint64_t>(req.get_int("seed", 0)));
            } catch (const std::exception& ex) {
                std::cerr << "referee: " << ex.what() << '\n';
                return 2;
            }
            ready = true;
            sj::Value r = sj::Value::object();
            r.set("done", sj::Value::boolean(false));
            r.set("obsBySeat", obs_by_seat(eng));
            r.set("defaultAction", sj::Value::object());
            r.set("frame", eng.frame(true));
            r.set("events", events_array(eng));
            reply(r);
        } else if (t == "step") {
            if (!ready) {
                std::cerr << "referee: step before init\n";
                return 2;
            }
            std::vector<sj::Value> actions(static_cast<size_t>(eng.R.seat_count), sj::Value::object());
            if (const sj::Value* av = req.find("actions")) {
                for (int s = 0; s < eng.R.seat_count; ++s) {
                    const sj::Value* a = av->find(std::to_string(s));
                    if (a && a->is_object()) actions[static_cast<size_t>(s)] = *a;
                }
            }
            const int action_tick = eng.tick;
            std::vector<sj::Value> eff = eng.turn(actions);
            sj::Value effm = sj::Value::object();
            for (int s = 0; s < eng.R.seat_count; ++s) effm.set(std::to_string(s), eff[static_cast<size_t>(s)]);
            sj::Value r = sj::Value::object();
            r.set("done", sj::Value::boolean(eng.finished));
            r.set("actionTick", sj::Value::integer(action_tick));
            r.set("effectiveActions", effm);
            r.set("frame", eng.frame(false));
            r.set("events", events_array(eng));
            if (eng.finished) r.set("result", eng.result());
            else r.set("obsBySeat", obs_by_seat(eng));
            reply(r);
        } else if (t == "end") {
            break;
        }
    }
    return 0;
}
