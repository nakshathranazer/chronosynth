#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "chronosynth/toolchain/fpga_toolchain.h"

using namespace chronosynth::toolchain;

#ifndef YOSYS_BINARY_PATH
#error "YOSYS_BINARY_PATH must be defined by CMake"
#endif

// ---------------------------------------------------------------------
// 1. Script generation – pure, no tools required.
// ---------------------------------------------------------------------
static void test_yosys_script() {
    ToolchainConfig cfg;
    cfg.source_sv_path = "/tmp/foo.sv";
    cfg.top_module     = "my_top";
    cfg.work_dir       = "/tmp/work";

    const std::string s = FPGAToolchain::generateYosysScript(cfg);
    assert(s.find("read_verilog -sv /tmp/foo.sv") != std::string::npos);
    assert(s.find("hierarchy -top my_top")       != std::string::npos);
    assert(s.find("synth_ice40 -top my_top")     != std::string::npos);
    assert(s.find("-json /tmp/work/design.json") != std::string::npos);
    assert(s.find("stat")                        != std::string::npos);
    std::cout << "[OK] Yosys script mentions synth_ice40 and the -top module.\n";
}

static void test_nextpnr_command() {
    ToolchainConfig cfg;
    cfg.top_module = "t";
    cfg.source_sv_path = "/tmp/foo.sv";
    cfg.work_dir       = "/tmp/work";
    cfg.device         = "up5k";
    cfg.package        = "sg48";
    cfg.timing_driven  = true;
    cfg.seed           = 42;

    const std::string c = FPGAToolchain::generateNextpnrCommand(cfg);
    assert(c.find("nextpnr-ice40")               != std::string::npos);
    assert(c.find("--up5k")                      != std::string::npos);
    assert(c.find("--package sg48")              != std::string::npos);
    assert(c.find("--json /tmp/work/design.json")!= std::string::npos);
    assert(c.find("--asc /tmp/work/design.asc")  != std::string::npos);
    assert(c.find("--timing-driven")             == std::string::npos);
    assert(c.find("--no-tmdriv")                 == std::string::npos);
    assert(c.find("--seed 42")                   != std::string::npos);
    // No PCF given -> must allow unconstrained IOs.
    assert(c.find("--pcf-allow-unconstrained")   != std::string::npos);
    std::cout << "[OK] nextpnr omits timing flags when timing_driven=true.\n";

    // With a PCF, the allow-unconstrained flag must NOT appear.
    cfg.pcf_path = "/tmp/pins.pcf";
    const std::string c2 = FPGAToolchain::generateNextpnrCommand(cfg);
    assert(c2.find("--pcf /tmp/pins.pcf")        != std::string::npos);
    assert(c2.find("--pcf-allow-unconstrained")  == std::string::npos);
    std::cout << "[OK] nextpnr command uses --pcf when provided.\n";

    // timing_driven = false must emit --no-tmdriv (nextpnr 0.7+ syntax).
    ToolchainConfig cfg_notd = cfg;
    cfg_notd.timing_driven = false;
    cfg_notd.pcf_path.clear();
    const std::string c3 = FPGAToolchain::generateNextpnrCommand(cfg_notd);
    assert(c3.find("--no-tmdriv")     != std::string::npos);
    assert(c3.find("--timing-driven") == std::string::npos);
    std::cout << "[OK] nextpnr emits --no-tmdriv when timing_driven=false.\n";
}

static void test_icetime_command() {
    ToolchainConfig cfg;
    cfg.top_module = "t";
    cfg.source_sv_path = "/tmp/foo.sv";
    cfg.work_dir       = "/tmp/work";
    cfg.device         = "up5k";
    cfg.package        = "sg48";

    const std::string c = FPGAToolchain::generateIcetimeCommand(cfg);
    assert(c.find("icetime")     != std::string::npos);
    assert(c.find(" -t")         != std::string::npos);
    assert(c.find(" -m")         != std::string::npos);
    assert(c.find("-d up5k")     != std::string::npos);
    // icetime's -p means "--pcf file", NOT "--package".  The package
    // is baked into design.asc by nextpnr, so -p must not appear.
    assert(c.find("-p ")         == std::string::npos);
    assert(c.find("/tmp/work/design.asc") != std::string::npos);
    std::cout << "[OK] icetime command has -t -m -d (no -p).\n";
}

// ---------------------------------------------------------------------
// 2. Parsers – pure, fed synthetic tool output.
// ---------------------------------------------------------------------

// A trimmed copy of the Yosys `stat` block after synth_ice40.
static const char* kYosysStat = R"(
=== toolchain_test_top ===

   Number of wires:                 12
   Number of wire bits:             37
   Number of public wires:           5
   Number of public wire bits:      18
   Number of memories:               0
   Number of memory bits:            0
   Number of processes:              0
   Number of cells:                 65
     SB_CARRY       10
     SB_DFF          1
     SB_DFFE         2
     SB_DFFESR       1
     SB_DFFESS       1
     SB_IO           4
     SB_LUT4        46
     SB_RAM40_4K     0
)";

static void test_yosys_stat_parser() {
    auto m = FPGAToolchain::parseYosysStat(kYosysStat);
    assert(m.yosys_lut_count  == 46);
    // All SB_DFF* variants summed: 1 + 2 + 1 + 1 = 5
    assert(m.yosys_ff_count   == 5);
    assert(m.yosys_bram_count == 0);
    assert(m.yosys_io_count   == 4);
    std::cout << "[OK] Yosys stat parser: LUT4=46, FF variants summed=5.\n";

    // Empty / garbage input -> zeros, no crash.
    auto z = FPGAToolchain::parseYosysStat("no stat block here\n");
    assert(z.yosys_lut_count == 0);
    assert(z.yosys_ff_count  == 0);
    std::cout << "[OK] Yosys stat parser tolerates unparseable input.\n";
}

// A trimmed copy of nextpnr-ice40's utilisation block.
static const char* kNextpnr = R"(
Info: Device utilisation:
Info:            ICESTORM_LC:   284/ 5280    5%
Info:           ICESTORM_RAM:     0/   30    0%
Info:                  SB_IO:    14/   96   14%
Info:                  SB_GB:     1/    8   12%
Info:           ICESTORM_PLL:     0/    1    0%
Info:            SB_WARMBOOT:     0/    1    0%
)";

static void test_nextpnr_parser() {
    auto m = FPGAToolchain::parseNextpnrUtilisation(kNextpnr);
    assert(m.pnr_lut_count  == 284);
    assert(m.pnr_bram_count == 0);
    assert(m.pnr_io_count   == 14);
    std::cout << "[OK] nextpnr parser: LC=284, RAM=0, IO=14.\n";

    auto z = FPGAToolchain::parseNextpnrUtilisation("");
    assert(z.pnr_lut_count == 0);
    std::cout << "[OK] nextpnr parser tolerates empty input.\n";
}

static const char* kIcetime = R"(
// Reading input .asc file..
// Reading 5k chipdb file..
// Creating tmg packet..
// Timing analysis...
Total delay: 33.51 ns.
Max frequency: 29.84 MHz
)";

static void test_icetime_parser() {
    // Old format (icetime before the 0.9-era rewrite):
    const double f = FPGAToolchain::parseIcetimeMaxFreqMHz(kIcetime);
    const double d = FPGAToolchain::parseIcetimeCriticalPathNs(kIcetime);
    assert(f > 29.8 && f < 29.9);
    assert(d > 33.5 && d < 33.6);
    std::cout << "[OK] icetime parser (old format): "
              << f << " MHz, critical path " << d << " ns.\n";

    // New format: "Total path delay: 11.27 ns (88.76 MHz)"
    static const char* kIcetimeNew = R"(
Total number of logic levels: 2
Total path delay: 11.27 ns (88.76 MHz)
)";
    const double f2 = FPGAToolchain::parseIcetimeMaxFreqMHz(kIcetimeNew);
    const double d2 = FPGAToolchain::parseIcetimeCriticalPathNs(kIcetimeNew);
    assert(f2 > 88.7 && f2 < 88.8);
    assert(d2 > 11.2 && d2 < 11.3);
    std::cout << "[OK] icetime parser (new format): "
              << f2 << " MHz, critical path " << d2 << " ns.\n";

    assert(FPGAToolchain::parseIcetimeMaxFreqMHz("nope") == 0.0);
    assert(FPGAToolchain::parseIcetimeCriticalPathNs("nope") == 0.0);
    std::cout << "[OK] icetime parser tolerates unparseable input.\n";
}

// ---------------------------------------------------------------------
// 3. Tool detection – pure shell probe.
// ---------------------------------------------------------------------
static void test_tool_detection() {
    // "sh" is present on every POSIX system that could build this.
    assert(FPGAToolchain::isToolAvailable("sh"));
    assert(!FPGAToolchain::isToolAvailable("definitely_not_a_real_binary_xyz"));
    assert(!FPGAToolchain::isToolAvailable(""));
    std::cout << "[OK] tool detection: sh=available, junk=missing.\n";

    // Yosys is required by the build; a version must come back.
    const std::string v = FPGAToolchain::toolVersion(YOSYS_BINARY_PATH);
    assert(!v.empty());
    std::cout << "[OK] Yosys version: " << v << "\n";
}

// ---------------------------------------------------------------------
// 4. Threshold logic – pure, synthetic metrics.
// ---------------------------------------------------------------------
static void test_thresholds_all_met() {
    ToolchainConfig cfg;
    cfg.source_sv_path = "/tmp/x.sv";
    cfg.top_module     = "t";
    cfg.max_lut_count  = 100;
    cfg.min_freq_mhz   = 20.0;

    SynthesisMetrics m;
    m.yosys_lut_count = 50;
    m.pnr_lut_count   = 55;
    m.max_freq_mhz    = 30.0;

    std::vector<std::string> diags;
    const bool ok = FPGAToolchain::checkThresholds(cfg, m, diags);
    assert(ok);
    assert(diags.size() == 2);
    assert(diags[0].find("LUT budget OK") != std::string::npos);
    assert(diags[1].find("Frequency OK")  != std::string::npos);
    std::cout << "[OK] thresholds pass when LUTs <= cap and freq >= floor.\n";
}

static void test_thresholds_lut_exceeded() {
    ToolchainConfig cfg;
    cfg.source_sv_path = "/tmp/x.sv";
    cfg.top_module     = "t";
    cfg.max_lut_count  = 100;

    SynthesisMetrics m;
    m.yosys_lut_count = 150;

    std::vector<std::string> diags;
    const bool ok = FPGAToolchain::checkThresholds(cfg, m, diags);
    assert(!ok);
    assert(diags.size() == 1);
    assert(diags[0].find("LUT budget exceeded") != std::string::npos);
    std::cout << "[OK] LUT overrun fails the threshold check.\n";
}

static void test_thresholds_freq_too_low() {
    ToolchainConfig cfg;
    cfg.source_sv_path = "/tmp/x.sv";
    cfg.top_module     = "t";
    cfg.min_freq_mhz   = 100.0;

    SynthesisMetrics m;
    m.max_freq_mhz = 25.0;

    std::vector<std::string> diags;
    const bool ok = FPGAToolchain::checkThresholds(cfg, m, diags);
    assert(!ok);
    assert(diags[0].find("Frequency below target") != std::string::npos);
    std::cout << "[OK] low max frequency fails the threshold check.\n";
}

static void test_thresholds_no_data_fails() {
    // User asked for a frequency floor but icetime never ran.
    ToolchainConfig cfg;
    cfg.source_sv_path = "/tmp/x.sv";
    cfg.top_module     = "t";
    cfg.min_freq_mhz   = 50.0;

    SynthesisMetrics m;   // max_freq_mhz == 0

    std::vector<std::string> diags;
    const bool ok = FPGAToolchain::checkThresholds(cfg, m, diags);
    assert(!ok);
    assert(diags[0].find("no max frequency") != std::string::npos);
    std::cout << "[OK] missing frequency data fails the check "
                 "(does not silently pass).\n";
}

// ---------------------------------------------------------------------
// 5. Constructor validation.
// ---------------------------------------------------------------------
static void test_ctor_validation() {
    auto expect_throw = [](ToolchainConfig c) {
        bool threw = false;
        try { FPGAToolchain tc(c); }
        catch (const std::invalid_argument&) { threw = true; }
        assert(threw);
    };
    expect_throw([]{
        ToolchainConfig c; c.source_sv_path = ""; c.top_module = "t"; return c;
    }());
    expect_throw([]{
        ToolchainConfig c; c.source_sv_path = "/x"; c.top_module = ""; return c;
    }());
    expect_throw([]{
        ToolchainConfig c;
        c.source_sv_path = "/x"; c.top_module = "t";
        c.yosys_binary = ""; return c;
    }());
    expect_throw([]{
        ToolchainConfig c;
        c.source_sv_path = "/x"; c.top_module = "t";
        c.device = ""; return c;
    }());
    expect_throw([]{
        ToolchainConfig c;
        c.source_sv_path = "/x"; c.top_module = "t";
        c.work_dir = ""; return c;
    }());
    std::cout << "[OK] invalid ctor args rejected.\n";
}

// ---------------------------------------------------------------------
// 6. End-to-end with whatever tools are present.
//
//    Yosys must succeed (it's in the build).  nextpnr and icetime are
//    optional: if either is missing, we do not assert a specific
//    frequency, but we DO assert the report is honest about it.
// ---------------------------------------------------------------------
static void test_end_to_end() {
    const std::string sv_path = "/tmp/chronosynth_toolchain_test_top.sv";
    {
        std::ofstream f(sv_path);
        f << "module toolchain_test_top (\n"
             "  input  logic clk,\n"
             "  input  logic a,\n"
             "  input  logic b,\n"
             "  output logic y\n"
             ");\n"
             "  logic r;\n"
             "  always_ff @(posedge clk) r <= a & b;\n"
             "  assign y = r ^ a;\n"
             "endmodule\n";
    }

    ToolchainConfig cfg;
    cfg.source_sv_path = sv_path;
    cfg.top_module     = "toolchain_test_top";
    cfg.yosys_binary   = YOSYS_BINARY_PATH;
    cfg.work_dir       = "/tmp/chronosynth_toolchain_test";

    FPGAToolchain tc(cfg);
    auto rep = tc.run();

    std::cout << "  --- toolchain report ---\n";
    for (const auto& r : rep.runs) {
        std::cout << "    " << r.tool << ": "
                  << toolStatusName(r.status);
        if (!r.diagnostic.empty()) std::cout << "  (" << r.diagnostic << ")";
        std::cout << "\n";
    }
    std::cout << "    yosys LUTs:  " << rep.metrics.yosys_lut_count  << "\n";
    std::cout << "    yosys FFs:   " << rep.metrics.yosys_ff_count   << "\n";
    std::cout << "    pnr   LUTs:  " << rep.metrics.pnr_lut_count    << "\n";
    std::cout << "    max freq:    " << rep.metrics.max_freq_mhz     << " MHz\n";
    std::cout << "    crit path:   " << rep.metrics.critical_path_ns << " ns\n";

    // If the metrics came back empty, dump what Yosys actually
    // produced so the next failure is diagnosable, not a mystery.
    if (rep.metrics.yosys_lut_count == 0 &&
        rep.metrics.yosys_ff_count  == 0) {
        std::cerr << "\n--- yosys.log (full) ---\n";
        if (rep.runs.size() > 0 && !rep.runs[0].log_path.empty()) {
            std::ifstream lf(rep.runs[0].log_path);
            std::cerr << lf.rdbuf() << "\n";
        }
        std::cerr << "--- design.json (first 60 lines) ---\n";
        std::ifstream jf(cfg.work_dir + "/design.json");
        std::string line; int n = 0;
        while (std::getline(jf, line) && n < 60) {
            std::cerr << line << "\n"; ++n;
        }
        std::cerr << "--- end debug dump ---\n";
    }

    // Yosys must have succeeded and reported a nonzero LUT count for
    // a design that clearly has combinational logic.
    assert(rep.runs.size() == 3);
    assert(rep.runs[0].status == ToolStatus::OK);
    assert(rep.metrics.yosys_lut_count > 0);
    assert(rep.metrics.yosys_ff_count  > 0);   // the always_ff
    // SB_IO cell count is a nextpnr-time decision, not a synth-time
    // one.  `synth_ice40` leaves top-level ports as plain module
    // ports; nextpnr binds them to IO cells during place & route.
    // Confirmed on this toolchain: Yosys's own `stat` reports 4
    // ports, 3 cells (1 SB_DFF, 2 SB_LUT4), 0 SB_IO.  The
    // yosys_io_count metric is therefore often 0 by design, and
    // is NOT asserted here.
    //
    // The real IO count when nextpnr is installed is pnr_io_count,
    // read from nextpnr's `Device utilisation` block.

    if (rep.fully_verified) {
        assert(rep.metrics.pnr_lut_count > 0);
        assert(rep.metrics.max_freq_mhz  > 0.0);
        assert(rep.metrics.critical_path_ns > 0.0);
        std::cout << "[OK] full toolchain verified end-to-end "
                     "(Yosys + nextpnr + icetime).\n";
    } else if (rep.ok) {
        // Nothing that ran failed, and no threshold was requested.
        // At least one optional tool was MISSING or SKIPPED.  This
        // is an honest environment skip, not a test failure.
        std::cout << "[OK] Yosys verified; full timing verification "
                     "skipped because at least one optional tool is "
                     "missing or skipped on this machine.\n";
        for (const auto& r : rep.runs) {
            if (r.status == ToolStatus::OK) continue;
            std::cout << "    " << r.tool << ": "
                      << toolStatusName(r.status);
            if (!r.diagnostic.empty())
                std::cout << "  (" << r.diagnostic << ")";
            std::cout << "\n";
        }
    } else {
        // rep.ok == false means a tool that ran failed, or a
        // threshold was missed.  Print the full report so the
        // failure is diagnosable, then abort.
        std::cerr << "toolchain FAILED (rep.ok == false):\n";
        for (const auto& r : rep.runs) {
            std::cerr << "    " << r.tool << ": "
                      << toolStatusName(r.status);
            if (!r.diagnostic.empty())
                std::cerr << "  (" << r.diagnostic << ")";
            std::cerr << "\n";
        }
        for (const auto& d : rep.diagnostics)
            std::cerr << "    " << d << "\n";
        assert(false && "toolchain ran but a step failed");
    }

    // JSON shape.
    const auto j = tc.toJson(rep);
    assert(j.contains("ok"));
    assert(j.contains("fully_verified"));
    assert(j.contains("runs"));
    assert(j["runs"].is_array());
    assert(j["runs"].size() == 3);
    assert(j.contains("metrics"));
    assert(j["metrics"].contains("yosys_lut_count"));
    assert(j["metrics"].contains("max_freq_mhz"));
    assert(j.contains("diagnostics"));
    std::cout << "[OK] JSON export shape correct.\n";
}

// ---------------------------------------------------------------------
int main() {
    std::cout << "=== Task 40: FPGA toolchain integration tests ===\n";
    std::cout << "Yosys: " << YOSYS_BINARY_PATH << "\n\n";

    test_yosys_script();
    test_nextpnr_command();
    test_icetime_command();
    test_yosys_stat_parser();
    test_nextpnr_parser();
    test_icetime_parser();
    test_tool_detection();
    test_thresholds_all_met();
    test_thresholds_lut_exceeded();
    test_thresholds_freq_too_low();
    test_thresholds_no_data_fails();
    test_ctor_validation();
    test_end_to_end();

    std::cout << "\nAll FPGA-toolchain tests passed.\n";
    return 0;
}
