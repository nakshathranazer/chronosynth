#include <iostream>
#include <cassert>
#include "chronosynth/scheduling/scheduler.h"

using namespace chronosynth::scheduling;

int main() {
    // Create a schedulable set of operations.
    std::vector<Operation> ops = {
        {0, 10, "dsp0", 50, std::nullopt, std::nullopt, {}},
        {1, 20, "dsp0", 100, std::nullopt, std::nullopt, {0}},
        {2, 5, "lut0", 30, std::nullopt, std::nullopt, {}},
        {3, 15, "dsp1", 80, std::nullopt, std::nullopt, {2}}
    };

    Scheduler scheduler;
    Schedule sched = scheduler.schedule(ops);
    assert(sched.feasible);
    std::cout << "Feasible schedule found. Makespan: " << sched.makespan_ns << " ns\n";
    for (const auto& [id, start] : sched.start_times) {
        std::cout << "Op " << id << " starts at " << start << " ns\n";
    }

    // Create an unsat case: add op4 with latency 10 on dsp0, deadline 5 (impossible).
    ops.push_back({4, 10, "dsp0", 5, std::nullopt, std::nullopt, {}});
    sched = scheduler.schedule(ops);
    assert(!sched.feasible);
    std::cout << "Unsat detected. Diagnostic: " << sched.diagnostic << std::endl;

    // Create another unsat case: two ops on same resource with strict deadlines and precedence.
    std::vector<Operation> ops2 = {
        {0, 10, "dsp0", 10, std::nullopt, std::nullopt, {}},
        {1, 10, "dsp0", 10, std::nullopt, std::nullopt, {}}
    };
    sched = scheduler.schedule(ops2);
    // Both have deadline 10, each latency 10, cannot both fit.
    assert(!sched.feasible);
    std::cout << "Unsat detected for overlapping deadlines.\n";

    std::cout << "All scheduler tests passed.\n";
    return 0;
}
