#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include <mockturtle/networks/xag.hpp>
#include <mockturtle/views/topo_view.hpp>
#include <mockturtle/algorithms/simulation.hpp>
#include <kitty/constructors.hpp>

#include "chronosynth/backend/fpga_backend.h"
#include "chronosynth/control/pipeline_extractor.h"
#include "chronosynth/scheduling/scheduler.h"

using namespace chronosynth;
using namespace chronosynth::backend;

#ifndef YOSYS_BINARY_PATH
#error "YOSYS_BINARY_PATH must be defined by CMake"
#endif

// ---------------------------------------------------------------------
// Fixtures
// ---------------------------------------------------------------------
static mockturtle::xag_network buildSimpleXag() {
    mockturtle::xag_network xag;
    auto a = xag.create_pi();
    auto b = xag.create_pi();
    auto c = xag.create_pi();
    auto and1 = xag.create_and(a, b);
    auto xor1 = xag.create_xor(and1, c);
    xag.create_po(xor1);
    return xag;
}

static mockturtle::xag_network buildDeepXag() {
    mockturtle::xag_network xag;
    auto a = xag.create_pi();
    auto b = xag.create_pi();
    auto c = xag.create_pi();
    auto d = xag.create_pi();
    auto x1 = xag.create_xor(a, b);
    auto x2 = xag.create_xor(x1, c);
    auto x3 = xag.create_and(x2, d);
    xag.create_po(x3);
    return xag;
}

static std::vector<uint32_t> gateIndices(const mockturtle::xag_network& xag) {
    std::vector<uint32_t> out;
    mockturtle::topo_view topo{xag};
    topo.foreach_node([&](auto n) {
        if (xag.is_constant(n) || xag.is_pi(n)) return;
        out.push_back(static_cast<uint32_t>(xag.node_to_index(n)));
    });
    return out;
}

// ---------------------------------------------------------------------
// 1. Partitioning
// ---------------------------------------------------------------------
static void test_build_partitions() {
    auto xag = buildDeepXag();
    auto p = buildProgram(xag, /*gates_per_state=*/2,
                          /*budget_cycles=*/100, {}, "test_mod");

    assert(p.states.size() == 2);
    assert(p.states[0].gate_ids.size() == 2);
    assert(p.states[1].gate_ids.size() == 1);
    assert(p.states[0].budget_cycles == 100);
    assert(p.states[1].budget_cycles == 100);

    for (const auto& s : p.states)
        for (uint32_t g : s.gate_ids) {
            auto n = xag.index_to_node(g);
            assert(!xag.is_pi(n));
            assert(!xag.is_constant(n));
        }

    std::cout << "[OK] buildProgram: 3 gates -> 2 states.\n";
}

static void test_build_zero_gates() {
    mockturtle::xag_network xag;
    auto a = xag.create_pi();
    xag.create_po(a);

    auto p = buildProgram(xag);
    assert(p.states.size() == 1);
    assert(p.states[0].gate_ids.empty());
    std::cout << "[OK] gate-less XAG -> 1 empty state.\n";
}

// ---------------------------------------------------------------------
// 2. Validation
// ---------------------------------------------------------------------
static void test_validate_zero_budget_cycles() {
    auto xag = buildSimpleXag();
    auto p = buildProgram(xag);
    p.states[0].budget_cycles = 0;
    bool threw = false;
    try { validateProgram(p); }
    catch (const std::runtime_error& e) {
        threw = true;
        assert(std::string(e.what()).find("budget_cycles") != std::string::npos);
    }
    assert(threw);
    std::cout << "[OK] validate rejects budget_cycles == 0.\n";
}

static void test_validate_bad_index() {
    auto xag = buildSimpleXag();
    auto p = buildProgram(xag);
    p.states[0].gate_ids.push_back(9999);
    bool threw = false;
    try { validateProgram(p); }
    catch (const std::runtime_error& e) {
        threw = true;
        assert(std::string(e.what()).find("references gate") != std::string::npos);
    }
    assert(threw);
    std::cout << "[OK] validate rejects out-of-range gate index.\n";
}

static void test_validate_pi_as_gate() {
    auto xag = buildSimpleXag();
    auto p = buildProgram(xag);
    p.states[0].gate_ids.push_back(1);
    bool threw = false;
    try { validateProgram(p); }
    catch (const std::runtime_error& e) {
        threw = true;
        assert(std::string(e.what()).find("non-gate") != std::string::npos);
    }
    assert(threw);
    std::cout << "[OK] validate rejects PI used as gate.\n";
}

// ---------------------------------------------------------------------
// 3. Emission shape.  The arbiter signals now use the shared names
//    (req / grant / channel_busy / conflict_stall) so the body emitter
//    from channel_busy.cpp can be reused inline.
// ---------------------------------------------------------------------
static void test_emit_shape() {
    auto xag = buildSimpleXag();
    auto p = buildProgram(xag, 1, 200, {}, "backend_test");
    auto sv = emitFpgaVerilog(p);

    for (const char* needle : {
        "module backend_test",
        "input  logic         clk",
        "input  logic         op_ready",
        "output logic         done",
        "output logic         hard_fail",
        "NUM_STATES",
        "STATE_BUDGET_CYCLES_0",
        "cycle_count",
        "req[state_channel]",
        "channel_busy",
        "conflict_stall",
        "endmodule",
    }) {
        if (sv.find(needle) == std::string::npos) {
            std::cerr << "Missing: " << needle << "\nSV:\n" << sv << "\n";
            std::abort();
        }
    }

    auto count = [&](const std::string& needle) {
        std::size_t n = 0, pos = 0;
        while ((pos = sv.find(needle, pos)) != std::string::npos) {
            ++n; pos += needle.size();
        }
        return n;
    };
    assert(count("module ")  == 1);
    assert(count("endmodule") == 1);
    std::cout << "[OK] emission contains required identifiers.\n";
}

static void test_generate_backend_ok() {
    auto xag = buildSimpleXag();
    auto p = buildProgram(xag, 1, 100);
    auto r = generateBackend(p);
    assert(r.ok);
    assert(!r.verilog.empty());
    assert(r.diagnostic.empty());
    std::cout << "[OK] generateBackend ok ("
              << r.verilog.size() << " bytes).\n";
}

static void test_generate_backend_failure() {
    auto xag = buildSimpleXag();
    auto p = buildProgram(xag);
    p.states[0].budget_cycles = 0;
    auto r = generateBackend(p);
    assert(!r.ok);
    assert(r.verilog.empty());
    assert(r.diagnostic.find("budget_cycles") != std::string::npos);
    std::cout << "[OK] generateBackend captures failure.\n";
}

static void test_invalid_args() {
    auto xag = buildSimpleXag();
    auto expect_throw = [&](auto fn) {
        bool threw = false;
        try { fn(); }
        catch (const std::invalid_argument&) { threw = true; }
        assert(threw);
    };
    expect_throw([&]{ (void)buildProgram(xag, 0, 100); });
    expect_throw([&]{ (void)buildProgram(xag, 4, 0); });
    std::cout << "[OK] buildProgram rejects zero args.\n";
}

static void test_too_many_states_than_channels() {
    // 8 states but only 4 arbiter channels -> must refuse to emit.
    auto xag = buildDeepXag();
    BackendConfig cfg;
    cfg.num_arb_channels = 2;   // 3 gates -> 3 states with gates_per_state=1
    auto p = buildProgram(xag, /*gates_per_state=*/1,
                          /*budget_cycles=*/100, cfg);
    assert(p.states.size() == 3);
    bool threw = false;
    try { (void)emitFpgaVerilog(p); }
    catch (const std::invalid_argument& e) {
        threw = true;
        assert(std::string(e.what()).find("alias") != std::string::npos);
    }
    assert(threw);
    std::cout << "[OK] emitFpgaVerilog refuses N_states > N_channels.\n";
}

// ---------------------------------------------------------------------
// 4. Functional equivalence
// ---------------------------------------------------------------------
static void test_functional_equivalence() {
    auto xag = buildDeepXag();
    auto p = buildProgram(xag, 2, 100);

    const uint32_t n = xag.num_pis();
    const uint64_t total = 1ull << n;

    mockturtle::default_simulator<kitty::dynamic_truth_table> sim(n);
    auto sim_result = mockturtle::simulate<kitty::dynamic_truth_table>(xag, sim);

    for (uint64_t mask = 0; mask < total; ++mask) {
        std::vector<bool> pi(n);
        for (uint32_t i = 0; i < n; ++i)
            pi[i] = ((mask >> i) & 1ull) != 0;

        bool expected = kitty::get_bit(sim_result[0], static_cast<uint32_t>(mask));
        bool got      = evaluateProgram(p, pi);

        if (expected != got) {
            std::cerr << "Mismatch at mask=" << mask
                      << " expected=" << expected
                      << " got=" << got << "\n";
            std::abort();
        }
    }
    std::cout << "[OK] functional equivalence over "
              << total << " patterns.\n";
}

// ---------------------------------------------------------------------
// 5. Yosys synthesis
// ---------------------------------------------------------------------
static void test_yosys_synthesis() {
    auto xag = buildSimpleXag();
    auto p   = buildProgram(xag, 1, 200, {}, "chronosynth_backend_test");
    auto sv  = emitFpgaVerilog(p);

    const std::string sv_path  = "/tmp/chronosynth_backend_test.sv";
    const std::string ys_path  = "/tmp/chronosynth_backend_test.ys";
    const std::string log_path = "/tmp/chronosynth_backend_test.log";

    { std::ofstream f(sv_path); f << sv; }
    {
        std::ofstream f(ys_path);
        f << "read_verilog -sv " << sv_path << "\n";
        f << "hierarchy -top chronosynth_backend_test\n";
        f << "proc\n";
        f << "opt\n";
        f << "abc -lut 6\n";
        f << "opt\n";
        f << "check\n";
    }

    const std::string cmd =
        std::string(YOSYS_BINARY_PATH) + " -s " + ys_path +
        " > " + log_path + " 2>&1";
    const int rc = std::system(cmd.c_str());
    if (rc != 0) {
        std::ifstream log(log_path);
        std::cerr << "\n[Yosys] FPGA backend synthesis failed:\n"
                  << log.rdbuf() << "\n";
        std::cerr << "SV:\n" << sv << "\n";
        std::abort();
    }
    std::cout << "[OK] Yosys synthesized (with abc -lut 6) cleanly.\n";
}

// ---------------------------------------------------------------------
// 6. PipelineExtractor integration
//
//    Budget per state is now derived from the *pipeline stage delay*
//    converted to cycles via cfg.clock_period_ns (default 1, so ns==cycles).
//    Op_ids are populated only on sub_stage 0 of a split wavefront, so
//    each gate lands in exactly one FSM state.
// ---------------------------------------------------------------------
static void test_pipeline_derived_budgets() {
    auto xag = buildDeepXag();
    auto gates = gateIndices(xag);

    std::vector<scheduling::Operation> ops;
    for (uint32_t i = 0; i < gates.size(); ++i) {
        scheduling::Operation op;
        op.id         = i;
        op.latency_ns = 40;
        op.resource   = "r";
        ops.push_back(op);
    }

    scheduling::Schedule sched;
    sched.feasible = true;
    sched.start_times[0] = 0;
    sched.start_times[1] = 0;
    sched.start_times[2] = 100;

    control::PipelineExtractor ex(100);
    auto design = ex.extract(ops, sched);
    assert(design.stages.size() >= 2);

    std::unordered_map<uint64_t, std::vector<uint32_t>> map;
    for (uint32_t i = 0; i < gates.size(); ++i)
        map[i] = { gates[i] };

    BackendConfig cfg;   // clock_period_ns == 1
    auto p = buildProgramFromPipeline(xag, design, map, cfg, "pipeline_mod");
    assert(p.states.size() >= design.stages.size());

    for (std::size_t i = 0; i < design.stages.size(); ++i) {
        const uint32_t expected = (design.stages[i].stage_delay_ns == 0)
            ? 1u
            : static_cast<uint32_t>(
                  (design.stages[i].stage_delay_ns + cfg.clock_period_ns - 1)
                  / cfg.clock_period_ns);
        assert(p.states[i].budget_cycles == expected);
    }

    std::set<uint32_t> seen;
    for (const auto& s : p.states)
        for (uint32_t g : s.gate_ids)
            assert(seen.insert(g).second);

    std::cout << "[OK] pipeline-derived budgets: "
              << design.stages.size() << " stages -> "
              << p.states.size() << " states.\n";
}

static void test_pipeline_emission_ok() {
    auto xag = buildDeepXag();
    auto gates = gateIndices(xag);

    std::vector<scheduling::Operation> ops;
    for (uint32_t i = 0; i < gates.size(); ++i) {
        scheduling::Operation op;
        op.id         = i;
        op.latency_ns = 40;
        op.resource   = "r";
        ops.push_back(op);
    }

    scheduling::Schedule sched;
    sched.feasible = true;
    for (uint32_t i = 0; i < ops.size(); ++i)
        sched.start_times[i] = (i < 2 ? 0 : 100);

    control::PipelineExtractor ex(100);
    auto design = ex.extract(ops, sched);

    std::unordered_map<uint64_t, std::vector<uint32_t>> map;
    for (uint32_t i = 0; i < gates.size(); ++i)
        map[i] = { gates[i] };

    auto p = buildProgramFromPipeline(xag, design, map, {}, "pipeline_emit");
    auto r = generateBackend(p);
    assert(r.ok);
    assert(r.verilog.find("module pipeline_emit") != std::string::npos);

    const uint32_t n = xag.num_pis();
    for (uint64_t mask = 0; mask < (1ull << n); ++mask) {
        std::vector<bool> pi(n);
        for (uint32_t i = 0; i < n; ++i)
            pi[i] = ((mask >> i) & 1ull) != 0;
        (void)evaluateProgram(p, pi);
    }

    std::cout << "[OK] pipeline-derived program emits and evaluates cleanly.\n";
}

// ---------------------------------------------------------------------
int main() {
    std::cout << "=== Task 39: FPGA backend tests ===\n";
    std::cout << "Yosys: " << YOSYS_BINARY_PATH << "\n\n";

    test_build_partitions();
    test_build_zero_gates();
    test_validate_zero_budget_cycles();
    test_validate_bad_index();
    test_validate_pi_as_gate();
    test_emit_shape();
    test_generate_backend_ok();
    test_generate_backend_failure();
    test_invalid_args();
    test_too_many_states_than_channels();
    test_functional_equivalence();
    test_yosys_synthesis();
    test_pipeline_derived_budgets();
    test_pipeline_emission_ok();

    std::cout << "\nAll FPGA backend tests passed.\n";
    return 0;
}
