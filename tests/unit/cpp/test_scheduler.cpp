#include <iostream>
#include <cassert>
#include <string>
#include "chronosynth/scheduling/scheduler.h"

using namespace chronosynth::scheduling;

int main() {
    // Schedulable case.
    std::vector<Operation> ops = {
        {0, 10, "dsp0", 50,  std::nullopt, std::nullopt, {}},
        {1, 20, "dsp0", 100, std::nullopt, std::nullopt, {0}},
        {2, 5,  "lut0", 30,  std::nullopt, std::nullopt, {}},
        {3, 15, "dsp1", 80,  std::nullopt, std::nullopt, {2}}
    };

    Scheduler scheduler;
    Schedule sched = scheduler.schedule(ops);
    assert(sched.feasible);
    std::cout << "Feasible schedule found. Makespan: " << sched.makespan_ns << " ns\n";

    // Unsat case: conflicting operation with tight deadline.
    ops.push_back({4, 15, "dsp0", 20, std::nullopt, std::nullopt, {0}});
    sched = scheduler.schedule(ops);
    assert(!sched.feasible);
    std::cout << "Unsat detected. Diagnostic:\n" << sched.diagnostic << std::endl;

    // The diagnostic must now be a real unsat core, not a fixed string.
    assert(sched.diagnostic.find("Unsat core") != std::string::npos);

    // The core must name at least one concrete constraint, tagged with op ids.
    bool namesAConstraint =
        sched.diagnostic.find("deadline(op")     != std::string::npos ||
        sched.diagnostic.find("precedence(op")   != std::string::npos ||
        sched.diagnostic.find("start_nonneg(op") != std::string::npos ||
        sched.diagnostic.find("capacity(op")     != std::string::npos;
    assert(namesAConstraint);
    std::cout << "Diagnostic contains a tagged constraint: OK\n";

    // The op-4 deadline is 20 ns and its latency is 15 ns, so it can start
    // no later than 5 ns; op 4 also depends on op 0 which runs 0..10 ns.
    // The core must involve op 4 and at least one of {deadline, precedence}.
    bool mentionsOp4 = sched.diagnostic.find("op4") != std::string::npos;
    assert(mentionsOp4);
    std::cout << "Diagnostic names op4: OK\n";

    // Unsat case with no resource conflict: deadline below latency.
    std::vector<Operation> ops2 = {
        {0, 10, "dsp0", std::nullopt, std::nullopt, std::nullopt, {}},
        {1, 20, "dsp1", 15, std::nullopt, std::nullopt, {0}}
    };
    sched = scheduler.schedule(ops2);
    assert(!sched.feasible);
    std::cout << "Unsat (deadline). Diagnostic:\n" << sched.diagnostic << std::endl;

    assert(sched.diagnostic.find("Unsat core") != std::string::npos);
    bool hasDeadlineInfo =
        sched.diagnostic.find("deadline(op")   != std::string::npos ||
        sched.diagnostic.find("precedence(op") != std::string::npos ||
        sched.diagnostic.find("start_nonneg")  != std::string::npos;
    assert(hasDeadlineInfo);
    std::cout << "Diagnostic contains deadline-related constraint: OK\n";

    // Positive case must not mention an unsat core.
    Schedule ok = scheduler.schedule({
        {0, 10, "dsp0", 50, std::nullopt, std::nullopt, {}}
    });
    assert(ok.feasible);
    assert(ok.diagnostic.find("Unsat core") == std::string::npos);

    std::cout << "All scheduler tests passed.\n";
    return 0;
}
