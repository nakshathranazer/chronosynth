#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "chronosynth/timing/pulse_constraints.h"

using namespace chronosynth;
using namespace chronosynth::timing;

#ifndef YOSYS_BINARY_PATH
#error "YOSYS_BINARY_PATH must be defined by CMake"
#endif

// ---------------------------------------------------------------------
// Helpers.
// ---------------------------------------------------------------------
static scheduling::Operation mkPulse(uint64_t id, uint64_t latency_ns,
                                     const std::vector<uint64_t>& preds = {})
{
    scheduling::Operation op;
    op.id           = id;
    op.latency_ns   = latency_ns;
    op.resource     = "pulse_ch";
    op.predecessors = preds;
    op.opcode       = "PULSE";
    return op;
}

static scheduling::Operation mkOp(uint64_t id, uint64_t latency_ns,
                                  const std::string& opcode = "DIGITAL",
                                  const std::vector<uint64_t>& preds = {})
{
    scheduling::Operation op;
    op.id           = id;
    op.latency_ns   = latency_ns;
    op.resource     = "r";
    op.predecessors = preds;
    op.opcode       = opcode;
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
// 1. Default config.
// ---------------------------------------------------------------------
static void test_defaults() {
    PulseConstraintConfig c;
    assert(c.channel_alignment_ps == 200);
    assert(c.strictly_sequential);
    assert(c.pulse_opcode == "PULSE");

    // ps <-> ns helpers.
    assert(ns_to_ps(1) == 1000);
    assert(ns_to_ps(100) == 100000);
    assert(ps_to_ns_ceil(200) == 1);
    assert(ps_to_ns_ceil(1000) == 1);
    assert(ps_to_ns_ceil(1001) == 2);

    std::cout << "[OK] defaults: tolerance=200 ps, strictly_sequential.\n";
}

// ---------------------------------------------------------------------
// 2. Alignment: exact boundary (spread == tolerance) passes.
// ---------------------------------------------------------------------
static void test_align_boundary_ok() {
    // Three pulses, starts 1000 / 1100 / 1200 ps -> spread 200 == tol.
    // But schedule is ns-based: use fractional ns to construct this.
    // We can't: 200 ps = 0.2 ns, below ns resolution.
    //
    // Instead, construct directly in ps by hand using enforce() on a
    // schedule we control.  Simpler: use starts with ns resolution and
    // a tolerance in ps, and assert on the ps math.
    //
    // We use ns_to_ps: 1 ns = 1000 ps.  So three starts at 0/0/1 ns
    // give ps = 0, 0, 1000 -> spread 1000 > 200 -> violation.
    // For a boundary case, we need sub-ns starts, which the ns-based
    // Schedule can't express.  So this test exercises the *validator*
    // with a tolerance larger than the ns granularity.
    PulseConstraintConfig cfg;
    cfg.channel_alignment_ps = 1000;   // 1 ns tolerance
    cfg.strictly_sequential  = false;  // this test only exercises alignment
    PulseConstraintChecker ck(cfg);

    std::vector<scheduling::Operation> ops = {
        mkPulse(0, 10), mkPulse(1, 10), mkPulse(2, 10)
    };
    auto sched = mkSched({{0, 0}, {1, 0}, {2, 1}});

    std::vector<AlignmentGroup> groups = { {100, {0, 1, 2}} };
    auto r = ck.validate(ops, sched, groups);

    // spread = 1000 ps, tolerance = 1000 ps -> boundary is inclusive
    // (violation only when spread > tolerance), so this passes.
    assert(r.alignment_ok);
    assert(r.overall_ok);
    std::cout << "[OK] alignment boundary: spread == tolerance passes.\n";
}

// ---------------------------------------------------------------------
// 3. Alignment: violation when spread > tolerance.
// ---------------------------------------------------------------------
static void test_align_violation() {
    PulseConstraintConfig cfg;
    cfg.channel_alignment_ps = 200;   // 0.2 ns

    PulseConstraintChecker ck(cfg);
    std::vector<scheduling::Operation> ops = {
        mkPulse(0, 10), mkPulse(1, 10), mkPulse(2, 10)
    };
    // Starts: 0 ns, 0 ns, 1 ns -> ps: 0, 0, 1000.  Spread 1000 > 200.
    auto sched = mkSched({{0, 0}, {1, 0}, {2, 1}});
    std::vector<AlignmentGroup> groups = { {100, {0, 1, 2}} };

    auto r = ck.validate(ops, sched, groups);
    assert(!r.alignment_ok);
    assert(r.alignment_violations.size() == 1);
    assert(r.alignment_violations[0].group_id == 100);
    assert(r.alignment_violations[0].spread_ps == 1000);
    assert(r.alignment_violations[0].member_op_ids.size() == 3);
    std::cout << "[OK] alignment violation detected: spread=1000 ps. "
              << r.alignment_violations[0].diagnostic << "\n";
}

// ---------------------------------------------------------------------
// 4. Alignment: enforce snaps the group.
// ---------------------------------------------------------------------
static void test_align_enforce() {
    PulseConstraintConfig cfg;
    cfg.channel_alignment_ps = 200;
    // Alignment and strict sequencing are in direct conflict: aligning
    // three pulses to the same start makes them overlap by construction.
    // This test exercises alignment enforcement, so disable sequencing.
    cfg.strictly_sequential  = false;
    PulseConstraintChecker ck(cfg);

    std::vector<scheduling::Operation> ops = {
        mkPulse(0, 10), mkPulse(1, 10), mkPulse(2, 10)
    };
    auto sched = mkSched({{0, 0}, {1, 0}, {2, 5}});   // 5000 ps spread
    std::vector<AlignmentGroup> groups = { {100, {0, 1, 2}} };

    auto er = ck.enforce(ops, sched, groups);
    assert(!er.before.alignment_ok);
    assert(er.after.alignment_ok);
    assert(er.alignments_snapped >= 1);
    assert(er.max_alignment_delta_ps == 5000);
    assert(er.start_times_ps.at(0) == 0);
    assert(er.start_times_ps.at(1) == 0);
    assert(er.start_times_ps.at(2) == 0);
    std::cout << "[OK] alignment enforced: snapped to earliest member.\n";
}

// ---------------------------------------------------------------------
// 5. Sequential: adjacent pulses do not overlap.
// ---------------------------------------------------------------------
static void test_seq_ok() {
    PulseConstraintChecker ck;
    std::vector<scheduling::Operation> ops = {
        mkPulse(0, 10), mkPulse(1, 10), mkPulse(2, 10)
    };
    // 0..10 ns, 10..20 ns, 20..30 ns.  No overlap.
    auto sched = mkSched({{0, 0}, {1, 10}, {2, 20}});
    auto r = ck.validate(ops, sched, {});
    assert(r.sequencing_ok);
    std::cout << "[OK] sequential: adjacent pulses pass.\n";
}

// ---------------------------------------------------------------------
// 6. Sequential: overlap detected.
// ---------------------------------------------------------------------
static void test_seq_violation() {
    PulseConstraintChecker ck;
    std::vector<scheduling::Operation> ops = {
        mkPulse(0, 10), mkPulse(1, 10)
    };
    // 0..10 ns and 5..15 ns overlap by 5 ns = 5000 ps.
    auto sched = mkSched({{0, 0}, {1, 5}});
    auto r = ck.validate(ops, sched, {});
    assert(!r.sequencing_ok);
    assert(r.sequencing_violations.size() == 1);
    assert(r.sequencing_violations[0].op_a == 0);
    assert(r.sequencing_violations[0].op_b == 1);
    assert(r.sequencing_violations[0].overlap_ps == 5000);
    std::cout << "[OK] sequencing violation: overlap=5000 ps. "
              << r.sequencing_violations[0].diagnostic << "\n";
}

// ---------------------------------------------------------------------
// 7. Sequential: enforce serialises pulses.
// ---------------------------------------------------------------------
static void test_seq_enforce() {
    PulseConstraintChecker ck;
    std::vector<scheduling::Operation> ops = {
        mkPulse(0, 10),   // 10 ns
        mkPulse(1, 5),    // 5 ns
        mkPulse(2, 3),    // 3 ns
    };
    // All start at 0 -> full overlap.
    auto sched = mkSched({{0, 0}, {1, 0}, {2, 0}});

    auto er = ck.enforce(ops, sched, {});
    assert(!er.before.sequencing_ok);
    assert(er.after.sequencing_ok);
    assert(er.sequence_shifts_applied >= 2);

    // Expected: 0 at 0, 1 at 10000 ps, 2 at 15000 ps.
    assert(er.start_times_ps.at(0) == 0);
    assert(er.start_times_ps.at(1) == 10000);
    assert(er.start_times_ps.at(2) == 15000);

    std::cout << "[OK] sequencing enforced: 0@0, 1@10000, 2@15000 ps.\n";
}

// ---------------------------------------------------------------------
// 8. Combined enforce: alignment + sequencing + dependency.
// ---------------------------------------------------------------------
static void test_combined_enforce() {
    // Alignment and strict sequencing conflict for ops 1 / 2: aligning
    // them to the same start makes them overlap by construction.  This
    // test exercises alignment + dependency together, so sequencing is
    // disabled.  (Strict sequencing is exercised in test_seq_enforce.)
    PulseConstraintConfig cfg;
    cfg.strictly_sequential = false;
    PulseConstraintChecker ck(cfg);

    // Op 0 (PULSE) writes at start 0, latency 10 ns.
    // Op 1 (PULSE) depends on op 0, wants to run in parallel with op 2.
    // Op 2 (PULSE) is an alignment peer of op 1.
    std::vector<scheduling::Operation> ops = {
        mkPulse(0, 10),
        mkPulse(1, 5, {0}),
        mkPulse(2, 5),
    };
    auto sched = mkSched({{0, 0}, {1, 0}, {2, 10}});
    std::vector<AlignmentGroup> groups = { {100, {1, 2}} };

    auto r = ck.validate(ops, sched, groups);
    assert(!r.alignment_ok);

    auto er = ck.enforce(ops, sched, groups);
    // After enforce: op 0 at 0, ops 1 & 2 aligned and after op 0 ends.
    assert(er.after.overall_ok);
    assert(er.after.alignment_ok);
    assert(er.start_times_ps.at(0) == 0);
    assert(er.start_times_ps.at(1) >= 10000);
    assert(er.start_times_ps.at(2) >= 10000);
    assert(er.start_times_ps.at(1) == er.start_times_ps.at(2));
    std::cout << "[OK] combined enforce: alignment + dependency hold.\n";
}

// ---------------------------------------------------------------------
// 9. Empty / trivial inputs.
// ---------------------------------------------------------------------
static void test_empty_and_trivial() {
    PulseConstraintChecker ck;

    // No ops, no groups.
    auto r = ck.validate({}, scheduling::Schedule{}, {});
    assert(r.overall_ok);

    // Single op.
    std::vector<scheduling::Operation> ops = { mkPulse(0, 10) };
    auto sched = mkSched({{0, 0}});
    r = ck.validate(ops, sched, {});
    assert(r.overall_ok);

    // Single-member alignment group: no spread to compute.
    std::vector<AlignmentGroup> groups = { {1, {0}} };
    r = ck.validate(ops, sched, groups);
    assert(r.overall_ok);

    std::cout << "[OK] empty / trivial inputs handled.\n";
}

// ---------------------------------------------------------------------
// 10. JSON export.
// ---------------------------------------------------------------------
static void test_json() {
    PulseConstraintChecker ck;
    std::vector<scheduling::Operation> ops = {
        mkPulse(0, 10), mkPulse(1, 10)
    };
    auto sched = mkSched({{0, 0}, {1, 5}});

    auto rep = ck.validate(ops, sched, {});
    auto j = ck.toJson(rep);
    assert(j["alignment_ok"] == true);
    assert(j["sequencing_ok"] == false);
    assert(j["sequencing_violations"].is_array());
    assert(j["sequencing_violations"].size() == 1);
    assert(j["sequencing_violations"][0]["overlap_ps"] == 5000);

    auto er = ck.enforce(ops, sched, {});
    auto ej = ck.toJson(er);
    assert(ej["sequence_shifts_applied"].is_number());
    assert(ej["before"]["sequencing_ok"] == false);
    assert(ej["after"]["sequencing_ok"] == true);
    std::cout << "[OK] JSON export shape correct for report + enforce result.\n";
}

// ---------------------------------------------------------------------
// 11. SV shape + Yosys synthesis.
// ---------------------------------------------------------------------
static void test_sv_shape() {
    auto sv = emitPulseTimingMonitorSV();
    assert(sv.find("module chronosynth_pulse_timing_monitor") != std::string::npos);
    assert(sv.find("TOL_PS = 32'd200")                       != std::string::npos);
    assert(sv.find("alignment_violation")                    != std::string::npos);
    assert(sv.find("sequencing_violation")                   != std::string::npos);
    assert(sv.find("max_alignment_spread_ps")                != std::string::npos);
    assert(sv.find("max_sequence_overlap_ps")                != std::string::npos);
    std::cout << "[OK] SV has required ports and constant.\n";
}

static void test_sv_yosys() {
    const std::string sv_path  = "/tmp/chronosynth_pulse_timing_monitor.sv";
    const std::string ys_path  = "/tmp/chronosynth_pulse_timing_monitor.ys";
    const std::string log_path = "/tmp/chronosynth_pulse_timing_monitor.log";

    { std::ofstream f(sv_path); f << emitPulseTimingMonitorSV(); }
    {
        std::ofstream f(ys_path);
        f << "read_verilog -sv " << sv_path << "\n";
        f << "hierarchy -top chronosynth_pulse_timing_monitor\n";
        f << "proc\n";
        f << "opt\n";
        f << "check\n";
    }

    const std::string cmd = std::string(YOSYS_BINARY_PATH) + " -s " + ys_path +
                            " > " + log_path + " 2>&1";
    const int rc = std::system(cmd.c_str());
    if (rc != 0) {
        std::ifstream log(log_path);
        std::cerr << "\n[Yosys] pulse timing monitor failed:\n"
                  << log.rdbuf() << "\n";
        std::cerr << "SV:\n" << emitPulseTimingMonitorSV() << "\n";
        std::abort();
    }
    std::cout << "[OK] Yosys synthesized chronosynth_pulse_timing_monitor cleanly.\n";
}

// ---------------------------------------------------------------------
// 12. Invalid ctor args.
// ---------------------------------------------------------------------
static void test_invalid_ctor() {
    auto expect_throw = [](auto fn) {
        bool threw = false;
        try { fn(); }
        catch (const std::invalid_argument&) { threw = true; }
        assert(threw);
    };
    expect_throw([]{
        PulseConstraintConfig c; c.channel_alignment_ps = 0;
        PulseConstraintChecker ck(c);
    });
    expect_throw([]{
        PulseConstraintConfig c; c.pulse_opcode = "";
        PulseConstraintChecker ck(c);
    });
    expect_throw([]{ (void)emitPulseTimingMonitorSV({}, ""); });
    expect_throw([]{
        PulseConstraintConfig c; c.channel_alignment_ps = 0;
        (void)emitPulseTimingMonitorSV(c);
    });
    std::cout << "[OK] invalid ctor args rejected.\n";
}

int main() {
    std::cout << "=== Task 38: jitter + alignment constraint enforcement ===\n";
    std::cout << "Yosys: " << YOSYS_BINARY_PATH << "\n\n";

    test_defaults();
    test_align_boundary_ok();
    test_align_violation();
    test_align_enforce();
    test_seq_ok();
    test_seq_violation();
    test_seq_enforce();
    test_combined_enforce();
    test_empty_and_trivial();
    test_json();
    test_sv_shape();
    test_sv_yosys();
    test_invalid_ctor();

    std::cout << "\nAll pulse-constraint tests passed.\n";
    return 0;
}
