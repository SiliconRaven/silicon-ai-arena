// AI Element Arena referee for aae-step-1: reads init/step/end lines from the aae runner, answers one JSON line each.
#include <iostream>
#include <string>
#include <vector>

#include "engine.hpp"

using namespace elem;

static Value obs_by_seat(const Engine& eng) {
    Value m = ej::obj();
    for (int s = 0; s < eng.R.seat_count(); ++s) ej::set(m, std::to_string(s), eng.observation(s));
    return m;
}

static Value events_array(const Engine& eng) {
    Value a = ej::arr();
    for (const Value& e : eng.events) ej::push(a, e);
    return a;
}

static void reply(const Value& v) { std::cout << ej::dump(v) << '\n' << std::flush; }

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    Engine eng;
    bool ready = false;
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty() || line == "\r") continue;
        Value req;
        try {
            req = ej::parse(line);
        } catch (const std::exception& ex) {
            std::cerr << "referee: bad request: " << ex.what() << '\n';
            return 2;
        }
        const std::string t = req.get_string("t", "");
        if (t == "init") {
            const Value* rv = req.find("rules");
            if (!rv || !rv->is_object()) {
                std::cerr << "referee: init without rules\n";
                return 2;
            }
            try {
                eng.init(Rules::from_json(*rv), static_cast<uint64_t>(req.get_int("seed", 0)));
            } catch (const std::exception& ex) {
                std::cerr << "referee: " << ex.what() << '\n';
                return 2;
            }
            ready = true;
            Value r = ej::obj();
            ej::set(r, "done", ej::boolean(false));
            ej::set(r, "obsBySeat", obs_by_seat(eng));
            ej::set(r, "defaultAction", ej::obj());
            ej::set(r, "frame", eng.frame(true));
            ej::set(r, "events", events_array(eng));
            reply(r);
        } else if (t == "step") {
            if (!ready) {
                std::cerr << "referee: step before init\n";
                return 2;
            }
            std::vector<Value> actions(static_cast<size_t>(eng.R.seat_count()), ej::obj());
            if (const Value* av = req.find("actions")) {
                for (int s = 0; s < eng.R.seat_count(); ++s) {
                    const Value* a = av->find(std::to_string(s));
                    if (a && a->is_object()) actions[static_cast<size_t>(s)] = *a;
                }
            }
            const int action_tick = eng.tick;
            std::vector<Value> eff = eng.turn(actions);
            Value effm = ej::obj();
            for (int s = 0; s < eng.R.seat_count(); ++s) ej::set(effm, std::to_string(s), eff[static_cast<size_t>(s)]);
            Value r = ej::obj();
            ej::set(r, "done", ej::boolean(eng.finished));
            ej::set(r, "actionTick", ej::num(action_tick));
            ej::set(r, "effectiveActions", effm);
            ej::set(r, "frame", eng.frame(false));
            ej::set(r, "events", events_array(eng));
            if (eng.finished) ej::set(r, "result", eng.result());
            else ej::set(r, "obsBySeat", obs_by_seat(eng));
            reply(r);
        } else if (t == "end") {
            break;
        }
    }
    return 0;
}
