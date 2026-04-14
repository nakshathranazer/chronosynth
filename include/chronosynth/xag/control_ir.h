#ifndef CHRONOSYNTH_XAG_CONTROL_IR_H
#define CHRONOSYNTH_XAG_CONTROL_IR_H

#include <mockturtle/networks/xag.hpp>
#include <string>
#include <cstdint>

namespace chronosynth::xag {

struct ControlIRBlock {
    std::string name;                  // block identifier
    uint64_t estimated_latency_ns;     // depth * clock_period_ns
    uint64_t lut_estimate;             // number of LUTs (gates)
    uint64_t ancilla_qubits;           // number of ancilla qubits (AND gates)
    uint64_t deadline_ns;              // timing deadline (configurable)
    std::string verilog_file;          // source Verilog file
    // Additional metrics from Chronosynth
    uint32_t num_gates;
    uint32_t num_ands;
    uint32_t depth;
    uint32_t feedforward_nodes;
    double rtl_cost;
};

// Export the XAG as a Control‑Annotated IR JSON file.
// clock_period_ns: time per logic level (default 1 ns)
// deadline_ns: optional deadline (default 1000 ns)
void export_control_ir(const mockturtle::xag_network& xag,
                       const std::string& json_output,
                       const std::string& block_name = "oracle",
                       uint64_t clock_period_ns = 1,
                       uint64_t deadline_ns = 1000);

} // namespace chronosynth::xag

#endif
