#include <cassert>
#include <iostream>
#include <stdexcept>
#include <string>

#include "chronosynth/timing/timing_closure.h"
#include "chronosynth/scheduling/scheduler.h"

using namespace chronosynth;
using namespace chronosynth::timing;

static scheduling::Operation mkOp(uint64_t id, uint64_t lat,
                                  const std::string& res = "r",
                                  const std::vector<uint64_t>& preds = {})
{
    scheduling::Operation op;
    op.id           = id;
    op.latency_ns   = lat;
    op.resource     = res;
    op.predecessors = preds;
    op.opcode       = "DIGITAL";
    return op;
}

static scheduling::Schedule mkSched(
    std::initializer_list<std::pair<uint64_t, uint64_t>> starts)
{
    scheduling::Schedule s;
    s.feasible    = true;
    s.makespan_ns = 0;
    for (const auto& [id, t] : starts) {
        s.start_times[id] = t;
        if (t > s.makespan_ns) s.makespan_ns = t;
    }
    return s;
}

// ---------------------------------------------------------------------
// 1. Occupancy helper sanity.
// ---------------------------------------------------------------------
static void test_occupancy() {
    assert(TimingClosurePass::occupancy(0,   100) == 1);
    assert(TimingClosurePass::occupancy(100, 100) == 1);
    assert(TimingClosurePass::occupancy(150, 100) == 2);
    assert(TimingClosurePass::occupancy(250, 100) == 3);
    assert(TimingClosurePass::occupancy(95,  100) == 1);
    std::cout << "[OK] occupancy(latency, T) = ceil(latency / T).\n";
}

// ---------------------------------------------------------------------
// 2. Baseline: no violations, nothing to fix.
// ---------------------------------------------------------------------
static void test_no_violation() {
    // T = 100. Stage 0 delay 80, stage 1 delay 90. Both fit.
    std::vector<scheduling::Operation> ops = {
        mkOp(0, 50, "r"),
        mkOp(1, 80, "r"),
        mkOp(2, 90, "r", {0}),
        mkOp(3, 40, "r", {1}),
    };
    auto sched = mkSched({{0, 0}, {1, 0}, {2, 50}, {3, 80}});

    TimingClosurePass pass(ClosureConfig{100, 32, 16});
    auto r = pass.run(ops, sched);

    assert(r.before.timing_met);
    assert(r.after.timing_met);
    assert(r.replications_added == 0);
    assert(r.stages_inserted    == 0);
    assert(r.retiming_moves     == 0);

    // WNS: min slack over stages.
    assert(r.before.wns_ns == 10);   // min(100-80, 100-90)
    assert(r.after.wns_ns  == 10);
    assert(r.before.tns_ns == 0);
    assert(r.after.tns_ns  == 0);

    std::cout << "[OK] clean case: WNS=" << r.after.wns_ns
              << " ns, TNS=" << r.after.tns_ns
              << " ns, no fixes needed.\n";
}

// ---------------------------------------------------------------------
// 3. Stage insertion: one op with latency 250, T = 100.
// ---------------------------------------------------------------------
static void test_stage_insertion() {
    std::vector<scheduling::Operation> ops = { mkOp(0, 250, "r") };
    auto sched = mkSched({{0, 0}});

    TimingClosurePass pass(ClosureConfig{100, 32, 16});
    auto r = pass.run(ops, sched);

    // Before: 1 stage, delay 250 -> slack = -150.
    assert(r.before.total_stages == 1);
    assert(r.before.wns_ns == -150);
    assert(r.before.tns_ns == -150);
    assert(!r.before.timing_met);

    // After: 3 stages of 84 ns each.
    assert(r.after.total_stages == 3);
    assert(r.after.timing_met);
    assert(r.after.wns_ns == 16);        // 100 - 84
    assert(r.after.tns_ns == 0);
    assert(r.stages_inserted == 2);      // 3 sub-stages from 1 stage

    // Every emitted stage fits the clock.
    for (const auto& s : r.after.stages)
        assert(s.delay_ns <= 100);

    std::cout << "[OK] stage insertion: 1 stage (250 ns) -> "
              << r.after.total_stages << " stages of "
              << r.after.stages[0].delay_ns << " ns, WNS "
              << r.before.wns_ns << " -> " << r.after.wns_ns << " ns.\n";
}

// ---------------------------------------------------------------------
// 4. Retiming moves a movable op out of an over-budget stage.
// ---------------------------------------------------------------------
static void test_retiming_moves() {
    // T = 80.
    //   Op 0: latency 90, no successors, no predecessors -> movable.
    //   Op 1: latency 50, independent.
    // Both scheduled at stage 0.  Stage delay = 90 > 80: violates.
    // Retiming should move op 0 (or op 1) to stage 1.
    std::vector<scheduling::Operation> ops = {
        mkOp(0, 90, "r"),
        mkOp(1, 50, "r"),
    };
    auto sched = mkSched({{0, 0}, {1, 0}});

    TimingClosurePass pass(ClosureConfig{80, 32, 16});
    auto r = pass.run(ops, sched);

    // One op moved (the worst one).
    assert(r.retiming_moves >= 1);
    // Split of remaining stage 0 (still 90 ns) still required.
    assert(r.stages_inserted >= 1);
    assert(r.after.timing_met);
    std::cout << "[OK] retiming: " << r.retiming_moves
              << " move(s), " << r.stages_inserted
              << " stage insertion(s), WNS "
              << r.before.wns_ns << " -> " << r.after.wns_ns << " ns.\n";
}

// ---------------------------------------------------------------------
// 5. Retiming blocked: op has a successor, cannot move.
// ---------------------------------------------------------------------
static void test_retiming_blocked() {
    // T = 80.
    //   Op 0: latency 90, has successor op 1.
    //   Op 1: latency 50, depends on op 0.
    // Op 0 cannot move to stage 1 because op 1 is there and needs
    // op 0's output.
    std::vector<scheduling::Operation> ops = {
        mkOp(0, 90, "r"),
        mkOp(1, 50, "r", {0}),
    };
    auto sched = mkSched({{0, 0}, {1, 90}});

    TimingClosurePass pass(ClosureConfig{80, 32, 16});
    auto r = pass.run(ops, sched);

    // No retiming move possible.
    assert(r.retiming_moves == 0);
    // Stage insertion cleans up.
    assert(r.stages_inserted >= 1);
    assert(r.after.timing_met);
    std::cout << "[OK] retiming blocked (successor constraint): 0 moves, "
              << r.stages_inserted << " insertions.\n";
}

// ---------------------------------------------------------------------
// 6. Logic replication for high fanout.
// ---------------------------------------------------------------------
static void test_replication() {
    // T = 100. One producer feeding 40 consumers.
    std::vector<scheduling::Operation> ops;
    ops.push_back(mkOp(0, 50, "r"));    // producer
    for (uint64_t i = 1; i <= 40; ++i)
        ops.push_back(mkOp(i, 30, "r", {0}));   // 40 consumers, all fanout

    auto sched = mkSched({{0, 0}});
    for (uint64_t i = 1; i <= 40; ++i)
        sched.start_times[i] = 50;

    // max_fanout = 32 -> ceil(40/32) = 2 copies, 1 extra added.
    TimingClosurePass pass(ClosureConfig{100, 32, 16});
    auto r = pass.run(ops, sched);

    assert(r.replications_added == 1);

    // After replication, no op should have fanout > max_fanout.
    std::unordered_map<uint64_t, std::vector<uint64_t>> succ;
    for (const auto& op : r.ops)
        for (uint64_t p : op.predecessors) succ[p].push_back(op.id);

    for (const auto& [id, s] : succ)
        assert(s.size() <= 32);

    std::cout << "[OK] replication: " << r.replications_added
              << " copy added, max fanout now <= 32.\n";
}

// ---------------------------------------------------------------------
// 7. Replication not triggered when fanout <= threshold.
// ---------------------------------------------------------------------
static void test_replication_not_triggered() {
    // 20 consumers, max_fanout 32 -> no replication.
    std::vector<scheduling::Operation> ops;
    ops.push_back(mkOp(0, 50, "r"));
    for (uint64_t i = 1; i <= 20; ++i)
        ops.push_back(mkOp(i, 30, "r", {0}));

    auto sched = mkSched({{0, 0}});
    for (uint64_t i = 1; i <= 20; ++i) sched.start_times[i] = 50;

    TimingClosurePass pass(ClosureConfig{100, 32, 16});
    auto r = pass.run(ops, sched);
    assert(r.replications_added == 0);
    std::cout << "[OK] replication not triggered at fanout=20.\n";
}

// ---------------------------------------------------------------------
// 8. WNS/TNS exact arithmetic.
// ---------------------------------------------------------------------
static void test_wns_tns_arithmetic() {
    // T = 100.
    // Stage 0: 120 ns -> slack -20.
    // Stage 1: 90  ns -> slack +10.
    // Stage 2: 150 ns -> slack -50.
    // WNS = -50; TNS = -70.
    std::vector<scheduling::Operation> ops = {
        mkOp(0, 120, "r"),
        mkOp(1, 90,  "r", {0}),
        mkOp(2, 150, "r", {1}),
    };
    auto sched = mkSched({{0, 0}, {1, 120}, {2, 210}});

    TimingClosurePass pass(ClosureConfig{100, 32, 16});
    auto r = pass.run(ops, sched);

    assert(r.before.wns_ns == -50);
    assert(r.before.tns_ns == -20 + -50);   // sum of all negative slacks
    assert(r.before.violating_stages == 2);
    assert(!r.before.timing_met);

    // After insertion, all stages fit, WNS >= 0, TNS == 0.
    assert(r.after.timing_met);
    assert(r.after.tns_ns == 0);
    assert(r.after.wns_ns >= 0);
    std::cout << "[OK] WNS/TNS arithmetic: before WNS=" << r.before.wns_ns
              << " TNS=" << r.before.tns_ns
              << ", after WNS=" << r.after.wns_ns
              << " TNS=" << r.after.tns_ns << ".\n";
}

// ---------------------------------------------------------------------
// 9. JSON export shape.
// ---------------------------------------------------------------------
static void test_json() {
    std::vector<scheduling::Operation> ops = { mkOp(0, 250, "r") };
    auto sched = mkSched({{0, 0}});

    TimingClosurePass pass(ClosureConfig{100, 32, 16});
    auto r = pass.run(ops, sched);
    auto j = pass.toJson(r);

    assert(j["clock_period_ns"]    == 100);
    assert(j["stages_inserted"]    == 2);
    assert(j["before"].contains("wns_ns"));
    assert(j["before"].contains("tns_ns"));
    assert(j["before"].contains("stages"));
    assert(j["after"].contains("wns_ns"));
    assert(j["after"].contains("tns_ns"));
    assert(j["after"].contains("stages"));
    assert(j["after"]["stages"].is_array());
    assert(j["after"]["stages"].size() == 3);
    assert(j["after"]["timing_met"]    == true);
    std::cout << "[OK] JSON export has required keys.\n";
}

// ---------------------------------------------------------------------
// 10. Empty input.
// ---------------------------------------------------------------------
static void test_empty() {
    TimingClosurePass pass(ClosureConfig{100, 32, 16});
    auto r = pass.run({}, scheduling::Schedule{});
    assert(r.replications_added == 0);
    assert(r.stages_inserted    == 0);
    assert(r.after.timing_met);
    assert(!r.diagnostic.empty());
    std::cout << "[OK] empty input handled.\n";
}

// ---------------------------------------------------------------------
// 11. Invalid config.
// ---------------------------------------------------------------------
static void test_invalid_config() {
    auto expect_throw = [](ClosureConfig c) {
        bool threw = false;
        try { TimingClosurePass p(c); }
        catch (const std::invalid_argument&) { threw = true; }
        assert(threw);
    };
    expect_throw(ClosureConfig{0, 32, 16});
    expect_throw(ClosureConfig{100, 0, 16});
    expect_throw(ClosureConfig{100, 32, 0});
    std::cout << "[OK] invalid config rejected.\n";
}

int main() {
    std::cout << "=== Task 33: timing closure tests ===\n";
    test_occupancy();
    test_no_violation();
    test_stage_insertion();
    test_retiming_moves();
    test_retiming_blocked();
    test_replication();
    test_replication_not_triggered();
    test_wns_tns_arithmetic();
    test_json();
    test_empty();
    test_invalid_config();
    std::cout << "\nAll timing-closure tests passed.\n";
    return 0;
}
