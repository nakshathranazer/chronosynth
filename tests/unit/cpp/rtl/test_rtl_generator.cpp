#include <algorithm>
#include <cassert>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "chronosynth/rtl/rtl_generator.h"
#include "chronosynth/control/hazard_detector.h"
#include "chronosynth/scheduling/scheduler.h"

using namespace chronosynth;
using namespace chronosynth::rtl;
using namespace chronosynth::control;

// ---------------------------------------------------------------------
// Structural helpers: strip comments and string literals, then count
// tokens.  Used to verify balanced begin/end, module/endmodule, etc.
// ---------------------------------------------------------------------
static std::string stripCommentsAndStrings(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    bool in_line_comment = false;
    bool in_block_comment = false;
    bool in_string = false;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        char n = (i + 1 < s.size()) ? s[i + 1] : '\0';
        if (in_line_comment) {
            if (c == '\n') { in_line_comment = false; out += c; }
            continue;
        }
        if (in_block_comment) {
            if (c == '*' && n == '/') { in_block_comment = false; ++i; }
            continue;
        }
        if (in_string) {
            if (c == '"') in_string = false;
            continue;
        }
        if (c == '/' && n == '/') { in_line_comment = true; ++i; continue; }
        if (c == '/' && n == '*') { in_block_comment = true; ++i; continue; }
        if (c == '"') { in_string = true; continue; }
        out += c;
    }
    return out;
}

static size_t countWord(const std::string& s, const std::string& word) {
    size_t n = 0;
    size_t pos = 0;
    while ((pos = s.find(word, pos)) != std::string::npos) {
        bool left_ok = (pos == 0) ||
            !(std::isalnum(static_cast<unsigned char>(s[pos-1])) || s[pos-1] == '_');
        size_t end = pos + word.size();
        bool right_ok = (end >= s.size()) ||
            !(std::isalnum(static_cast<unsigned char>(s[end])) || s[end] == '_');
        if (left_ok && right_ok) ++n;
        pos = end;
    }
    return n;
}

static bool contains(const std::string& s, const std::string& needle) {
    return s.find(needle) != std::string::npos;
}

// ---------------------------------------------------------------------
// Test 1: generator emits all required module names.
// ---------------------------------------------------------------------
static void test_all_modules_present() {
    RTLGenerator gen;
    auto sv = gen.generate();

    assert(contains(sv, "module chronosynth_core"));
    assert(contains(sv, "module chronosynth_if_stage"));
    assert(contains(sv, "module chronosynth_id_stage"));
    assert(contains(sv, "module chronosynth_ex_stage"));
    assert(contains(sv, "module chronosynth_mem_stage"));
    assert(contains(sv, "module chronosynth_wb_stage"));
    assert(contains(sv, "module chronosynth_hazard_unit"));
    assert(contains(sv, "module chronosynth_forwarding_unit"));
    assert(contains(sv, "module chronosynth_resource_arbiter"));
    assert(contains(sv, "module chronosynth_timing_monitor"));

    std::cout << "[OK] all 10 modules emitted (core + 5 stages + 4 support units).\n";
}

// ---------------------------------------------------------------------
// Test 2: balanced begin/end and module/endmodule.
// ---------------------------------------------------------------------
static void test_balanced_tokens() {
    RTLGenerator gen;
    auto sv = stripCommentsAndStrings(gen.generate());

    const size_t begins     = countWord(sv, "begin");
    const size_t ends       = countWord(sv, "end");
    const size_t module_    = countWord(sv, "module");
    const size_t endmodule  = countWord(sv, "endmodule");

    assert(begins    == ends);
    assert(module_   == endmodule);

    // 10 modules total.
    assert(module_ == 10);

    std::cout << "[OK] balanced tokens: begin==" << begins
              << ", end==" << ends
              << ", module==" << module_
              << ", endmodule==" << endmodule << ".\n";
}

// ---------------------------------------------------------------------
// Test 3: five named pipeline stages appear in the top module.
// ---------------------------------------------------------------------
static void test_five_stages() {
    RTLGenerator gen;
    auto sv = gen.generate();

    // Case-insensitive scan for stage keywords.
    std::string lower = sv;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return std::tolower(c); });

    for (const char* kw : {"fetch", "decode", "execute", "memory", "writeback"}) {
        assert(contains(lower, kw));
    }
    // And stage module names with the standard abbreviations.
    for (const char* mod : {"if_stage", "id_stage", "ex_stage",
                            "mem_stage", "wb_stage"}) {
        assert(contains(sv, mod));
    }
    std::cout << "[OK] five pipeline stages named and instantiated.\n";
}

// ---------------------------------------------------------------------
// Test 4: hazard report drives stall logic and forwarding comments.
// ---------------------------------------------------------------------
static void test_hazard_report_drives_output() {
    // Build a schedule with one RAW-forwardable and one structural hazard
    // (same resource, same stage) so the report has ≥ 1 Stall + ≥ 1 Forward.
    std::vector<scheduling::Operation> ops = {
        {0, 100, "mul", std::nullopt, std::nullopt, std::nullopt, {},  "DIGITAL"},
        {1, 100, "alu", std::nullopt, std::nullopt, std::nullopt, {0}, "DIGITAL"},
        {2, 100, "alu", std::nullopt, std::nullopt, std::nullopt, {},  "DIGITAL"},
    };
    ops[0].reads  = {};
    ops[0].writes = {"r0"};
    ops[1].reads  = {"r0"};
    ops[1].writes = {"r1"};
    ops[2].reads  = {};
    ops[2].writes = {"r2"};

    scheduling::Schedule sched;
    sched.feasible = true;
    // Producer issue 0, wb 0; consumer issue 1 -> gap = 1 -> Forward.
    // Op1 and Op2 both issue at stage 0 on "alu"?  No: different stages
    // here.  We want ONE stall on top of the forward, so put op2 at same
    // stage as op1 with the same "alu" resource.
    sched.start_times[0] = 0;     // stage 0
    sched.start_times[1] = 100;   // stage 1
    sched.start_times[2] = 100;   // stage 1 -> structural vs op1 on "alu"

    HazardDetector hd(/*T=*/100);
    auto report = hd.analyze(ops, sched);

    assert(report.raw_count >= 1);
    assert(report.structural_count >= 1);

    // Reassign op2 resource to "alu" to force structural hazard.
    ops[2].resource = "alu";
    report = hd.analyze(ops, sched);
    assert(report.structural_count >= 1);

    RTLGenerator gen;
    auto sv = gen.generate(&report);

    // Hazard unit comment should mention stall count.
    assert(contains(sv, "Generated from HazardReport"));
    assert(contains(sv, "stall hazards"));
    assert(contains(sv, "control hazards"));

    // Forwarding unit should have at least one "forward '" comment line.
    assert(contains(sv, "forward '"));

    std::cout << "[OK] hazard report drives output: raw=" << report.raw_count
              << ", structural=" << report.structural_count
              << ", stalls=" << report.resolutions.size() << ".\n";
}

// ---------------------------------------------------------------------
// Test 5: forwarding unit contains the 2-bit mux selectors.
// ---------------------------------------------------------------------
static void test_forwarding_unit_muxes() {
    RTLGenerator gen;
    auto sv = gen.generate();

    assert(contains(sv, "fwd_a_sel"));
    assert(contains(sv, "fwd_b_sel"));
    // Priority: EX/MEM beats MEM/WB -> 2'b10 first.
    size_t pos_ex_mem = sv.find("fwd_a_sel = 2'b10");
    size_t pos_mem_wb = sv.find("fwd_a_sel = 2'b01");
    assert(pos_ex_mem != std::string::npos);
    assert(pos_mem_wb != std::string::npos);
    assert(pos_ex_mem < pos_mem_wb);
    std::cout << "[OK] forwarding unit emits EX/MEM-then-MEM/WB priority muxes.\n";
}

// ---------------------------------------------------------------------
// Test 6: resource arbiter has round-robin structure.
// ---------------------------------------------------------------------
static void test_resource_arbiter() {
    RTLGenerator gen;
    auto sv = gen.generate();

    assert(contains(sv, "NUM_CHANNELS"));
    assert(contains(sv, "round-robin"));
    assert(contains(sv, "rr_ptr"));
    assert(contains(sv, "grant"));
    assert(contains(sv, "owner"));
    std::cout << "[OK] resource arbiter: NUM_CHANNELS, rr_ptr, grant/owner present.\n";
}

// ---------------------------------------------------------------------
// Test 7: timing monitor has per-stage counters and violation flag.
// ---------------------------------------------------------------------
static void test_timing_monitor() {
    RTLGenerator gen;
    auto sv = gen.generate();

    assert(contains(sv, "STAGE_BUDGET_CYCLES"));
    assert(contains(sv, "cycles_if"));
    assert(contains(sv, "cycles_id"));
    assert(contains(sv, "cycles_ex"));
    assert(contains(sv, "cycles_mem"));
    assert(contains(sv, "cycles_wb"));
    assert(contains(sv, "timing_violation"));
    std::cout << "[OK] timing monitor: per-stage counters + violation flag.\n";
}

// ---------------------------------------------------------------------
// Test 8: custom config propagates into emitted parameters.
// ---------------------------------------------------------------------
static void test_config_propagates() {
    RTLConfig cfg;
    cfg.data_width  = 64;
    cfg.addr_width  = 16;
    cfg.num_regs    = 64;
    cfg.num_arb_channels = 8;
    cfg.module_prefix = "mycore";
    RTLGenerator gen(cfg);
    auto sv = gen.generate();

    assert(contains(sv, "parameter int DATA_WIDTH = 64"));
    assert(contains(sv, "parameter int ADDR_WIDTH = 16"));
    assert(contains(sv, "parameter int NUM_REGS   = 64"));
    assert(contains(sv, "NUM_CHANNELS = 8"));
    assert(contains(sv, "module mycore_core"));
    std::cout << "[OK] custom config propagates to module parameters.\n";
}

// ---------------------------------------------------------------------
// Test 9: writes to a file and reads back.
// ---------------------------------------------------------------------
static void test_write_to_file() {
    RTLGenerator gen;
    const std::string path = "/tmp/chronosynth_core.sv";
    std::remove(path.c_str());
    gen.writeToFile(path);

    std::ifstream f(path);
    assert(f.is_open());
    std::stringstream ss;
    ss << f.rdbuf();
    auto content = ss.str();
    assert(!content.empty());
    assert(contains(content, "module chronosynth_core"));
    assert(contains(content, "endmodule"));
    std::cout << "[OK] writeToFile produced " << content.size()
              << " bytes of SystemVerilog.\n";
}

// ---------------------------------------------------------------------
// Test 10: invalid config rejected.
// ---------------------------------------------------------------------
static void test_invalid_config() {
    auto expect_throw = [](auto make_cfg) {
        bool threw = false;
        try { RTLGenerator g(make_cfg()); }
        catch (const std::invalid_argument&) { threw = true; }
        assert(threw);
    };
    expect_throw([] { RTLConfig c; c.data_width = 0; return c; });
    expect_throw([] { RTLConfig c; c.addr_width = 0; return c; });
    expect_throw([] { RTLConfig c; c.num_regs = 1;   return c; });
    expect_throw([] { RTLConfig c; c.num_arb_channels = 0; return c; });
    expect_throw([] { RTLConfig c; c.hazard_flush_cycles = 0; return c; });
    expect_throw([] { RTLConfig c; c.module_prefix = ""; return c; });
    std::cout << "[OK] invalid config rejected by ctor.\n";
}

int main() {
    std::cout << "=== Task 32: RTL generator tests ===\n";
    test_all_modules_present();
    test_balanced_tokens();
    test_five_stages();
    test_hazard_report_drives_output();
    test_forwarding_unit_muxes();
    test_resource_arbiter();
    test_timing_monitor();
    test_config_propagates();
    test_write_to_file();
    test_invalid_config();
    std::cout << "\nAll RTL-generator tests passed.\n";
    return 0;
}
