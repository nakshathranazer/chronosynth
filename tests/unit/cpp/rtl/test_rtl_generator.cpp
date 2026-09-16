#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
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

#ifndef YOSYS_BINARY_PATH
#error "YOSYS_BINARY_PATH must be defined by CMake"
#endif

// ---------------------------------------------------------------------
// Debug helpers.
// ---------------------------------------------------------------------
static void dumpFileWithLineNumbers(const std::string& path,
                                    const std::string& label,
                                    std::ostream& out)
{
    std::ifstream f(path);
    if (!f.is_open()) {
        out << "[" << label << "] cannot open " << path << "\n";
        return;
    }
    out << "=== " << label << ": " << path << " ===\n";
    std::string line;
    int n = 0;
    while (std::getline(f, line)) {
        ++n;
        // Print every 10th line and a +/- 5 line window around errors.
        // Full dump would flood the log on CI; the error context is
        // what matters, and the file is on disk for manual inspection.
        if (n <= 40 || (n % 50 == 0)) {
            out << (n < 10 ? "  " : (n < 100 ? " " : "")) << n << " | " << line << "\n";
        }
    }
    out << "=== end " << label << " (" << n << " lines total) ===\n";
}

static void dumpFileNearLine(const std::string& path, int target,
                             int radius, std::ostream& out)
{
    std::ifstream f(path);
    if (!f.is_open()) return;
    std::vector<std::string> lines;
    std::string l;
    while (std::getline(f, l)) lines.push_back(l);

    const int lo = std::max(1, target - radius);
    const int hi = std::min<int>(lines.size(), target + radius);
    out << "--- " << path << " lines " << lo << ".." << hi << " ---\n";
    for (int i = lo; i <= hi; ++i) {
        out << (i == target ? ">>" : "  ")
            << (i < 10 ? "  " : (i < 100 ? " " : "")) << i << " | "
            << lines[i-1] << "\n";
    }
}

static void dumpYosysLog(std::ostream& out)
{
    std::ifstream f("/tmp/chronosynth_core_synth.log");
    if (!f.is_open()) {
        out << "[Yosys log] not found at /tmp/chronosynth_core_synth.log\n";
        return;
    }
    out << "=== Yosys log ===\n";
    std::string line;
    while (std::getline(f, line)) out << line << "\n";
    out << "=== end Yosys log ===\n";
}

// ---------------------------------------------------------------------
// Structural helpers.
// ---------------------------------------------------------------------
static std::string stripCommentsAndStrings(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    bool in_line_comment = false, in_block_comment = false, in_string = false;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        char n = (i + 1 < s.size()) ? s[i + 1] : '\0';
        if (in_line_comment) { if (c == '\n') { in_line_comment = false; out += c; } continue; }
        if (in_block_comment) { if (c == '*' && n == '/') { in_block_comment = false; ++i; } continue; }
        if (in_string) { if (c == '"') in_string = false; continue; }
        if (c == '/' && n == '/') { in_line_comment = true; ++i; continue; }
        if (c == '/' && n == '*') { in_block_comment = true; ++i; continue; }
        if (c == '"') { in_string = true; continue; }
        out += c;
    }
    return out;
}

static size_t countWord(const std::string& s, const std::string& word) {
    size_t n = 0, pos = 0;
    while ((pos = s.find(word, pos)) != std::string::npos) {
        bool l = (pos == 0) || !(std::isalnum((unsigned char)s[pos-1]) || s[pos-1] == '_');
        size_t end = pos + word.size();
        bool r = (end >= s.size()) || !(std::isalnum((unsigned char)s[end]) || s[end] == '_');
        if (l && r) ++n;
        pos = end;
    }
    return n;
}

static bool contains(const std::string& s, const std::string& needle) {
    return s.find(needle) != std::string::npos;
}

// ---------------------------------------------------------------------
// Tests.
// ---------------------------------------------------------------------
static void test_all_modules_present() {
    RTLGenerator gen;
    auto sv = gen.generate();
    for (const char* m : {
        "module chronosynth_core",
        "module chronosynth_if_stage",
        "module chronosynth_id_stage",
        "module chronosynth_ex_stage",
        "module chronosynth_mem_stage",
        "module chronosynth_wb_stage",
        "module chronosynth_hazard_unit",
        "module chronosynth_forwarding_unit",
        "module chronosynth_resource_arbiter",
        "module chronosynth_timing_monitor",
    }) assert(contains(sv, m));
    std::cout << "[OK] all 10 modules emitted.\n";
}

static void test_balanced_tokens() {
    RTLGenerator gen;
    auto sv = stripCommentsAndStrings(gen.generate());
    assert(countWord(sv, "begin")  == countWord(sv, "end"));
    assert(countWord(sv, "module") == countWord(sv, "endmodule"));
    assert(countWord(sv, "module") == 10);
    std::cout << "[OK] balanced tokens: module==10, endmodule==10.\n";
}

static void test_pipeline_wiring() {
    RTLGenerator gen;
    auto sv = gen.generate();
    assert(contains(sv, "output id_ex_t                id_ex_d"));
    assert(contains(sv, "output ex_mem_t               ex_mem_d"));
    assert(contains(sv, "output mem_wb_t               mem_wb_d"));
    assert(contains(sv, "if_id_d.pc    = if_pc"));
    assert(contains(sv, "if_id_d.instr = if_instr"));
    assert(contains(sv, ".wb_rd_data(wb_data)"));
    assert(contains(sv, "assign wb_data = "));
    std::cout << "[OK] pipeline register chain wired end-to-end.\n";
}

static void test_struct_widths_are_concrete() {
    // Verify the typedefs no longer reference ADDR_WIDTH / DATA_WIDTH.
    RTLGenerator gen;
    auto sv = gen.generate();
    // Find the typedef block.
    size_t t0 = sv.find("typedef struct packed");
    size_t t1 = sv.find("endmodule", t0);   // end of typedefs before first module
    std::string typedefs = sv.substr(t0, t1 - t0);
    assert(!contains(typedefs, "ADDR_WIDTH"));
    assert(!contains(typedefs, "DATA_WIDTH"));
    // Default widths: ADDR_WIDTH=12 -> [11:0], DATA_WIDTH=32 -> [31:0].
    assert(contains(typedefs, "[11:0] pc"));
    assert(contains(typedefs, "[31:0] instr"));
    std::cout << "[OK] typedef widths are concrete (no module params at file scope).\n";
}

static void test_five_stages() {
    RTLGenerator gen;
    auto sv = gen.generate();
    std::string low = sv;
    std::transform(low.begin(), low.end(), low.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    for (const char* kw : {"fetch", "decode", "execute", "memory", "writeback"})
        assert(contains(low, kw));
    std::cout << "[OK] five pipeline stages named.\n";
}

static void test_hazard_report_drives_output() {
    std::vector<scheduling::Operation> ops = {
        {0, 100, "mul", std::nullopt, std::nullopt, std::nullopt, {},  "DIGITAL"},
        {1, 100, "alu", std::nullopt, std::nullopt, std::nullopt, {0}, "DIGITAL"},
        {2, 100, "alu", std::nullopt, std::nullopt, std::nullopt, {},  "DIGITAL"},
    };
    ops[0].writes = {"r0"};
    ops[1].reads  = {"r0"};
    ops[1].writes = {"r1"};
    ops[2].writes = {"r2"};

    scheduling::Schedule sched;
    sched.feasible = true;
    sched.start_times[0] = 0;
    sched.start_times[1] = 100;
    sched.start_times[2] = 100;

    HazardDetector hd(100);
    auto report = hd.analyze(ops, sched);
    assert(report.raw_count >= 1);

    RTLGenerator gen;
    auto sv = gen.generate(&report);
    assert(contains(sv, "HazardReport:"));
    assert(contains(sv, "forward '"));
    assert(contains(sv, "Report-driven stall conditions:"));
    std::cout << "[OK] hazard report drives output.\n";
}

static void test_forwarding_unit_muxes() {
    RTLGenerator gen;
    auto sv = gen.generate();
    assert(contains(sv, "fwd_a_sel"));
    size_t ex_mem = sv.find("fwd_a_sel = 2'b10");
    size_t mem_wb = sv.find("fwd_a_sel = 2'b01");
    assert(ex_mem != std::string::npos && mem_wb != std::string::npos);
    assert(ex_mem < mem_wb);
    std::cout << "[OK] forwarding unit priority OK.\n";
}

static void test_resource_arbiter() {
    RTLGenerator gen;
    auto sv = gen.generate();
    assert(contains(sv, "NUM_CHANNELS"));
    assert(contains(sv, "rr_ptr"));
    assert(contains(sv, "grant"));
    assert(contains(sv, "owner"));
    std::cout << "[OK] resource arbiter present.\n";
}

static void test_timing_monitor() {
    RTLGenerator gen;
    auto sv = gen.generate();
    assert(contains(sv, "STAGE_BUDGET_CYCLES"));
    assert(contains(sv, "timing_violation"));
    std::cout << "[OK] timing monitor present.\n";
}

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
    assert(contains(sv, "NUM_CHANNELS = 8"));
    assert(contains(sv, "module mycore_core"));
    // And the typedefs reflect the new widths.
    assert(contains(sv, "[15:0] pc"));
    assert(contains(sv, "[63:0] instr"));
    std::cout << "[OK] custom config propagates to params and typedefs.\n";
}

static void test_write_to_file() {
    RTLGenerator gen;
    const std::string path = "/tmp/chronosynth_core.sv";
    std::remove(path.c_str());
    gen.writeToFile(path);

    std::ifstream f(path);
    assert(f.is_open());
    std::stringstream ss; ss << f.rdbuf();
    const auto content = ss.str();
    assert(!content.empty());

    std::cout << "[OK] writeToFile produced SV ("
              << content.size() << " bytes, "
              << std::count(content.begin(), content.end(), '\n')
              << " lines).\n";
    std::cout << "     Artifact: " << path << "\n";
}

// ---------------------------------------------------------------------
// Yosys synthesis with rich debug output on failure.
// ---------------------------------------------------------------------
static void test_yosys_synthesis() {
    RTLGenerator gen;
    const std::string sv_path  = "/tmp/chronosynth_core_synth.sv";
    const std::string ys_path  = "/tmp/chronosynth_core_synth.ys";
    const std::string log_path = "/tmp/chronosynth_core_synth.log";

    std::remove(log_path.c_str());
    gen.writeToFile(sv_path);

    {
        std::ofstream s(ys_path);
        s << "read_verilog -sv " << sv_path << "\n";
        s << "hierarchy -top chronosynth_core\n";
        s << "proc\n";
        s << "opt\n";
        s << "check\n";
    }

    // Debug pre-flight: show what we're about to feed Yosys.
    {
        std::ifstream f(sv_path);
        std::stringstream ss; ss << f.rdbuf();
        const auto sv = ss.str();
        const auto nl = std::count(sv.begin(), sv.end(), '\n');
        std::cout << "     Generated " << sv.size() << " bytes / "
                  << nl << " lines -> " << sv_path << "\n";
        std::cout << "     Yosys script: " << ys_path << "\n";
        std::cout << "     Yosys binary: " << YOSYS_BINARY_PATH << "\n";
    }

    const std::string cmd = std::string(YOSYS_BINARY_PATH) +
                            " -s " + ys_path +
                            " > " + log_path + " 2>&1";
    const int rc = std::system(cmd.c_str());

    if (rc != 0) {
        std::cerr << "\n";
        std::cerr << "=================================================================\n";
        std::cerr << "  Yosys synthesis FAILED (exit " << rc << ")\n";
        std::cerr << "=================================================================\n";
        dumpYosysLog(std::cerr);

        // Grep the log for "ERROR:" lines and show the offending SV context.
        {
            std::ifstream f(log_path);
            std::string line;
            while (std::getline(f, line)) {
                auto pos = line.find("ERROR:");
                if (pos == std::string::npos) continue;
                std::cerr << "\n[Yosys error line] " << line << "\n";

                // Extract "<path>:<line>: ERROR:" prefix if present.
                auto colon1 = line.find(':');
                if (colon1 == std::string::npos) continue;
                auto colon2 = line.find(':', colon1 + 1);
                if (colon2 == std::string::npos) continue;
                std::string path = line.substr(0, colon1);
                std::string num  = line.substr(colon1 + 1, colon2 - colon1 - 1);
                try {
                    int line_no = std::stoi(num);
                    dumpFileNearLine(path, line_no, 5, std::cerr);
                } catch (...) { /* not a line number */ }
            }
        }

        std::cerr << "\nFull generated SV dump (first 40 + every 50th line):\n";
        dumpFileWithLineNumbers(sv_path, "generated SV", std::cerr);

        std::cerr << "\nFor deeper inspection:\n";
        std::cerr << "  cat " << sv_path << "\n";
        std::cerr << "  cat " << log_path << "\n";
        std::cerr << "  " << YOSYS_BINARY_PATH << " " << ys_path << "\n";

        std::abort();
    }

    // Even on success, print the last few log lines.
    {
        std::ifstream f(log_path);
        std::vector<std::string> lines;
        std::string l;
        while (std::getline(f, l)) lines.push_back(l);
        std::cout << "     Yosys log tail:\n";
        const size_t n = std::min<size_t>(lines.size(), 5);
        for (size_t i = lines.size() - n; i < lines.size(); ++i)
            std::cout << "       " << lines[i] << "\n";
    }

    std::cout << "[OK] Yosys synthesized chronosynth_core cleanly.\n";
}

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
    std::cout << "[OK] invalid config rejected.\n";
}

int main() {
    std::cout << "=== Task 32: RTL generator tests (Yosys-checked) ===\n";
    std::cout << "Yosys: " << YOSYS_BINARY_PATH << "\n\n";

    test_all_modules_present();
    test_balanced_tokens();
    test_pipeline_wiring();
    test_struct_widths_are_concrete();
    test_five_stages();
    test_hazard_report_drives_output();
    test_forwarding_unit_muxes();
    test_resource_arbiter();
    test_timing_monitor();
    test_config_propagates();
    test_write_to_file();
    test_yosys_synthesis();
    test_invalid_config();
    std::cout << "\nAll RTL-generator tests passed.\n";
    return 0;
}
