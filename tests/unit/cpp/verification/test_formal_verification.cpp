#include <cassert>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "chronosynth/verification/formal_verification.h"
#include "chronosynth/control/hazard_detector.h"
#include "chronosynth/scheduling/scheduler.h"

using namespace chronosynth;
using namespace chronosynth::verification;
using namespace chronosynth::control;

#ifndef YOSYS_BINARY_PATH
#error "YOSYS_BINARY_PATH must be defined by CMake (or on the command line)"
#endif

// ---------------------------------------------------------------------
// Helpers.
// ---------------------------------------------------------------------
static scheduling::Operation mkOp(uint64_t id, uint64_t lat,
                                  const std::vector<uint64_t>& preds = {},
                                  std::vector<std::string> reads = {},
                                  std::vector<std::string> writes = {})
{
    scheduling::Operation op;
    op.id           = id;
    op.latency_ns   = lat;
    op.resource     = "r" + std::to_string(id);
    op.predecessors = preds;
    op.opcode       = "DIGITAL";
    op.reads        = std::move(reads);
    op.writes       = std::move(writes);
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

static FormalConfig defaultCfg() {
    FormalConfig cfg;
    cfg.yosys_binary  = YOSYS_BINARY_PATH;
    cfg.require_yosys = true;
    return cfg;
}

// ---------------------------------------------------------------------
// Yosys prerequisite tests.
// ---------------------------------------------------------------------
static void test_yosys_available() {
    const bool ok = FormalVerifier::isYosysAvailable(YOSYS_BINARY_PATH);
    if (!ok) {
        std::cerr << "FATAL: Yosys was mandatory at cmake configure time but "
                  << "is not runnable now from '" << YOSYS_BINARY_PATH << "'.\n";
        std::abort();
    }
    const std::string v = FormalVerifier::yosysVersion(YOSYS_BINARY_PATH);
    assert(!v.empty());
    std::cout << "[OK] Yosys available: " << v << "\n";
}

static void test_ctor_requires_yosys() {
    FormalConfig cfg;
    cfg.yosys_binary  = "/definitely/not/yosys";
    cfg.require_yosys = true;
    bool threw = false;
    try { FormalVerifier fv(cfg); }
    catch (const std::runtime_error& e) {
        threw = true;
        assert(std::string(e.what()).find("Yosys is required") != std::string::npos);
    }
    assert(threw);
    std::cout << "[OK] ctor throws when Yosys required but missing.\n";
}

// ---------------------------------------------------------------------
// 1. max_latency.
// ---------------------------------------------------------------------
static void test_max_latency_pass() {
    std::vector<scheduling::Operation> ops = {
        mkOp(0, 30),
        mkOp(1, 40, {0}),
        mkOp(2, 50, {1}),
    };
    auto sched = mkSched({{0, 0}, {1, 30}, {2, 70}});

    FormalVerifier fv(defaultCfg());
    auto rep = fv.checkProperties(ops, sched);

    const auto* p = rep.find("max_latency");
    assert(p && p->status == PropertyStatus::PASS);
    std::cout << "[OK] max_latency PASS: " << p->diagnostic << "\n";
}

static void test_max_latency_fail() {
    std::vector<scheduling::Operation> ops = {
        mkOp(0, 300),
        mkOp(1, 300, {0}),
    };
    auto sched = mkSched({{0, 0}, {1, 300}});

    FormalConfig cfg = defaultCfg();
    cfg.max_latency_ns = 400;
    FormalVerifier fv(cfg);
    auto rep = fv.checkProperties(ops, sched);

    const auto* p = rep.find("max_latency");
    assert(p && p->status == PropertyStatus::FAIL);
    std::cout << "[OK] max_latency FAIL: " << p->diagnostic << "\n";
}

// ---------------------------------------------------------------------
// 2. deadlock_freedom.
// ---------------------------------------------------------------------
static void test_deadlock_pass() {
    std::vector<scheduling::Operation> ops = {
        mkOp(0, 10),
        mkOp(1, 10, {0}),
        mkOp(2, 10, {0, 1}),
    };
    auto sched = mkSched({{0, 0}, {1, 10}, {2, 20}});

    FormalVerifier fv(defaultCfg());
    auto rep = fv.checkProperties(ops, sched);
    const auto* p = rep.find("deadlock_freedom");
    assert(p && p->status == PropertyStatus::PASS);
    std::cout << "[OK] deadlock_freedom PASS.\n";
}

static void test_deadlock_cycle() {
    std::vector<scheduling::Operation> ops = {
        mkOp(0, 10, {1}),
        mkOp(1, 10, {0}),
    };
    auto sched = mkSched({{0, 0}, {1, 10}});

    FormalVerifier fv(defaultCfg());
    auto rep = fv.checkProperties(ops, sched);
    const auto* p = rep.find("deadlock_freedom");
    assert(p && p->status == PropertyStatus::FAIL);
    std::cout << "[OK] deadlock_freedom FAIL on cycle.\n";
}

static void test_deadlock_unknown_pred() {
    std::vector<scheduling::Operation> ops = {
        mkOp(0, 10),
        mkOp(1, 10, {99}),
    };
    auto sched = mkSched({{0, 0}, {1, 10}});

    FormalVerifier fv(defaultCfg());
    auto rep = fv.checkProperties(ops, sched);
    const auto* p = rep.find("deadlock_freedom");
    assert(p && p->status == PropertyStatus::FAIL);
    std::cout << "[OK] deadlock_freedom FAIL on unknown predecessor.\n";
}

// ---------------------------------------------------------------------
// 3. hazard_freedom.
// ---------------------------------------------------------------------
static void test_hazard_freedom_skipped() {
    std::vector<scheduling::Operation> ops = { mkOp(0, 10) };
    auto sched = mkSched({{0, 0}});

    FormalVerifier fv(defaultCfg());
    auto rep = fv.checkProperties(ops, sched, nullptr);
    const auto* p = rep.find("hazard_freedom");
    assert(p && p->status == PropertyStatus::SKIPPED);
    std::cout << "[OK] hazard_freedom SKIPPED when no report.\n";
}

static void test_hazard_freedom_pass() {
    control::HazardReport rep;
    rep.raw_count = 1;
    rep.hazards.push_back(
        control::Hazard{ control::HazardType::RAW, 0, 1, "r0", "", 1, "test" });
    control::Resolution res;
    res.hazard_type        = control::HazardType::RAW;
    res.kind               = control::ResolutionKind::Forward;
    res.producer           = 0;
    res.consumer           = 1;
    res.register_name      = "r0";
    res.forward_from_stage = 0;
    res.forward_to_stage   = 1;
    rep.resolutions.push_back(res);

    std::vector<scheduling::Operation> ops = {
        mkOp(0, 10, {}, {}, {"r0"}),
        mkOp(1, 10, {0}, {"r0"}, {}),
    };
    auto sched = mkSched({{0, 0}, {1, 10}});

    FormalVerifier fv(defaultCfg());
    auto report = fv.checkProperties(ops, sched, &rep);
    const auto* p = report.find("hazard_freedom");
    assert(p && p->status == PropertyStatus::PASS);
    std::cout << "[OK] hazard_freedom PASS with resolution coverage.\n";
}

static void test_hazard_freedom_none() {
    control::HazardReport rep;
    rep.hazards.push_back(
        control::Hazard{ control::HazardType::RAW, 0, 1, "r0", "", 1, "" });
    control::Resolution res;
    res.hazard_type = control::HazardType::RAW;
    res.kind        = control::ResolutionKind::None;
    rep.resolutions.push_back(res);

    std::vector<scheduling::Operation> ops = {
        mkOp(0, 10, {}, {}, {"r0"}),
        mkOp(1, 10, {0}, {"r0"}, {}),
    };
    auto sched = mkSched({{0, 0}, {1, 10}});

    FormalVerifier fv(defaultCfg());
    auto report = fv.checkProperties(ops, sched, &rep);
    const auto* p = report.find("hazard_freedom");
    assert(p && p->status == PropertyStatus::FAIL);
    std::cout << "[OK] hazard_freedom FAIL on None resolution.\n";
}

// ---------------------------------------------------------------------
// 4. forwarding_correctness.
// ---------------------------------------------------------------------
static void test_forwarding_pass() {
    control::HazardReport rep;
    control::Resolution r1;
    r1.kind = control::ResolutionKind::Forward;
    r1.register_name      = "r0";
    r1.forward_from_stage = 0;
    r1.forward_to_stage   = 1;
    rep.resolutions.push_back(r1);

    std::vector<scheduling::Operation> ops = { mkOp(0, 10), mkOp(1, 10, {0}) };
    auto sched = mkSched({{0, 0}, {1, 10}});

    FormalVerifier fv(defaultCfg());
    auto report = fv.checkProperties(ops, sched, &rep);
    const auto* p = report.find("forwarding_correctness");
    assert(p && p->status == PropertyStatus::PASS);
    std::cout << "[OK] forwarding_correctness PASS.\n";
}

static void test_forwarding_fail() {
    control::HazardReport rep;
    control::Resolution r1;
    r1.kind = control::ResolutionKind::Forward;
    r1.register_name      = "r0";
    r1.forward_from_stage = 5;
    r1.forward_to_stage   = 2;
    rep.resolutions.push_back(r1);

    std::vector<scheduling::Operation> ops = { mkOp(0, 10), mkOp(1, 10, {0}) };
    auto sched = mkSched({{0, 0}, {1, 10}});

    FormalVerifier fv(defaultCfg());
    auto report = fv.checkProperties(ops, sched, &rep);
    const auto* p = report.find("forwarding_correctness");
    assert(p && p->status == PropertyStatus::FAIL);
    std::cout << "[OK] forwarding_correctness FAIL: " << p->diagnostic << "\n";
}

// ---------------------------------------------------------------------
// 5. in_order_completion.
// ---------------------------------------------------------------------
static void test_inorder_pass() {
    std::vector<scheduling::Operation> ops = {
        mkOp(0, 50, {}, {}, {"r0"}),
        mkOp(1, 50, {0}, {}, {"r0"}),
    };
    auto sched = mkSched({{0, 0}, {1, 200}});

    FormalVerifier fv(defaultCfg());
    auto report = fv.checkProperties(ops, sched);
    const auto* p = report.find("in_order_completion");
    assert(p && p->status == PropertyStatus::PASS);
    std::cout << "[OK] in_order_completion PASS.\n";
}

static void test_inorder_fail_waw() {
    std::vector<scheduling::Operation> ops = {
        mkOp(0, 250, {}, {}, {"r0"}),
        mkOp(1,  50, {}, {}, {"r0"}),
    };
    auto sched = mkSched({{0, 0}, {1, 0}});

    FormalVerifier fv(defaultCfg());
    auto report = fv.checkProperties(ops, sched);
    const auto* p = report.find("in_order_completion");
    assert(p && p->status == PropertyStatus::FAIL);
    std::cout << "[OK] in_order_completion FAIL on WAW: " << p->diagnostic << "\n";
}

static void test_inorder_missing_start() {
    std::vector<scheduling::Operation> ops = {
        mkOp(0, 50, {}, {}, {"r0"}),
        mkOp(1, 50, {0}, {}, {"r0"}),
    };
    auto sched = mkSched({{0, 0}});

    FormalVerifier fv(defaultCfg());
    auto report = fv.checkProperties(ops, sched);
    const auto* p = report.find("in_order_completion");
    assert(p && p->status == PropertyStatus::FAIL);
    std::cout << "[OK] in_order_completion FAIL on missing start time.\n";
}

// ---------------------------------------------------------------------
// 6. Aggregation & JSON.
// ---------------------------------------------------------------------
static void test_aggregation() {
    std::vector<scheduling::Operation> ops = {
        mkOp(0, 50, {}, {}, {"r0"}),
        mkOp(1, 50, {0}, {"r0"}, {"r1"}),
    };
    auto sched = mkSched({{0, 0}, {1, 50}});

    FormalVerifier fv(defaultCfg());
    auto report = fv.checkProperties(ops, sched);
    assert(report.passed + report.failed + report.skipped == 5);
    assert(report.failed == 0);
    std::cout << "[OK] aggregation: " << report.passed << " pass, "
              << report.failed << " fail, "
              << report.skipped << " skipped.\n";
}

static void test_json() {
    std::vector<scheduling::Operation> ops = { mkOp(0, 50) };
    auto sched = mkSched({{0, 0}});

    FormalVerifier fv(defaultCfg());
    auto report = fv.checkProperties(ops, sched);
    auto j = fv.toJson(report);

    assert(j.contains("passed"));
    assert(j.contains("failed"));
    assert(j.contains("skipped"));
    assert(j.contains("properties"));
    assert(j["properties"].is_array());
    assert(j["properties"].size() == 5);
    assert(j.contains("equiv"));
    bool found = false;
    for (const auto& p : j["properties"])
        if (p["name"] == "max_latency") found = true;
    assert(found);
    std::cout << "[OK] JSON export has all properties + equiv key.\n";
}

// ---------------------------------------------------------------------
// 7. Real Yosys equivalence: identical designs -> PASS.
// ---------------------------------------------------------------------
static void writeAndSV(const std::string& path, const std::string& mod)
{
    std::ofstream f(path);
    f << "module " << mod << " (input logic a, b, output logic y);\n";
    f << "  assign y = a & b;\n";
    f << "endmodule\n";
}

static void test_yosys_equiv_identical() {
    const std::string dut    = "/tmp/chronosynth_dut.sv";
    const std::string golden = "/tmp/chronosynth_golden.sv";
    writeAndSV(dut,    "dut_and");
    writeAndSV(golden, "golden_and");

    FormalVerifier fv(defaultCfg());
    auto r = fv.runEquivSimple(dut, golden, "dut_and", "golden_and");
    assert(r.status == PropertyStatus::PASS);
    assert(r.exit_code == 0);
    std::cout << "[OK] Yosys equiv PASS: identical RTL proven equivalent.\n";
}

// ---------------------------------------------------------------------
// 8. Real Yosys equivalence: different designs -> FAIL.
// ---------------------------------------------------------------------
static void test_yosys_equiv_mismatch() {
    const std::string dut    = "/tmp/chronosynth_dut_bad.sv";
    const std::string golden = "/tmp/chronosynth_golden_ok.sv";
    {
        std::ofstream f(dut);
        f << "module dut_or (input logic a, b, output logic y);\n";
        f << "  assign y = a | b;\n";
        f << "endmodule\n";
    }
    {
        std::ofstream f(golden);
        f << "module golden_and (input logic a, b, output logic y);\n";
        f << "  assign y = a & b;\n";
        f << "endmodule\n";
    }

    FormalVerifier fv(defaultCfg());
    auto r = fv.runEquivSimple(dut, golden, "dut_or", "golden_and");
    assert(r.status == PropertyStatus::FAIL);
    assert(r.exit_code != 0);
    // Yosys phrasing varies between versions: older releases print
    // "Equivalence check failed", newer ones print "unproven $equiv
    // cells" (or a close variant).  Accept any of them.
    const bool said_fail =
        r.stdout_text.find("Equivalence check failed") != std::string::npos ||
        r.stderr_text.find("Equivalence check failed") != std::string::npos ||
        r.stdout_text.find("unproven")                  != std::string::npos ||
        r.stderr_text.find("unproven")                  != std::string::npos;
    assert(said_fail);
    std::cout << "[OK] Yosys equiv FAIL: differing RTL correctly rejected.\n";
}

// ---------------------------------------------------------------------
// 9. Yosys equivalence on a 2-bit adder.
// ---------------------------------------------------------------------
static void test_yosys_equiv_adder() {
    const std::string dut = "/tmp/chronosynth_dut_adder.sv";
    const std::string golden = "/tmp/chronosynth_golden_adder.sv";

    {
        std::ofstream f(dut);
        f << "module dut_add (input logic [1:0] a, b, output logic [2:0] y);\n";
        f << "  assign y = {1'b0, a} + {1'b0, b};\n";
        f << "endmodule\n";
    }
    {
        std::ofstream f(golden);
        f << "module golden_add (input logic [1:0] a, b, output logic [2:0] y);\n";
        f << "  logic [2:0] a_ext, b_ext;\n";
        f << "  assign a_ext = {1'b0, a};\n";
        f << "  assign b_ext = {1'b0, b};\n";
        f << "  assign y = a_ext + b_ext;\n";
        f << "endmodule\n";
    }

    FormalVerifier fv(defaultCfg());
    auto r = fv.runEquivSimple(dut, golden, "dut_add", "golden_add");
    assert(r.status == PropertyStatus::PASS);
    std::cout << "[OK] Yosys equiv PASS: 2-bit adder variants equivalent.\n";
}

// ---------------------------------------------------------------------
// 10. Empty input.
// ---------------------------------------------------------------------
static void test_empty() {
    FormalVerifier fv(defaultCfg());
    auto report = fv.checkProperties({}, scheduling::Schedule{});
    assert(report.failed == 0);
    std::cout << "[OK] empty input handled.\n";
}

// ---------------------------------------------------------------------
// 11. Invalid config.
// ---------------------------------------------------------------------
static void test_invalid_config() {
    auto expect_throw = [](FormalConfig c) {
        bool threw = false;
        try { FormalVerifier fv(c); }
        catch (const std::exception&) { threw = true; }
        assert(threw);
    };
    expect_throw(FormalConfig{0, 1000, YOSYS_BINARY_PATH});
    expect_throw(FormalConfig{100, 0, YOSYS_BINARY_PATH});
    { FormalConfig c = defaultCfg(); c.yosys_binary = "";  expect_throw(c); }
    { FormalConfig c = defaultCfg(); c.work_dir = "";      expect_throw(c); }
    std::cout << "[OK] invalid config rejected.\n";
}

int main() {
    std::cout << "=== Task 34: formal verification tests (Yosys required) ===\n";
    test_yosys_available();
    test_ctor_requires_yosys();
    test_max_latency_pass();
    test_max_latency_fail();
    test_deadlock_pass();
    test_deadlock_cycle();
    test_deadlock_unknown_pred();
    test_hazard_freedom_skipped();
    test_hazard_freedom_pass();
    test_hazard_freedom_none();
    test_forwarding_pass();
    test_forwarding_fail();
    test_inorder_pass();
    test_inorder_fail_waw();
    test_inorder_missing_start();
    test_aggregation();
    test_json();
    test_yosys_equiv_identical();
    test_yosys_equiv_mismatch();
    test_yosys_equiv_adder();
    test_empty();
    test_invalid_config();
    std::cout << "\nAll formal-verification tests passed.\n";
    return 0;
}
