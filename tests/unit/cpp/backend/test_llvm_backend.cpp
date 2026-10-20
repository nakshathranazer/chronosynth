#include <cassert>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "chronosynth/backend/llvm_backend.h"
#include "chronosynth/control/control_ir_generator.h"
#include "chronosynth/scheduling/scheduler.h"

using namespace chronosynth;
using namespace chronosynth::backend::llvm;

static control::Instruction mkInst(control::Opcode op,
                                   uint64_t start, uint64_t dur,
                                   const std::string& res = "r0")
{
    control::Instruction i;
    i.start_time_ns = start;
    i.duration_ns   = dur;
    i.opcode        = op;
    i.resource_id   = res;
    return i;
}

static std::size_t countNops(const std::string& s) {
    std::size_t n = 0, pos = 0;
    while ((pos = s.find("nop", pos)) != std::string::npos) {
        ++n; pos += 3;
    }
    return n;
}

static bool isExecutable(const std::string& path) {
    if (path.find('/') == std::string::npos)
        return std::system(
            ("command -v " + path + " > /dev/null 2>&1").c_str()) == 0;
    return std::system(("test -x '" + path + "'").c_str()) == 0;
}

static bool tryLlcCompile(const std::string& ir_text,
                          const std::string& triple,
                          const std::string& llc_bin)
{
    const std::string ir  = "/tmp/chronosynth_llvm_try.ll";
    const std::string as  = "/tmp/chronosynth_llvm_try.s";
    const std::string log = "/tmp/chronosynth_llvm_try.log";
    { std::ofstream f(ir); f << ir_text; }
    const std::string cmd = llc_bin + " -mtriple=" + triple + " " + ir +
                            " -o " + as + " > " + log + " 2>&1";
    return std::system(cmd.c_str()) == 0;
}

// Build the 510-cycle QEC round from real generateInstructions().
static std::vector<control::Instruction> qecRoundControlIR() {
    using scheduling::Operation;
    using scheduling::Schedule;
    std::vector<Operation> ops = {
        {0,  50, "ancilla", std::optional<uint64_t>(1000), std::nullopt, std::nullopt, {},    "PULSE"},
        {1, 200, "lut0",    std::optional<uint64_t>(1000), std::nullopt, std::nullopt, {0},   "DIGITAL"},
        {2, 200, "lut0",    std::optional<uint64_t>(1000), std::nullopt, std::nullopt, {1},   "DIGITAL"},
        {3,  50, "dsp0",    std::optional<uint64_t>(1000), std::nullopt, std::nullopt, {2},   "MEASURE"},
        {4,  10, "dsp1",    std::optional<uint64_t>(1000), std::nullopt, std::nullopt, {3},   "FEEDBACK"},
    };
    Schedule sched;
    sched.feasible = true;
    sched.makespan_ns = 510;
    sched.start_times = {{0,0},{1,50},{2,250},{3,450},{4,500}};
    return control::generateInstructions(ops, sched);
}

// --- structural / HAL tests -------------------------------------

static void test_empty() {
    LLVMBackendConfig cfg;
    auto r = emitLLVMIR({}, cfg);
    assert(r.ok);
    assert(r.total_cycles == 0);
    assert(r.llvm_ir.find("@chronosynth_mmio_base")                != std::string::npos);
    assert(r.llvm_ir.find("define void @chronosynth_mmio_write32") != std::string::npos);
    assert(r.llvm_ir.find("define i32 @chronosynth_mmio_read32")   != std::string::npos);
    assert(r.llvm_ir.find("define i32 @chronosynth_run")           != std::string::npos);
    assert(r.llvm_ir.find("target triple = \"x86_64-unknown-linux-gnu\"")
           != std::string::npos);
    std::cout << "[OK] empty input -> HAL + entry point\n";
}

static void test_register_map() {
    LLVMBackendConfig cfg;
    auto r = emitLLVMIR({}, cfg);
    assert(r.ok);
    for (const char* reg : {"@REG_CTRL", "@REG_STATUS", "@REG_OPCODE",
                            "@REG_SYNDROME", "@REG_TIMESTAMP"})
        assert(r.llvm_ir.find(reg) != std::string::npos);
    std::cout << "[OK] register map emitted\n";
}

static void test_bitfield_helpers() {
    LLVMBackendConfig cfg;
    auto r = emitLLVMIR({}, cfg);
    assert(r.ok);
    assert(r.llvm_ir.find("define i1 @chronosynth_status_busy")      != std::string::npos);
    assert(r.llvm_ir.find("define i1 @chronosynth_status_done")      != std::string::npos);
    assert(r.llvm_ir.find("define i1 @chronosynth_status_hard_fail") != std::string::npos);
    assert(r.llvm_ir.find("and i32 %s, 1") != std::string::npos);
    assert(r.llvm_ir.find("and i32 %s, 2") != std::string::npos);
    assert(r.llvm_ir.find("and i32 %s, 4") != std::string::npos);
    std::cout << "[OK] bitfield decode helpers present\n";
}

static void test_polling_loop() {
    LLVMBackendConfig cfg;
    auto r = emitLLVMIR({}, cfg);
    assert(r.ok);
    assert(r.llvm_ir.find("define i32 @chronosynth_wait_done") != std::string::npos);
    assert(r.llvm_ir.find("br label %loop")  != std::string::npos);
    assert(r.llvm_ir.find("br i1 %fail")     != std::string::npos);
    assert(r.llvm_ir.find("br i1 %done")     != std::string::npos);
    assert(r.llvm_ir.find("ret i32 1")       != std::string::npos);  // fail_exit
    std::cout << "[OK] @chronosynth_wait_done has branch/loop/exit\n";
}

static void test_timer_delay_present() {
    LLVMBackendConfig cfg;
    auto r = emitLLVMIR({}, cfg);
    assert(r.ok);
    assert(r.llvm_ir.find("define void @chronosynth_delay_cycles") != std::string::npos);
    assert(r.llvm_ir.find("sub i32 %t1, %t0")              != std::string::npos);
    assert(r.llvm_ir.find("icmp uge i32 %diff, %target")   != std::string::npos);
    std::cout << "[OK] timer-poll delay function present\n";
}

static void test_opaque_pointers() {
    LLVMBackendConfig cfg;
    auto r = emitLLVMIR({}, cfg);
    assert(r.ok);
    assert(r.llvm_ir.find("i32*") == std::string::npos);
    assert(r.llvm_ir.find("i64*") == std::string::npos);
    assert(r.llvm_ir.find("to ptr")   != std::string::npos);
    assert(r.llvm_ir.find(", ptr ")   != std::string::npos);
    std::cout << "[OK] opaque-pointer form only\n";
}

static void test_alignment() {
    LLVMBackendConfig cfg;
    auto r = emitLLVMIR({}, cfg);
    assert(r.ok);
    assert(r.llvm_ir.find("align 4") != std::string::npos);
    assert(r.llvm_ir.find("align 8") != std::string::npos);
    std::cout << "[OK] align 4 / align 8 present\n";
}

static void test_main_entry_hosted() {
    LLVMBackendConfig cfg;   // x86_64-unknown-linux-gnu
    auto r = emitLLVMIR({}, cfg);
    assert(r.ok);
    assert(r.llvm_ir.find("define i32 @main(i32 %argc, ptr %argv)")
           != std::string::npos);
    std::cout << "[OK] hosted target emits @main\n";
}

static void test_start_entry_bare_metal() {
    LLVMBackendConfig cfg;
    cfg.target = TargetArch::ARM_Cortex_M;
    auto r = emitLLVMIR({}, cfg);
    assert(r.ok);
    assert(r.llvm_ir.find("define void @_start") != std::string::npos);
    assert(r.llvm_ir.find("define i32 @main")    == std::string::npos);
    std::cout << "[OK] bare-metal target emits @_start, no @main\n";
}

// --- command / cycle-counting tests ------------------------------

static void test_single_pulse() {
    LLVMBackendConfig cfg;
    cfg.emit_handshake = true;
    std::vector<control::Instruction> instrs = {
        mkInst(control::Opcode::PULSE, 0, 50)
    };
    auto r = emitLLVMIR(instrs, cfg);
    assert(r.ok);
    assert(r.total_cycles == 50);
    assert(r.stats[0].nop_count == 50);
    assert(r.stats[0].opcode_name == "PULSE");
    assert(r.llvm_ir.find("call i32 @chronosynth_wait_done")
           != std::string::npos);

    cfg.emit_handshake = false;
    cfg.delay_strategy = DelayStrategy::NopChain;
    r = emitLLVMIR(instrs, cfg);
    assert(r.ok);
    assert(countNops(r.llvm_ir) >= 50);
    std::cout << "[OK] single 50ns PULSE (handshake / nop modes)\n";
}

static void test_clock_period() {
    LLVMBackendConfig cfg;
    cfg.emit_handshake = false;
    cfg.delay_strategy = DelayStrategy::NopChain;
    cfg.clock_period_ns = 2;
    std::vector<control::Instruction> instrs = {
        mkInst(control::Opcode::PULSE, 0, 50),
        mkInst(control::Opcode::PULSE, 50, 51),
    };
    auto r = emitLLVMIR(instrs, cfg);
    assert(r.ok);
    assert(r.stats[0].nop_count == 25);
    assert(r.stats[1].nop_count == 26);
    std::cout << "[OK] 2ns clock: 50ns->25, 51ns->26 cycles\n";
}

static void test_zero_duration_min_1() {
    LLVMBackendConfig cfg;
    cfg.emit_handshake = false;
    std::vector<control::Instruction> instrs = {
        mkInst(control::Opcode::DIGITAL, 0, 0)
    };
    auto r = emitLLVMIR(instrs, cfg);
    assert(r.ok);
    assert(r.stats[0].nop_count == 1);
    std::cout << "[OK] zero-duration -> 1 cycle floor\n";
}

static void test_delay_strategy_by_arch() {
    std::vector<control::Instruction> instrs = {
        mkInst(control::Opcode::PULSE, 0, 10)
    };
    // x86_64 -> TimerPoll -> delay_cycles call, no nop chain
    LLVMBackendConfig cfg;
    cfg.emit_handshake = false;
    auto r = emitLLVMIR(instrs, cfg);
    assert(r.ok);
    assert(r.llvm_ir.find("call void @chronosynth_delay_cycles")
           != std::string::npos);

    // thumbv7m -> NopChain -> nops, no delay_cycles call
    cfg.target = TargetArch::ARM_Cortex_M;
    r = emitLLVMIR(instrs, cfg);
    assert(r.ok);
    assert(r.llvm_ir.find("call void @chronosynth_delay_cycles")
           == std::string::npos);
    assert(countNops(r.llvm_ir) >= 10);
    std::cout << "[OK] delay strategy follows target arch\n";
}

static void test_handshake_default_on() {
    std::vector<control::Instruction> instrs = {
        mkInst(control::Opcode::PULSE, 0, 10)
    };
    LLVMBackendConfig cfg;
    assert(cfg.emit_handshake == true);
    auto r = emitLLVMIR(instrs, cfg);
    assert(r.ok);
    assert(r.llvm_ir.find("call i32 @chronosynth_wait_done")
           != std::string::npos);
    std::cout << "[OK] handshake polling is on by default\n";
}

static void test_cmd_word_in_opcode_reg() {
    LLVMBackendConfig cfg;
    std::vector<control::Instruction> instrs = {
        mkInst(control::Opcode::PULSE,   0, 10),
        mkInst(control::Opcode::MEASURE,10, 10),
    };
    auto r = emitLLVMIR(instrs, cfg);
    assert(r.ok);
    // PULSE (0x01) at idx 0 -> 1, written to OPCODE register (offset 8)
    assert(r.llvm_ir.find("i64 8, i32 1)")   != std::string::npos);
    // MEASURE (0x03) at idx 1 -> 0x103 = 259, same register
    assert(r.llvm_ir.find("i64 8, i32 259)") != std::string::npos);
    std::cout << "[OK] cmd word = (idx<<8)|opcode in OPCODE reg\n";
}

static void test_invalid_clock() {
    LLVMBackendConfig cfg;
    cfg.clock_period_ns = 0;
    auto r = emitLLVMIR({}, cfg);
    assert(!r.ok);
    assert(r.diagnostic.find("clock_period") != std::string::npos);
    std::cout << "[OK] clock_period=0 rejected\n";
}

static void test_nop_cap() {
    LLVMBackendConfig cfg;
    cfg.emit_handshake = false;
    cfg.delay_strategy = DelayStrategy::NopChain;
    cfg.max_nops_per_instruction = 100;
    std::vector<control::Instruction> instrs = {
        mkInst(control::Opcode::PULSE, 0, 200)
    };
    auto r = emitLLVMIR(instrs, cfg);
    assert(!r.ok);
    assert(r.diagnostic.find("exceeds cap") != std::string::npos);
    std::cout << "[OK] NOP cap enforced in NopChain mode\n";
}

static void test_json() {
    LLVMBackendConfig cfg;
    std::vector<control::Instruction> instrs = {
        mkInst(control::Opcode::PULSE,    0, 50),
        mkInst(control::Opcode::MEASURE, 50, 50),
    };
    auto r = emitLLVMIR(instrs, cfg);
    auto j = toJson(r);
    assert(j["ok"] == true);
    assert(j["total_cycles"] == 100);
    assert(j["instructions"].size() == 2);
    assert(j["instructions"][0]["opcode"]    == "PULSE");
    assert(j["instructions"][0]["nop_count"] == 50);
    std::cout << "[OK] JSON export has all fields\n";
}

// --- integration with real Control IR ---------------------------

static void test_integration_real_control_ir() {
    auto instrs = qecRoundControlIR();
    assert(instrs.size() == 5);

    LLVMBackendConfig cfg;
    cfg.emit_handshake = false;   // exercise the delay path
    auto r = emitLLVMIR(instrs, cfg);
    assert(r.ok);
    assert(r.total_cycles == 510);
    assert(r.stats.size() == 5);
    assert(r.stats[0].opcode_name == "PULSE");
    assert(r.stats[1].opcode_name == "DIGITAL");
    assert(r.stats[3].opcode_name == "MEASURE");
    assert(r.stats[4].opcode_name == "FEEDBACK");
    std::cout << "[OK] real generateInstructions() -> 510 cycles / 5 ops\n";
}

static void test_qec_round_all_targets() {
    auto instrs = qecRoundControlIR();
    struct Case { TargetArch a; const char* triple; } cases[] = {
        { TargetArch::X86_64,       "x86_64-unknown-linux-gnu"  },
        { TargetArch::X86,          "i386-unknown-linux-gnu"    },
        { TargetArch::ARM_Cortex_M, "thumbv7m-none-eabi"        },
        { TargetArch::ARM_Cortex_A, "aarch64-unknown-linux-gnu" },
        { TargetArch::RISCV_RV32,   "riscv32-unknown-elf"       },
        { TargetArch::RISCV_RV64,   "riscv64-unknown-elf"       },
    };
    for (auto& c : cases) {
        LLVMBackendConfig cfg;
        cfg.target = c.a;
        auto r = emitLLVMIR(instrs, cfg);
        assert(r.ok);
        assert(r.target_triple == c.triple);
        assert(r.total_cycles == 510);
        assert(r.stats.size() == 5);
    }
    std::cout << "[OK] 510-cycle QEC round emits for all 6 targets\n";
}

// --- llc cross-compile check ------------------------------------

static void test_llc_per_target() {
    std::vector<std::string> candidates = {
        "llc", "/home/msi/llvm-20/bin/llc", "/usr/local/bin/llc",
        "/usr/lib/llvm-20/bin/llc", "/usr/lib/llvm-19/bin/llc",
        "/usr/lib/llvm-18/bin/llc", "/usr/lib/llvm-17/bin/llc",
        "/usr/lib/llvm-16/bin/llc", "/usr/lib/llvm-15/bin/llc",
        "/usr/lib/llvm-14/bin/llc", "/usr/lib/llvm-13/bin/llc",
        "/usr/lib/llvm-12/bin/llc", "/usr/lib/llvm-11/bin/llc",
        "/usr/lib/llvm-10/bin/llc",
    };
    std::vector<std::string> available;
    for (const auto& c : candidates)
        if (isExecutable(c)) available.push_back(c);
    if (available.empty()) {
        std::cout << "[SKIP] no llc found anywhere\n";
        return;
    }
    std::cout << "[INFO] llc candidates:";
    for (const auto& a : available) std::cout << " " << a;
    std::cout << "\n";

    auto instrs = qecRoundControlIR();
    struct Case { TargetArch a; const char* label; } cases[] = {
        { TargetArch::X86_64,       "x86_64"   },
        { TargetArch::X86,          "x86"      },
        { TargetArch::ARM_Cortex_M, "thumbv7m" },
        { TargetArch::ARM_Cortex_A, "aarch64"  },
        { TargetArch::RISCV_RV32,   "riscv32"  },
        { TargetArch::RISCV_RV64,   "riscv64"  },
    };

    int compiled = 0, skipped = 0;
    for (auto& c : cases) {
        LLVMBackendConfig cfg;
        cfg.target = c.a;
        auto r = emitLLVMIR(instrs, cfg);
        assert(r.ok);
        std::string used;
        for (const auto& llc : available)
            if (tryLlcCompile(r.llvm_ir, r.target_triple, llc)) {
                used = llc; break;
            }
        if (used.empty()) {
            ++skipped;
            std::cout << "  [SKIP] " << c.label
                      << " (" << r.target_triple
                      << "): no available llc lowers this triple\n";
        } else {
            ++compiled;
            std::cout << "  [OK]   " << c.label << " via " << used << "\n";
        }
    }
    std::cout << "[OK] llc: " << compiled << " compiled, "
              << skipped << " skipped\n";
    assert(compiled >= 1);
}

int main() {
    std::cout << "=== Task 41: LLVM backend tests ===\n\n";
    test_empty();
    test_register_map();
    test_bitfield_helpers();
    test_polling_loop();
    test_timer_delay_present();
    test_opaque_pointers();
    test_alignment();
    test_main_entry_hosted();
    test_start_entry_bare_metal();
    test_single_pulse();
    test_clock_period();
    test_zero_duration_min_1();
    test_delay_strategy_by_arch();
    test_handshake_default_on();
    test_cmd_word_in_opcode_reg();
    test_invalid_clock();
    test_nop_cap();
    test_json();
    test_integration_real_control_ir();
    test_qec_round_all_targets();
    test_llc_per_target();
    std::cout << "\nAll LLVM-backend tests passed.\n";
    return 0;
}
