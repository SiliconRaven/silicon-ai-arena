// AI Element Arena player header. Your bot.cpp includes this file and defines
//
//     elem::Value decide(const player::Game& g);
//
// main() is defined here: it speaks the aae-step-1 protocol on stdin/stdout, loads every observation into
// g.e (the same Engine the referee runs) and calls decide() once per decision. stdout belongs to the protocol;
// write debug output to stderr. If decide() throws, that decision is sent as "do nothing".
//
// Simulating ahead: copy the engine and play turns on the copy, e.g.
//
//     elem::Engine sim = g.e;                                  // a copy; g.e itself is const
//     std::vector<elem::Value> acts(sim.players.size(), elem::Value::make_object());
//     acts[g.me] = player::fireball(10, 10);
//     sim.turn(acts);                                          // one decision = decision_ticks ticks
//
// The copy follows exactly the referee's rules, given the actions you assume for everyone.
#pragma once

#include <cstdint>
#include <exception>
#include <iostream>
#include <string>
#include <type_traits>

#include "engine.hpp"

namespace player {

// Reads always see the previous decision. Only the last successful set is sent.
class TeamBoard {
    std::vector<int> words_;
    int slot_ = 0, bits_ = 0, max_ = 0;
    mutable int pending_ = -1;

public:
    TeamBoard() = default;
    TeamBoard(const elem::Engine& e, int seat) {
        slot_ = seat % e.R.team_size;
        max_ = e.R.board_max();
        if (!max_) return;
        bits_ = e.R.board_bits;
        auto start = e.team_board.begin() + (seat - slot_);
        words_.assign(start, start + e.R.team_size);
    }
    int get(int slot) const {
        return static_cast<size_t>(slot) < words_.size() ? words_[static_cast<size_t>(slot)] : 0;
    }
    int my_slot() const { return slot_; }
    int mine() const { return get(slot_); }
    int bits() const { return bits_; }
    int max_value() const { return max_; }
    template<class T>
    bool set(T value) const {
        if constexpr (std::is_integral_v<T> && !std::is_same_v<T, bool>) {
            if (max_ && static_cast<uintmax_t>(value) <= static_cast<uintmax_t>(max_)) {
                pending_ = static_cast<int>(value);
                return true;
            }
        }
        return false;
    }
    void attach(elem::Value& action) const {
        if (pending_ >= 0) ej::set(action, "signal", ej::num(pending_));
    }
};

struct Game {
    elem::Rules rules;  // this match's rules, map included, read from the init message (game/rules.json is what
                        // counts; the defaults written in elem::Rules are only a mirror of it)
    elem::Engine e;     // full combat state and your own team's board
    int me = 0;         // your seat
    int team = 0;       // your team
    int turn = 0;       // decision number, from 0
    uint64_t seed = 0;  // the match seed
    TeamBoard board;

    const elem::Player& self() const { return e.players[static_cast<size_t>(me)]; }
};

inline elem::Value idle() { return elem::Value::make_object(); }

// dir: 0 N (y - 1), 1 E (x + 1), 2 S (y + 1), 3 W (x - 1)
inline elem::Value move(int dir) {
    elem::Value a = ej::obj();
    ej::set(a, "move", ej::str(elem::dir_name(dir)));
    return a;
}

inline elem::Value draw(int el) {
    elem::Value a = ej::obj();
    ej::set(a, "draw", ej::str(elem::el_name(el)));
    return a;
}

// Aimed casts: skill is elem::SK_FIREBALL, SK_WATERBALL, SK_STRIKE or SK_SPEAR (a spear needs a charge first).
inline elem::Value cast_at(int skill, int x, int y) {
    elem::Value a = ej::obj();
    ej::set(a, "cast", ej::str(elem::skill_name(skill)));
    ej::set(a, "x", ej::num(x));
    ej::set(a, "y", ej::num(y));
    return a;
}
inline elem::Value fireball(int x, int y) { return cast_at(elem::SK_FIREBALL, x, y); }
inline elem::Value waterball(int x, int y) { return cast_at(elem::SK_WATERBALL, x, y); }
inline elem::Value strike(int x, int y) { return cast_at(elem::SK_STRIKE, x, y); }
inline elem::Value spear(int x, int y) { return cast_at(elem::SK_SPEAR, x, y); }

// Directed casts: skill is elem::SK_FLAME, SK_JET, SK_SHIELD or SK_STEER, dir 0 N, 1 E, 2 S, 3 W.
inline elem::Value cast_dir(int skill, int dir) {
    elem::Value a = ej::obj();
    ej::set(a, "cast", ej::str(elem::skill_name(skill)));
    ej::set(a, "dir", ej::str(elem::dir_name(dir)));
    return a;
}
inline elem::Value flame(int dir, int move_dir = -1) {
    elem::Value a = cast_dir(elem::SK_FLAME, dir);
    if (move_dir >= 0) ej::set(a, "move", ej::str(elem::dir_name(move_dir)));
    return a;
}
inline elem::Value jet(int dir) { return cast_dir(elem::SK_JET, dir); }
inline elem::Value shield(int dir) { return cast_dir(elem::SK_SHIELD, dir); }
// Steer your own tornado: it walks towards dir from now on until blocked, and lives steer_refill ticks longer (at
// most tornado_ticks from now). Needs a tornado of yours on the map.
inline elem::Value steer(int dir) { return cast_dir(elem::SK_STEER, dir); }

// Freeze (x, y) spending `power` ice energy (1 .. your ice energy).
inline elem::Value freeze(int x, int y, int power) {
    elem::Value a = cast_at(elem::SK_FREEZE, x, y);
    ej::set(a, "power", ej::num(power));
    return a;
}

// Gust around you spending `power` wind energy (1 .. wind.gust.max_power and your wind energy). It pushes players
// and tornadoes away from you, dries everyone in it (you too) and shortens the life of enemy tornadoes.
inline elem::Value gust(int power) {
    elem::Value a = ej::obj();
    ej::set(a, "cast", ej::str(elem::skill_name(elem::SK_GUST)));
    ej::set(a, "power", ej::num(power));
    return a;
}

// Raise a tornado at (x, y), a cell one can walk on (not a pit); it replaces your previous one.
inline elem::Value tornado(int x, int y) { return cast_at(elem::SK_TORNADO, x, y); }

// A rain cloud over (x, y); it replaces your previous one.
inline elem::Value rain(int x, int y) { return cast_at(elem::SK_RAIN, x, y); }

// Chain lightning at the enemy in seat `target_seat`.
inline elem::Value chain(int target_seat) {
    elem::Value a = ej::obj();
    ej::set(a, "cast", ej::str(elem::skill_name(elem::SK_CHAIN)));
    ej::set(a, "target", ej::num(target_seat));
    return a;
}

// Start (or keep) charging a spear; throw it later with spear(x, y).
inline elem::Value charge() {
    elem::Value a = ej::obj();
    ej::set(a, "charge", ej::str("spear"));
    return a;
}

}  // namespace player

elem::Value decide(const player::Game& g);

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    player::Game g;
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty() || line == "\r") continue;
        elem::Value msg;
        try {
            msg = ej::parse(line);
        } catch (const std::exception& ex) {
            std::cerr << "player: bad line: " << ex.what() << '\n';
            continue;
        }
        const std::string t = msg.get_string("t");
        if (t == "init") {
            if (const elem::Value* rv = msg.find("rules")) g.rules = elem::Rules::from_json(*rv);
            g.seed = static_cast<uint64_t>(msg.get_int("seed", 0));
            g.me = static_cast<int>(msg.get_int("seat", 0));
            elem::Value r = ej::obj();
            ej::set(r, "t", ej::str("ready"));
            ej::set(r, "proto", ej::str("aae-step-1"));
            std::cout << ej::dump(r) << '\n' << std::flush;
        } else if (t == "obs") {
            const int64_t turn = msg.get_int("turn", 0);
            elem::Value act = player::idle();
            if (const elem::Value* obs = msg.find("obs")) {
                try {
                    g.e.R = g.rules;
                    g.e.load_observation(*obs, g.seed);
                    g.me = static_cast<int>(obs->get_int("you", g.me));
                    g.team = static_cast<int>(obs->get_int("team", 0));
                    g.turn = static_cast<int>(turn);
                    g.board = player::TeamBoard(g.e, g.me);
                    if (g.self().alive) {
                        act = decide(g);
                        g.board.attach(act);
                    }
                } catch (const std::exception& ex) {
                    std::cerr << "player: decide failed: " << ex.what() << '\n';
                    act = player::idle();
                } catch (...) {
                    std::cerr << "player: decide failed\n";
                    act = player::idle();
                }
            }
            elem::Value r = ej::obj();
            ej::set(r, "t", ej::str("act"));
            ej::set(r, "proto", ej::str("aae-step-1"));
            ej::set(r, "turn", ej::num(turn));
            ej::set(r, "act", act);
            std::cout << ej::dump(r) << '\n' << std::flush;
        } else if (t == "end") {
            break;
        }
    }
    return 0;
}
