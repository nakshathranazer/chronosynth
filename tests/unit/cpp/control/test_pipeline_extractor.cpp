#include <cassert>
#include <iostream>
#include <stdexcept>

#include "chronosynth/control/pipeline_extractor.h"
#include "chronosynth/scheduling/scheduler.h"

using namespace chronosynth;
using namespace chronosynth::control;

// ---------------------------------------------------------------------
// Hand-built schedules: kept small so the assertions stay readable.
// ---------------------------------------------------------------------
static scheduling::Operation mkOp(uint64_t id, uint64_t lat,
                                  const std::vector<uint64_t>& preds = {})
{
    scheduling::Operation op;
    op.id           = id;
    op.latency_ns   = lat;
    op.resource     = "r" + std::to_string(id);
    op.predecessors = preds;
    op.opcode       = "DIGITAL";
    return op;
}

static scheduling::Schedule mkSched(
    std::initializer_list<std::pair<uint64_t, uint64_t>> starts)
{
    scheduling::Schedule s;
    s.feasible = true;
    for (const auto& [id, t] : starts) s.start_times[id] = t;
    s.makespan_ns = 0;
    for (const auto& [_, t] : starts) s.makespan_ns = std::max(s.makespan_ns, t);
    return s;
}

// ---------------------------------------------------------------------
// Test 1: no split — every wavefront already fits the clock.
// ---------------------------------------------------------------------
static void test_no_split() {
    // T = 200 ns. Two wavefronts: cycle 0 (ops 0, 1) and cycle 1 (op 2).
    auto ops = std::vector<scheduling::Operation>{
        mkOp(0,  100),
        mkOp(1,   50),
        mkOp(2,  150, {0, 1}),
    };
    auto sched = mkSched({{0, 0}, {1, 0}, {2, 200}});

    PipelineExtractor ex(200);
    auto d = ex.extract(ops, sched);

    assert(d.num_wavefronts == 2);
    assert(d.num_stages     == 2);
    assert(d.total_splits   == 0);
    assert(d.meets_clock);

    assert(d.stages[0].op_ids.size() == 2);
    assert(d.stages[0].stage_delay_ns == 100);
    assert(d.stages[0].was_split == false);
    assert(d.stages[1].op_ids.size() == 1);
    assert(d.stages[1].stage_delay_ns == 150);
    assert(d.total_latency_ns == 250);
    std::cout << "[OK] no-split: 2 wavefronts -> 2 stages, sum=250 ns.\n";
}

// ---------------------------------------------------------------------
// Test 2: one wavefront splits into multiple sub-stages.
// ---------------------------------------------------------------------
static void test_split_exact() {
    // T = 200, single wavefront delay 400 -> exactly 2 sub-stages of 200.
    auto ops = std::vector<scheduling::Operation>{
        mkOp(0, 400),
    };
    auto sched = mkSched({{0, 0}});

    PipelineExtractor ex(200);
    auto d = ex.extract(ops, sched);

    assert(d.num_wavefronts == 1);
    assert(d.num_stages     == 2);
    assert(d.total_splits   == 1);
    assert(d.meets_clock);
    assert(d.stages[0].stage_delay_ns == 200);
    assert(d.stages[1].stage_delay_ns == 200);
    assert(d.stages[0].sub_stage == 0);
    assert(d.stages[1].sub_stage == 1);
    assert(d.stages[0].was_split && d.stages[1].was_split);
    std::cout << "[OK] exact split: 400 ns / T=200 -> 2 sub-stages of 200 ns.\n";
}

static void test_split_uneven() {
    // T = 200, delay 500 -> ceil(500/200)=3 sub-stages, each ceil(500/3)=167.
    auto ops = std::vector<scheduling::Operation>{ mkOp(0, 500) };
    auto sched = mkSched({{0, 0}});

    PipelineExtractor ex(200);
    auto d = ex.extract(ops, sched);

    assert(d.num_stages   == 3);
    assert(d.total_splits == 1);
    assert(d.meets_clock);
    for (const auto& s : d.stages) {
        assert(s.stage_delay_ns == 167);
        assert(s.stage_delay_ns <= 200);
    }
    std::cout << "[OK] uneven split: 500 ns / T=200 -> 3 sub-stages of 167 ns.\n";
}

// ---------------------------------------------------------------------
// Test 3: mixed — one wavefront fits, one splits.
// ---------------------------------------------------------------------
static void test_mixed() {
    // T = 100.
    // Wavefront 0: ops 0,1 — max latency 50.  No split.
    // Wavefront 1: op 2 latency 250 -> ceil(250/100)=3 sub-stages of 84.
    auto ops = std::vector<scheduling::Operation>{
        mkOp(0,  50),
        mkOp(1,  30),
        mkOp(2, 250, {0, 1}),
    };
    auto sched = mkSched({{0, 0}, {1, 0}, {2, 100}});

    PipelineExtractor ex(100);
    auto d = ex.extract(ops, sched);

    assert(d.num_wavefronts == 2);
    assert(d.num_stages     == 4);   // 1 + 3
    assert(d.total_splits   == 1);
    assert(d.meets_clock);

    assert(d.stages[0].was_split == false);
    assert(d.stages[0].stage_delay_ns == 50);
    assert(d.stages[1].was_split == true);
    assert(d.stages[1].original_wavefront == 1);
    assert(d.stages[1].stage_delay_ns == 84);
    std::cout << "[OK] mixed: 1 clean + 1 split -> 4 total stages.\n";
}

// ---------------------------------------------------------------------
// Test 4: empty input.
// ---------------------------------------------------------------------
static void test_empty() {
    PipelineExtractor ex(100);
    auto d = ex.extract({}, scheduling::Schedule{});

    assert(d.num_wavefronts == 0);
    assert(d.num_stages     == 0);
    assert(d.stages.empty());
    assert(d.meets_clock);
    assert(!d.diagnostic.empty());
    std::cout << "[OK] empty input handled.\n";
}

// ---------------------------------------------------------------------
// Test 5: critical path.
// ---------------------------------------------------------------------
static void test_critical_path_chain() {
    // Linear chain: 0 -> 1 -> 2, latencies 30, 40, 50 -> CP = 120.
    auto ops = std::vector<scheduling::Operation>{
        mkOp(0, 30),
        mkOp(1, 40, {0}),
        mkOp(2, 50, {1}),
    };
    assert(PipelineExtractor::computeCriticalPath(ops) == 120);
    std::cout << "[OK] critical path linear chain = 120 ns.\n";
}

static void test_critical_path_dag() {
    // Diamond:
    //     0 (10)
    //    /     \
    //   1 (30)  2 (5)
    //    \     /
    //     3 (20)
    // Two paths: 0->1->3 = 60; 0->2->3 = 35.  CP = 60.
    auto ops = std::vector<scheduling::Operation>{
        mkOp(0, 10),
        mkOp(1, 30, {0}),
        mkOp(2,  5, {0}),
        mkOp(3, 20, {1, 2}),
    };
    assert(PipelineExtractor::computeCriticalPath(ops) == 60);
    std::cout << "[OK] critical path diamond DAG = 60 ns.\n";
}

static void test_critical_path_cycle_rejected() {
    auto ops = std::vector<scheduling::Operation>{
        mkOp(0, 10, {1}),
        mkOp(1, 20, {0}),
    };
    bool threw = false;
    try { (void)PipelineExtractor::computeCriticalPath(ops); }
    catch (const std::runtime_error& e) {
        threw = true;
        assert(std::string(e.what()).find("cycle") != std::string::npos);
    }
    assert(threw);
    std::cout << "[OK] cycle in dependency graph is rejected.\n";
}

// ---------------------------------------------------------------------
// Test 6: JSON round-trip.
// ---------------------------------------------------------------------
static void test_json() {
    auto ops = std::vector<scheduling::Operation>{
        mkOp(0, 400),
        mkOp(1,  50),
    };
    auto sched = mkSched({{0, 0}, {1, 0}});

    PipelineExtractor ex(200);
    auto d = ex.extract(ops, sched);
    auto j = ex.toJson(d);

    assert(j["clock_period_ns"] == 200);
    assert(j["num_wavefronts"]  == 1);
    assert(j["num_stages"]      == 2);
    assert(j["total_splits"]    == 1);
    assert(j["meets_clock"]     == true);
    assert(j["stages"].is_array());
    assert(j["stages"].size()   == 2);
    assert(j["stages"][0]["op_ids"].size() == 2);
    assert(j["stages"][0]["was_split"]     == true);
    assert(j["stages"][0]["stage_delay_ns"] == 200);
    std::cout << "[OK] JSON export: keys and shape correct.\n";
}

// ---------------------------------------------------------------------
// Test 7: integration with the real scheduler.
// ---------------------------------------------------------------------
static void test_scheduler_integration() {
    // Two ops on the same resource -> serialized by Z3.
    // T = 20 ns; both ops fit their wavefronts (25 > 20, so each splits).
    std::vector<scheduling::Operation> ops = {
        mkOp(0, 25, {}),
        mkOp(1, 25, {0}),
    };
    // Force same resource so Z3 serializes them.
    ops[0].resource = "shared";
    ops[1].resource = "shared";

    scheduling::Scheduler sched;
    auto s = sched.schedule(ops);
    assert(s.feasible);

    PipelineExtractor ex(20);
    auto d = ex.extract(ops, s);

    // Each 25 ns op requires ceil(25/20)=2 sub-stages.
    assert(d.num_stages   == 4);
    assert(d.total_splits == 2);
    assert(d.meets_clock);
    for (const auto& st : d.stages)
        assert(st.stage_delay_ns <= 20);

    std::cout << "[OK] scheduler integration: 2 serialized ops -> 4 pipeline stages.\n";
}

// ---------------------------------------------------------------------
// Test 8: invalid ctor.
// ---------------------------------------------------------------------
static void test_invalid_ctor() {
    bool threw = false;
    try { PipelineExtractor bad(0); }
    catch (const std::invalid_argument&) { threw = true; }
    assert(threw);
    std::cout << "[OK] ctor rejects clock_period_ns == 0.\n";
}

int main() {
    std::cout << "=== Task 29: pipeline extractor tests ===\n";
    test_no_split();
    test_split_exact();
    test_split_uneven();
    test_mixed();
    test_empty();
    test_critical_path_chain();
    test_critical_path_dag();
    test_critical_path_cycle_rejected();
    test_json();
    test_scheduler_integration();
    test_invalid_ctor();
    std::cout << "\nAll pipeline-extractor tests passed.\n";
    return 0;
}
