#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "chronosynth/control/control_ir_generator.h"
#include "chronosynth/hardware/basys3_config.h"
#include "chronosynth/hardware/chir_to_verilog.h"

#ifndef YOSYS_BINARY_PATH
#error "YOSYS_BINARY_PATH must be defined by CMake"
#endif

using namespace chronosynth;
using namespace chronosynth::hardware;
using control::Instruction;
using control::Opcode;

// ---------------------------------------------------------------------
// Fixtures
// ---------------------------------------------------------------------

// A 3-op sequence resembling a QEC round: DIGITAL -> WAIT -> FEEDBACK.
static std::vector<Instruction> qecRoundChir() {
    return {
        { 0,   200, Opcode::DIGITAL,  "lut0", {"q0"} },
        { 200,  50, Opcode::WAIT,     "clock",{}},
        { 250,  50, Opcode::FEEDBACK, "dec",  {"m0"}},
    };
}

// Only WAIT — smallest valid program.
static std::vector<Instruction> singleWait() {
    return { { 0, 100, Opcode::WAIT, "clock", {} } };
}

// All opcodes so the emitter must handle every case.
static std::vector<Instruction> allOpcodes() {
    return {
        {   0,  50, Opcode::PULSE,    "r", {} },
        {  50,  50, Opcode::DIGITAL,  "r", {} },
        { 100,  50, Opcode::MEASURE,  "r", {} },
        { 150,  50, Opcode::FEEDBACK, "r", {} },
        { 200,  50, Opcode::WAIT,     "r", {} },
        { 250,  50, Opcode::MERGE,    "r", {} },
    };
}

// ---------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------
static void writeFile(const std::string& path, const std::string& s) {
    std::ofstream f(path);
    assert(f.is_open());
    f << s;
}

static bool runYosys(const std::string& sv_path, const std::string& top,
                     const std::string& tag)
{
    const std::string ys  = "/tmp/chir_" + tag + ".ys";
    const std::string log = "/tmp/chir_" + tag + ".log";
    { std::ofstream f(ys);
      f << "read_verilog -sv " << sv_path << "\n"
        << "hierarchy -top " << top << "\n"
        << "proc\nopt\ncheck\n"; }
    const std::string cmd = std::string(YOSYS_BINARY_PATH) + " -s " + ys
                          + " > " + log + " 2>&1";
    if (std::system(cmd.c_str()) != 0) {
        std::ifstream lf(log);
        std::fprintf(stderr, "[%s] Yosys failed:\n%s\n", tag.c_str(),
                     std::string((std::istreambuf_iterator<char>(lf)),
                                 std::istreambuf_iterator<char>()).c_str());
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------
int main() {
    std::puts("=== Tasks 54/56/57/58/59/60: CHIR -> Verilog backend ===");

    // 1. Empty input rejected.
    {
        auto r = generateChirVerilog({});
        assert(!r.ok);
        assert(r.diagnostic.find("empty") != std::string::npos);
        std::puts("[OK] empty instruction list rejected");
    }

    // 2. Invalid clock rejected.
    {
        ChirToVerilogConfig cfg; cfg.clk_hz = 0;
        auto r = generateChirVerilog(singleWait(), cfg);
        assert(!r.ok);
        assert(r.diagnostic.find("must be > 0") != std::string::npos);
        std::puts("[OK] zero clock rejected");
    }

    // 3. Single WAIT — smoke test + Yosys synthesizes.
    {
        auto r = generateChirVerilog(singleWait(), {}, "test_single_wait");
        assert(r.ok);
        assert(!r.sv.empty());
        assert(r.num_instructions == 1);
        // Structural checks
        for (const char* needle : {
            "module test_single_wait_basys3_top",
            "module test_single_wait_uart_tx",
            "module test_single_wait_uart_rx",
            "FR_IDLE", "EX_IDLE", "EX_RUN",
            "INSTR_DUR_CYCLES_0", "INSTR_OPCODE_0",
            "CTRL=0x00", "STATUS=0x04",
            "assign busy",
            "assign done",
        }) {
            if (r.sv.find(needle) == std::string::npos) {
                std::fprintf(stderr, "Missing: %s\nSV:\n%s\n",
                             needle, r.sv.c_str());
                std::abort();
            }
        }
        writeFile("/tmp/chir_single_wait.sv", r.sv);
        assert(runYosys("/tmp/chir_single_wait.sv",
                        "test_single_wait_basys3_top", "single_wait"));
        std::puts("[OK] single WAIT emits and Yosys-synthesizes");
    }

    // 4. QEC round: DIGITAL / WAIT / FEEDBACK (Task 56 supported set).
    {
        auto instrs = qecRoundChir();
        auto r = generateChirVerilog(instrs, {}, "test_qec_round");
        assert(r.ok);
        assert(r.num_instructions == 3);
        // Verify per-opcode entries.
        assert(r.sv.find("INSTR_OPCODE_0 = 8'd2") != std::string::npos); // DIGITAL
        assert(r.sv.find("INSTR_OPCODE_1 = 8'd5") != std::string::npos); // WAIT
        assert(r.sv.find("INSTR_OPCODE_2 = 8'd4") != std::string::npos); // FEEDBACK
        // Duration → cycles: 200 ns / 10 = 20 cycles, 50 ns = 5 cycles.
        assert(r.sv.find("INSTR_DUR_CYCLES_0 = 32'd20") != std::string::npos);
        assert(r.sv.find("INSTR_DUR_CYCLES_1 = 32'd5")  != std::string::npos);
        // FEEDBACK case in FSM: wait for meas_valid.
        assert(r.sv.find("instr_opcode == 8'd4") != std::string::npos);
        assert(r.sv.find("meas_valid")           != std::string::npos);
        // digital_out tied to DIGITAL.
        assert(r.sv.find("instr_opcode == 8'd2") != std::string::npos);
        writeFile("/tmp/chir_qec.sv", r.sv);
        assert(runYosys("/tmp/chir_qec.sv",
                        "test_qec_round_basys3_top", "qec"));
        std::puts("[OK] QEC round DIGITAL/WAIT/FEEDBACK synthesizes");
    }

    // 5. All six opcodes handled (Task 59: ordering preserved).
    {
        auto instrs = allOpcodes();
        auto r = generateChirVerilog(instrs, {}, "test_all_ops");
        assert(r.ok);
        assert(r.num_instructions == 6);
        for (int i = 0; i < 6; ++i) {
            char buf[64];
            std::snprintf(buf, sizeof(buf),
                          "INSTR_START_NS_%d = 32'd%d", i, i * 50);
            assert(r.sv.find(buf) != std::string::npos);
        }
        writeFile("/tmp/chir_all_ops.sv", r.sv);
        assert(runYosys("/tmp/chir_all_ops.sv",
                        "test_all_ops_basys3_top", "all_ops"));
        std::puts("[OK] all six opcodes synthesize");
    }

    // 6. Reset/busy/done/timeout wiring (Task 60).
    {
        auto r = generateChirVerilog(singleWait(), {}, "test_status");
        assert(r.ok);
        for (const char* needle : {
            "assign busy",
            "assign done",
            "assign hard_fail",
            "assign timed_out",
            "EX_TIMEOUT",
            "status_word",
        }) {
            assert(r.sv.find(needle) != std::string::npos);
        }
        std::puts("[OK] reset/busy/done/timeout/error present");
    }

    // 7. Custom clock period: 20 ns (50 MHz) doubles durations.
    {
        ChirToVerilogConfig cfg;
        cfg.clk_hz = 50'000'000ULL;
        cfg.clock_period_ns = 20;
        auto r = generateChirVerilog(qecRoundChir(), cfg, "test_50mhz");
        assert(r.ok);
        // 200 ns / 20 = 10 cycles; 50 ns / 20 = ceil(2.5) = 3 cycles.
        assert(r.sv.find("INSTR_DUR_CYCLES_0 = 32'd10") != std::string::npos);
        assert(r.sv.find("INSTR_DUR_CYCLES_1 = 32'd3")  != std::string::npos);
        std::puts("[OK] clock_period_ns scales durations correctly");
    }

    // 8. Non-Basys-3 wrapper (clk/rst_n exposed directly).
    {
        ChirToVerilogConfig cfg;
        cfg.emit_basys3_wrapper = false;
        auto r = generateChirVerilog(singleWait(), cfg, "test_core");
        assert(r.ok);
        assert(r.sv.find("input  logic                     clk,") != std::string::npos);
        assert(r.sv.find("input  logic                     rst_n,") != std::string::npos);
        assert(r.sv.find("clk_100mhz") == std::string::npos);
        writeFile("/tmp/chir_core.sv", r.sv);
        assert(runYosys("/tmp/chir_core.sv", "test_core_basys3_top", "core"));
        std::puts("[OK] non-Basys-3 wrapper synthesizes");
    }

    // 9. writeChirVerilog writes the same text it returns.
    {
        auto instrs = qecRoundChir();
        auto r = generateChirVerilog(instrs);
        writeChirVerilog(instrs, "/tmp/chir_written.sv");
        std::ifstream f("/tmp/chir_written.sv");
        std::string got((std::istreambuf_iterator<char>(f)),
                        std::istreambuf_iterator<char>());
        assert(got == r.sv);
        std::puts("[OK] writeChirVerilog matches generateChirVerilog");
    }

    std::puts("test_chir_to_verilog: PASS");
    return 0;
}
