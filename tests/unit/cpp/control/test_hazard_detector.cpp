#include <cassert>
#include <iostream>
#include <stdexcept>
#include <string>

#include "chronosynth/control/hazard_detector.h"
#include "chronosynth/scheduling/scheduler.h"

using namespace chronosynth;
using namespace chronosynth::control;

// ---------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------
static scheduling::Operation mkOp(uint64_t id, uint64_t lat,
                                  const std::string& res,
                                  std::vector<std::string> reads = {},
                                  std::vector<std::string> writes = {},
                                  std::vector<uint64_t> preds = {},
                                  bool is_control = false)
{
    scheduling::Operation op;
    op.id           = id;
    op.latency_ns   = lat;
    op.resource     = res;
    op.reads        = std::move(reads);
    op.writes       = std::move(writes);
    op.predecessors = std::move(preds);
    op.is_control   = is_control;
    op.opcode       = is_control ? "FEEDBACK" : "DIGITAL";
    return op;
}

static scheduling::Schedule mkSched(
    std::initializer_list<std::pair<uint64_t, uint64_t>> starts)
{
    scheduling::Schedule s;
    s.feasible = true;
    s.makespan_ns = 0;
    for (const auto& [id, t] : starts) {
        s.start_times[id] = t;
        if (t > s.makespan_ns) s.makespan_ns = t;
    }
    return s;
}

// ---------------------------------------------------------------------
// 1. Clean schedule: no hazards.
// ---------------------------------------------------------------------
static void test_clean() {
    // Producer writes r0 at stage 0 (latency 100, T=100).  Consumer reads
    // r0 at stage 5.  No hazard.
    auto ops = std::vector<scheduling::Operation>{
        mkOp(0, 100, "alu", {}, {"r0"}),
        mkOp(1,  50, "alu", {"r0"}, {"r1"}, {0}),
    };
    auto sched = mkSched({{0, 0}, {1, 500}});

    HazardDetector hd(/*T=*/100);
    auto rep = hd.analyze(ops, sched);

    assert(rep.total_hazards == 0);
    assert(rep.total_bubbles == 0);
    assert(rep.diagnostic == "No hazards detected.");
    std::cout << "[OK] clean schedule: no hazards.\n";
}

// ---------------------------------------------------------------------
// 2. RAW with delta == 1 -> Forwarding, 0 bubbles.
// ---------------------------------------------------------------------
static void test_raw_forward() {
    // T = 100.
    // Producer: id 0, latency 100, stage 0..0. Writes r0 at end of stage 0.
    // Consumer: id 1, reads r0, needs it at start of stage 1 (start=100).
    // delta = wb(0) - issue(1) = 0 - 1 = -1 → no hazard... adjust so that
    // producer finishes at stage 1 (latency 200) and consumer issues at 1.
    auto ops = std::vector<scheduling::Operation>{
        mkOp(0, 200, "mul", {}, {"r0"}),               // issue 0, wb 1
        mkOp(1, 100, "alu", {"r0"}, {"r1"}, {0}),      // issue 1
    };
    auto sched = mkSched({{0, 0}, {1, 100}});

    HazardDetector hd(100);
    auto rep = hd.analyze(ops, sched);

    assert(rep.raw_count == 1);
    assert(rep.total_hazards == 1);
    assert(rep.total_bubbles == 0);
    assert(rep.resolutions.size() == 1);
    const auto& r = rep.resolutions[0];
    assert(r.kind == ResolutionKind::Forward);
    assert(r.forward_from_stage == 1);
    assert(r.forward_to_stage   == 1);
    assert(r.register_name      == "r0");
    std::cout << "[OK] RAW delta=1: forwarding, 0 bubbles.\n";
}

// ---------------------------------------------------------------------
// 3. RAW with delta == 0 -> Stall, 1 bubble.
// ---------------------------------------------------------------------
static void test_raw_same_stage() {
    // Producer issue 0, wb 0.  Consumer issue 0.  delta = 0.
    auto ops = std::vector<scheduling::Operation>{
        mkOp(0, 100, "alu", {}, {"r0"}),
        mkOp(1, 100, "alu", {"r0"}, {"r1"}, {0}),
    };
    auto sched = mkSched({{0, 0}, {1, 0}});

    HazardDetector hd(100);
    auto rep = hd.analyze(ops, sched);

    assert(rep.raw_count == 1);
    assert(rep.total_bubbles == 1);
    assert(rep.resolutions[0].kind == ResolutionKind::Stall);
    assert(rep.resolutions[0].stall_cycles == 1);
    std::cout << "[OK] RAW same-stage: stall 1 bubble.\n";
}

// ---------------------------------------------------------------------
// 4. WAR.
// ---------------------------------------------------------------------
static void test_war() {
    // Reader id 0 reads r0 at stage 2.
    // Writer id 1 writes r0 at stage 0 (id later → program-later writer
    // runs first → WAR).
    auto ops = std::vector<scheduling::Operation>{
        mkOp(0, 100, "alu", {"r0"}, {"r1"}),
        mkOp(1, 100, "alu", {},     {"r0"}),
    };
    auto sched = mkSched({{0, 200}, {1, 0}});

    HazardDetector hd(100, /*flush=*/3, /*renaming=*/true);
    auto rep = hd.analyze(ops, sched);

    assert(rep.war_count == 1);
    assert(rep.total_bubbles == 0);          // rename path
    assert(rep.resolutions[0].kind == ResolutionKind::Rename);
    assert(rep.resolutions[0].register_name == "r0");
    std::cout << "[OK] WAR with renaming: Rename resolution, 0 bubbles.\n";

    // Re-run without renaming: expect a Stall.
    HazardDetector hd2(100, 3, /*renaming=*/false);
    auto rep2 = hd2.analyze(ops, sched);
    assert(rep2.war_count == 1);
    assert(rep2.resolutions[0].kind == ResolutionKind::Stall);
    assert(rep2.resolutions[0].stall_cycles == 1);
    assert(rep2.total_bubbles == 1);
    std::cout << "[OK] WAR without renaming: Stall 1 bubble.\n";
}

// ---------------------------------------------------------------------
// 5. WAW.
// ---------------------------------------------------------------------
static void test_waw() {
    // Two writers of r0.  Program-later (id 1) finishes at stage 0;
    // program-earlier (id 0) finishes at stage 1 → WAW.
    auto ops = std::vector<scheduling::Operation>{
        mkOp(0, 200, "alu", {}, {"r0"}),    // issue 0, wb 1
        mkOp(1, 100, "alu", {}, {"r0"}),    // issue 0, wb 0
    };
    auto sched = mkSched({{0, 0}, {1, 0}});

    HazardDetector hd(100);
    auto rep = hd.analyze(ops, sched);

    assert(rep.waw_count == 1);
    assert(rep.resolutions[0].hazard_type == HazardType::WAW);
    assert(rep.resolutions[0].kind == ResolutionKind::Rename);
    assert(rep.resolutions[0].register_name == "r0");
    std::cout << "[OK] WAW: rename resolution.\n";
}

// ---------------------------------------------------------------------
// 6. Structural.
// ---------------------------------------------------------------------
static void test_structural() {
    // Two independent ops on the same resource, same stage.
    auto ops = std::vector<scheduling::Operation>{
        mkOp(0, 100, "dsp0", {}, {"a"}),
        mkOp(1, 100, "dsp0", {}, {"b"}),
    };
    auto sched = mkSched({{0, 0}, {1, 0}});

    HazardDetector hd(100);
    auto rep = hd.analyze(ops, sched);

    assert(rep.structural_count == 1);
    assert(rep.resolutions[0].hazard_type == HazardType::Structural);
    assert(rep.resolutions[0].kind == ResolutionKind::Stall);
    assert(rep.resolutions[0].stall_cycles == 1);
    assert(rep.resolutions[0].resource == "dsp0");
    assert(rep.total_bubbles == 1);
    std::cout << "[OK] structural: same resource same stage -> 1 bubble.\n";
}

// ---------------------------------------------------------------------
// 7. Control.
// ---------------------------------------------------------------------
static void test_control() {
    // A branch op at stage 1.  flush bubbles = 4 (custom).
    auto ops = std::vector<scheduling::Operation>{
        mkOp(0, 100, "alu", {"flag"}, {"cmp"}, {}, /*is_control=*/true),
    };
    auto sched = mkSched({{0, 100}});      // stage 1 at T=100

    HazardDetector hd(100, /*flush=*/4);
    auto rep = hd.analyze(ops, sched);

    assert(rep.control_count == 1);
    assert(rep.resolutions[0].kind == ResolutionKind::Flush);
    assert(rep.resolutions[0].stall_cycles == 4);
    assert(rep.total_bubbles == 4);
    std::cout << "[OK] control: branch at stage 1 -> flush 4 bubbles.\n";
}

// ---------------------------------------------------------------------
// 8. Multiple hazard classes in one schedule.
// ---------------------------------------------------------------------
static void test_multiple() {
    // RAW (forward) + RAW (stall) + structural + control
    // T = 100.
    //   op0: writes r0, latency 200 (issue 0, wb 1)
    //   op1: reads r0, writes r1, issue 1       -> RAW delta 0?  no: delta = 1-1 = 0
    //   Actually let's engineer:
    //   op0: writes r0, latency 200 (issue 0, wb 1)
    //   op1: reads r0, latency 100 (issue 1)    -> delta = 1 - 1 = 0  -> stall
    //   op2: writes r2, latency 100 (issue 0)   -- same resource as op1
    //                                             at stage 0/1 overlap
    //   op3: branch, issue 2                    -> control flush
    auto ops = std::vector<scheduling::Operation>{
        mkOp(0, 200, "mul", {},     {"r0"}),
        mkOp(1, 100, "alu", {"r0"}, {"r1"}),
        mkOp(2, 100, "alu", {},     {"r2"}),
        mkOp(3, 100, "ctrl", {"flag"}, {}, {}, /*is_control=*/true),
    };
    auto sched = mkSched({{0, 0}, {1, 100}, {2, 0}, {3, 200}});

    HazardDetector hd(100, /*flush=*/2);
    auto rep = hd.analyze(ops, sched);

    assert(rep.raw_count        == 1);
    assert(rep.control_count    == 1);
    assert(rep.structural_count == 1);   // op1 and op2 on "alu" overlap at stage 1
    assert(rep.total_bubbles    >= 2);   // 1 for RAW + 2 for control at minimum

    // JSON round-trip shape.
    auto j = hd.toJson(rep);
    assert(j["raw_count"]     == 1);
    assert(j["control_count"] == 1);
    assert(j["hazards"].is_array());
    assert(j["resolutions"].is_array());
    assert(j["hazards"].size()     == rep.hazards.size());
    assert(j["resolutions"].size() == rep.resolutions.size());
    std::cout << "[OK] multiple hazards: raw=" << rep.raw_count
              << " structural=" << rep.structural_count
              << " control=" << rep.control_count
              << " bubbles=" << rep.total_bubbles << ".\n";
}

// ---------------------------------------------------------------------
// 9. Empty input.
// ---------------------------------------------------------------------
static void test_empty() {
    HazardDetector hd(100);
    auto rep = hd.analyze({}, scheduling::Schedule{});
    assert(rep.total_hazards == 0);
    assert(!rep.diagnostic.empty());
    std::cout << "[OK] empty input handled.\n";
}

// ---------------------------------------------------------------------
// 10. Invalid ctor args.
// ---------------------------------------------------------------------
static void test_invalid_ctor() {
    bool threw = false;
    try { HazardDetector bad(0); }
    catch (const std::invalid_argument&) { threw = true; }
    assert(threw);

    threw = false;
    try { HazardDetector bad(100, /*flush=*/0); }
    catch (const std::invalid_argument&) { threw = true; }
    assert(threw);
    std::cout << "[OK] invalid ctor args rejected.\n";
}

int main() {
    std::cout << "=== Task 30: hazard detector tests ===\n";
    test_clean();
    test_raw_forward();
    test_raw_same_stage();
    test_war();
    test_waw();
    test_structural();
    test_control();
    test_multiple();
    test_empty();
    test_invalid_ctor();
    std::cout << "\nAll hazard-detector tests passed.\n";
    return 0;
}
