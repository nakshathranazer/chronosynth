#include <iostream>
#include <cassert>
#include <map>
#include "chronosynth/scheduling/greedy_scheduler.h"

using namespace chronosynth::scheduling;

int main() {
    // Ops with conflicts and tight deadlines – Z3 would fail, greedy handles.
    std::vector<Operation> ops = {
        {0, 10, "dsp0", 50, std::nullopt, std::nullopt, {}},
        {1, 20, "dsp0", 100, std::nullopt, std::nullopt, {0}},
        {2, 5, "lut0", 30, std::nullopt, std::nullopt, {}},
        {3, 15, "dsp1", 80, std::nullopt, std::nullopt, {2}},
        {4, 15, "dsp0", 20, std::nullopt, std::nullopt, {0}} // conflict + tight deadline
    };

    GreedyScheduler greedy;
    auto sched_opt = greedy.schedule(ops);
    assert(sched_opt.has_value());
    const auto& sched = sched_opt.value();
    // Greedy may miss deadlines; we do not assert feasibility.
    // Instead, we verify that all operations got a start time.
    for (const auto& op : ops) {
        assert(sched.start_times.find(op.id) != sched.start_times.end());
    }
    std::cout << "Greedy schedule found. Makespan: " << sched.makespan_ns << " ns\n";
    std::cout << "Diagnostic: " << sched.diagnostic << std::endl;

    // Verify precedence
    for (const auto& op : ops) {
        for (auto pred_id : op.predecessors) {
            auto it = sched.start_times.find(pred_id);
            if (it != sched.start_times.end()) {
                const Operation* pred_op = nullptr;
                for (const auto& o : ops) {
                    if (o.id == pred_id) { pred_op = &o; break; }
                }
                if (pred_op) {
                    uint64_t pred_end = it->second + pred_op->latency_ns;
                    assert(sched.start_times.at(op.id) >= pred_end);
                }
            }
        }
    }

    // Verify resource conflicts (no two ops overlap on same resource)
    std::map<std::string, std::vector<std::pair<uint64_t, uint64_t>>> resource_intervals;
    for (const auto& op : ops) {
        if (!op.resource.empty()) {
            uint64_t st = sched.start_times.at(op.id);
            uint64_t en = st + op.latency_ns;
            for (const auto& [prev_st, prev_en] : resource_intervals[op.resource]) {
                if (st < prev_en && en > prev_st) {
                    std::cerr << "Resource conflict on " << op.resource << " between ops " << op.id << " and previous" << std::endl;
                    assert(false);
                }
            }
            resource_intervals[op.resource].push_back({st, en});
        }
    }

    std::cout << "All greedy scheduler tests passed.\n";
    return 0;
}
