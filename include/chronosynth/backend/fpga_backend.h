#ifndef CHRONOSYNTH_BACKEND_FPGA_BACKEND_H
#define CHRONOSYNTH_BACKEND_FPGA_BACKEND_H

#include <mockturtle/networks/xag.hpp>

#include "chronosynth/control/pipeline_extractor.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace chronosynth::backend {

// ---------------------------------------------------------------------
// Task 39 – FPGA backend.
//
// Consumes an XAG and emits structural SystemVerilog that Yosys can
// synthesize.  Every XAG gate becomes one `assign w_<node> = <expr>;`,
// which Yosys then LUT-maps during `abc -lut <k>`.
//
// The FSM walks one state per group of gates and enforces a hard *cycle*
// budget per state.  A `hard_fail` flag latches high if any state runs
// over budget without `op_ready` firing.
//
// The design also instantiates the same busy-mask arbiter described in
// chronosynth::arbitration; there is only one description of that
// logic, and this backend embeds its body inline.
// ---------------------------------------------------------------------

struct FsmState {
    uint32_t              id            = 0;

    // Hard budget, in *clock cycles*.  The emitted FSM increments
    // cycle_count once per rising edge of clk and latches hard_fail if
    // cycle_count ever exceeds this value while the state is active.
    // Must be > 0.
    uint32_t              budget_cycles = 1;

    // XAG node indices evaluated while this state is active.
    std::vector<uint32_t> gate_ids;
};

struct BackendConfig {
    uint32_t    num_arb_channels = 4;    // priority encoder width
    uint32_t    clock_period_ns  = 1;    // ns per FSM clock cycle
    std::string module_prefix    = "chronosynth";
    bool        emit_arbiter     = true; // set false for gate-only designs
};

struct BackendProgram {
    std::string             module_name;
    BackendConfig           config;
    mockturtle::xag_network xag;
    std::vector<FsmState>   states;
};

// Partition the XAG's gates into FSM states in topological order.
// Every state is granted the same cycle budget.
BackendProgram buildProgram(
    const mockturtle::xag_network& xag,
    uint32_t gates_per_state          = 4,
    uint32_t budget_cycles_per_state  = 200,
    const BackendConfig& cfg          = {},
    const std::string& module_name    = "chronosynth_backend");

// Throws std::runtime_error on: no states, zero budget, bad gate index,
// a state that references a non-gate (PI or constant), or a zero clock
// period in the config.
void validateProgram(const BackendProgram& p);

// ---------------------------------------------------------------------
// PipelineExtractor-aware variant.
//
// Each pipeline stage becomes one FSM state.  The stage's delay (in ns)
// is converted to a cycle budget by dividing by cfg.clock_period_ns
// and rounding up, with a floor of 1 cycle.  Gates not referenced by
// any stage are appended to a final "cleanup" state so nothing is
// silently dropped.
// ---------------------------------------------------------------------
BackendProgram buildProgramFromPipeline(
    const mockturtle::xag_network& xag,
    const control::PipelinedDesign& design,
    const std::unordered_map<uint64_t, std::vector<uint32_t>>& op_to_gate_ids,
    const BackendConfig& cfg       = {},
    const std::string& module_name = "chronosynth_backend");

// Emit structural SystemVerilog.  Calls validateProgram first.
// Throws std::invalid_argument if cfg.emit_arbiter is set and the FSM
// has more states than arbiter channels (states would alias).
std::string emitFpgaVerilog(const BackendProgram& p);

// Non-throwing wrapper.  On success, ok=true and verilog is populated.
// On failure, ok=false and diagnostic describes the problem.
struct BackendResult {
    bool        ok = false;
    std::string verilog;
    std::string diagnostic;
};
BackendResult generateBackend(const BackendProgram& p);

// ---------------------------------------------------------------------
// Software evaluator.
//
// Evaluates the same structural netlist that emitFpgaVerilog would emit,
// in C++, for a given PI assignment.
// ---------------------------------------------------------------------
bool evaluateProgram(const BackendProgram& p,
                     const std::vector<bool>& pi_values);

} // namespace chronosynth::backend

#endif
