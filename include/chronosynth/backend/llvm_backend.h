#ifndef CHRONOSYNTH_BACKEND_LLVM_BACKEND_H
#define CHRONOSYNTH_BACKEND_LLVM_BACKEND_H

#include "chronosynth/control/control_ir_generator.h"

#include <cstdint>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace chronosynth::backend::llvm {

// ---------------------------------------------------------------------
// Task 41 – LLVM backend.
//
// Consumes the Control IR (time-indexed instruction list) emitted by
// control::generateInstructions() and produces LLVM IR text targeting
// x86 / ARM Cortex (M and A) / RISC-V.
//
// Register map (assumes a bus-slave wrapper around Task 39's FPGA FSM):
//
//   CTRL      w: bit 0 = start      (write 1 to begin an operation)
//   STATUS    r: bit 0 = busy       (FPGA currently executing)
//                bit 1 = done       (FSM reached last state)
//                bit 2 = hard_fail  (FSM latched a budget overrun)
//   OPCODE    w: bits[7:0]   opcode
//                bits[31:8]  instruction index (into the Control IR table)
//   SYNDROME  r: bits[23:0]  latest syndrome readout
//   TIMESTAMP r: free-running cycle counter at FPGA clock, wraps mod 2^32
//
// Delay strategy:
//   * TimerPoll  – for out-of-order cores (x86, Cortex-A).  Reads
//                  TIMESTAMP in a polling loop until `target` cycles
//                  have elapsed.  Precise regardless of ILP because
//                  the FPGA (in-order, single-clock-domain) counts.
//   * NopChain   – for in-order cores (Cortex-M, RV32/RV64).  Emits
//                  NOPs, which really do cost 1 cycle each there.
//
// Handshake (default ON): each emitted operation writes the command,
// asserts START, then polls STATUS.DONE via @chronosynth_wait_done().
// If STATUS.HARD_FAIL is seen, the op returns 1 and @chronosynth_run
// propagates the error to the entry point.  This is what couples
// Task 41 to Task 39's actual FSM signals.
// ---------------------------------------------------------------------

enum class TargetArch : uint8_t {
    X86_64,
    X86,
    ARM_Cortex_M,   // thumbv7m
    ARM_Cortex_A,   // aarch64
    RISCV_RV32,
    RISCV_RV64,
};

enum class DelayStrategy : uint8_t {
    Auto,       // resolved by target arch (see defaultDelayFor)
    NopChain,
    TimerPoll,
};

const char* targetArchName(TargetArch a);
const char* targetTriple(TargetArch a);
DelayStrategy defaultDelayFor(TargetArch a);

namespace regs {
    constexpr uint64_t CTRL      = 0x00;
    constexpr uint64_t STATUS    = 0x04;
    constexpr uint64_t OPCODE    = 0x08;
    constexpr uint64_t SYNDROME  = 0x0C;
    constexpr uint64_t TIMESTAMP = 0x10;
}

struct LLVMBackendConfig {
    TargetArch    target          = TargetArch::X86_64;
    DelayStrategy delay_strategy  = DelayStrategy::Auto;
    bool          emit_handshake  = true;   // poll FPGA done; error on hard_fail
    bool          emit_entry      = true;   // emit @main or @_start
    uint64_t      clock_period_ns = 1;
    uint64_t      mmio_base       = 0x40000000ULL;
    uint64_t      max_nops_per_instruction = 100000;
    std::string   module_name     = "chronosynth_control";
};

struct LLVMInstructionStats {
    uint64_t    start_time_ns = 0;
    uint64_t    duration_ns   = 0;
    uint64_t    nop_count     = 0;   // nominal cycles (informational in handshake mode)
    std::string opcode_name;
};

struct LLVMEmitResult {
    bool                              ok = false;
    std::string                       llvm_ir;
    std::string                       target_triple;
    std::string                       diagnostic;
    std::vector<LLVMInstructionStats> stats;
    uint64_t                          total_cycles = 0;
};

LLVMEmitResult emitLLVMIR(
    const std::vector<control::Instruction>& instructions,
    const LLVMBackendConfig& cfg);

nlohmann::json toJson(const LLVMEmitResult& r);

uint64_t nsToCycles(uint64_t ns, uint64_t clock_period_ns);

} // namespace chronosynth::backend::llvm

#endif
