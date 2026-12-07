#ifndef CHRONOSYNTH_HARDWARE_CHIR_TO_VERILOG_H
#define CHRONOSYNTH_HARDWARE_CHIR_TO_VERILOG_H

#include "chronosynth/control/control_ir_generator.h"
#include "chronosynth/hardware/basys3_config.h"

#include <cstdint>
#include <string>
#include <vector>

namespace chronosynth::hardware {

// ---------------------------------------------------------------------
// Tasks 54, 56, 57, 58, 59, 60 — Control-IR to Verilog backend.
//
// Consumes the dense `std::vector<control::Instruction>` produced by
// control::generateInstructions() (or insertWaitInstructions()), and
// emits a synthesizable SystemVerilog top module targeting Basys 3:
//
//   * UART RX/TX for host COMMAND / ACK exchange (Phase 4 protocol)
//   * CTRL / STATUS / OPCODE / SYNDROME / TIMESTAMP register map that
//     matches include/chronosynth/backend/llvm_backend.h:regs
//   * Embedded instruction table (one entry per Instruction)
//   * Cycle-accurate execution per instruction, calibrated from
//     duration_ns and the 100 MHz clock (10 ns/cycle)
//   * Reset / busy / done / timeout / hard_fail signalling
//
// Supported opcodes (Task 56):
//   DIGITAL  – drive digital_out[q] for duration_ns cycles
//   WAIT     – pure cycle wait
//   FEEDBACK – wait for meas_valid, latch meas_in into feedback reg,
//              then hold for the residual duration
// PULSE / MEASURE / MERGE are reserved; the emitted FSM treats them as
// pass-through no-ops in v1 so the design still finishes.
// ---------------------------------------------------------------------

struct ChirToVerilogConfig {
    // Board / clock / UART
    uint64_t    clk_hz         = Basys3Config::kSystemClockHz;
    uint64_t    uart_baud      = Basys3Config::kUartBaud;
    std::string module_prefix  = "chronosynth";

    // Clock period is derived, but can be overridden for simulation.
    uint64_t    clock_period_ns = 10;   // 100 MHz default

    // Timeout slack in cycles: an instruction fails if the executed
    // cycle count exceeds (duration_ns / clock_period_ns + slack).
    uint32_t    timeout_slack_cycles = 100;

    // Emit the Basys 3 wrapper (clk pin names, reset synchronizer,
    // LEDs).  Set false to emit only the core, for embedding in a
    // larger design or for testbenches that drive clk directly.
    bool        emit_basys3_wrapper = true;

    // Number of digital output channels (matches Basys3Config).
    uint32_t    num_digital_out = Basys3Config::kNumDigitalOut;

    // Number of measurement bits latched on FEEDBACK.
    uint32_t    num_measurement_bits = Basys3Config::kNumMeasurementIn;
};

struct ChirToVerilogResult {
    bool         ok = false;
    std::string  sv;
    std::string  diagnostic;
    // Conservative post-synthesis estimates (LUT6s, FFs) so a caller
    // can reject a design before invoking nextpnr.
    uint64_t     estimated_luts = 0;
    uint64_t     estimated_fps  = 0;
    uint32_t     num_instructions = 0;
};

// Emit the full SystemVerilog text.
//
// `module_override` (optional) replaces cfg.module_prefix on a
// per-call basis.  Tests use it so artifacts in /tmp don't collide
// (test_single_wait_basys3_top vs test_qec_round_basys3_top), and
// callers that emit several variants from the same config can too.
ChirToVerilogResult generateChirVerilog(
    const std::vector<control::Instruction>& instructions,
    const ChirToVerilogConfig& cfg = {},
    const std::string& module_override = {});

// Convenience: emit and write to `path`.  Throws std::runtime_error on
// failure — the caller is expected to have already checked ok.
void writeChirVerilog(
    const std::vector<control::Instruction>& instructions,
    const std::string& path,
    const ChirToVerilogConfig& cfg = {},
    const std::string& module_override = {});

} // namespace chronosynth::hardware

#endif
