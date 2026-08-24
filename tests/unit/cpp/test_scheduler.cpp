#include <iostream>
#include <cassert>
#include "chronosynth/scheduling/scheduler.h"

using namespace chronosynth::scheduling;

int main() {
    // Schedulable case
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

    // Unsat case: add a conflicting operation with tight deadline
    // Op4 uses the same resource "dsp0" as Op0 and Op1, and has a very tight deadline (20 ns)
    // which makes scheduling impossible because Op0 already uses dsp0 from 0-10 and Op1 from 10-30.
    ops.push_back({4, 15, "dsp0", 20, std::nullopt, std::nullopt, {0}});
    sched = scheduler.schedule(ops);
    assert(!sched.feasible);
    std::cout << "Unsat detected. Diagnostic:\n" << sched.diagnostic << std::endl;

    // Task 21: Verify that the diagnostic mentions the conflicting constraints.
    // The diagnostic should contain either "Resource", "dsp0", "conflict", or "Op 4".
    bool hasConflictInfo = (sched.diagnostic.find("dsp0") != std::string::npos ||
                            sched.diagnostic.find("conflict") != std::string::npos ||
                            sched.diagnostic.find("Op 4") != std::string::npos ||
                            sched.diagnostic.find("Resource") != std::string::npos);
    assert(hasConflictInfo);
    std::cout << "Diagnostic contains conflict information: OK\n";

    // Also test a case with a tight deadline (no resource conflict)
    std::vector<Operation> ops2 = {
        {0, 10, "dsp0", std::nullopt, std::nullopt, std::nullopt, {}},
        {1, 20, "dsp1", 15, std::nullopt, std::nullopt, {0}}  // deadline 15, but latency 20
    };
    sched = scheduler.schedule(ops2);
    assert(!sched.feasible);
    std::cout << "Unsat (deadline). Diagnostic:\n" << sched.diagnostic << std::endl;
    bool hasDeadlineInfo = (sched.diagnostic.find("deadline") != std::string::npos ||
                            sched.diagnostic.find("finish") != std::string::npos ||
                            sched.diagnostic.find("Op 1") != std::string::npos);
    assert(hasDeadlineInfo);
    std::cout << "Diagnostic contains deadline information: OK\n";

    std::cout << "All scheduler tests passed.\n";
    return 0;
}
