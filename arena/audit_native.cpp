// One offline driver for the three supervised engines. No supervisor or program launcher.
#include "engine.hpp"
#include <iostream>
#include <iterator>
using namespace AAE_ENGINE;

int main() {
    int index = -1;
    try {
        std::string text((std::istreambuf_iterator<char>(std::cin)), {});
        J request = J::parse(text);
        Engine game(request.at("submissions"), request.at("seed"), request.at("rules"));
        J frame = game.frame();
        frame["turn"] = 0;
        frame["events"] = arr();
        J result{{"header", game.header()}, {"frame", frame}, {"stateSha256", game.state_sha256()}};
        std::cout << result.dump() << '\n';
        std::vector<int> strikes(game.n);
        for (const auto& inputs : request.at("inputs").as_array()) {
            ++index;
            if (game.done || !inputs.is_array() || int(inputs.size()) != game.n)
                throw std::runtime_error("unexpected step or seat count");
            J orders = arr(), hashes = arr(), faults = arr();
            for (int i = 0; i < game.n; ++i) {
                orders.push_back(J::object{});
                hashes.push_back(nullptr);
            }
            auto alive = game.alive();
            for (int i : alive) {
#ifdef AAE_PYTHON_JSON
                auto line = python_dump(game.observation(i));
#else
                auto line = game.observation(i).dump();
#endif
                hashes.at(i) = sha256(line + "\n");
            }
            for (int i = 0; i < game.n; ++i) {
                const auto& input = inputs.at(i);
                if (hashes.at(i).is_null()) {
                    if (!input.is_null()) throw std::runtime_error("input after elimination");
                    continue;
                }
                const auto status = input.at("status").as_string();
                if (status == "ok" || status == "program_error") {
                    J reply{{"turn", game.turn + 1}, {"order", input.at("order")}};
                    if (status == "program_error") reply["error"] = true;
                    orders.at(i) = game.decode(i, reply.dump());
                    strikes[i] = 0;
                } else {
                    if (status != "timeout" && status != "bad_answer" && status != "exited")
                        throw std::runtime_error("invalid seat status");
                    if (++strikes[i] >= integer(game.rules, "max_strikes") || status == "exited")
                        faults.push_back(i);
                }
            }
            auto next = game.step(orders, faults);
            J row{{"obsSha256", hashes}, {"orders", orders}, {"faults", faults},
                  {"frame", next}, {"stateSha256", game.state_sha256()}, {"done", game.done}};
            std::cout << row.dump() << '\n';
        }
        std::cout << game.result().dump() << '\n';
    } catch (const std::exception&) {
        std::cerr << "turn=" << index << " invalid native replay input";
        return 1;
    }
}
