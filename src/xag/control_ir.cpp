#include "chronosynth/xag/control_ir.h"
#include "chronosynth/xag/feedforward_detector.h"
#include "chronosynth/xag/rtl_optimizer.h"
#include "chronosynth/xag/feedforward_detector.h"
#include "chronosynth/xag/feedforward_detector.h"
#include "chronosynth/xag/feedforward_detector.h"
#include <nlohmann/json.hpp>
#include <fstream>

namespace chronosynth::xag {

void export_control_ir(const mockturtle::xag_network& xag,
                       const std::string& json_output,
                       const std::string& block_name,
                       uint64_t clock_period_ns,
                       uint64_t deadline_ns) {
    // Compute Chronosynth metrics
    uint32_t num_pis = xag.num_pis();
    std::vector<uint32_t> meas_inputs = (num_pis > 0) ? std::vector<uint32_t>{num_pis - 1} : std::vector<uint32_t>();
    auto ff_nodes = find_feedforward_regions(xag, meas_inputs);
    XAGOptimizer optimizer;
    double cost = optimizer.computeCost(xag);
    uint32_t ands = optimizer.computeAndCount(xag);
    uint32_t depth = optimizer.computeDepth(xag);
    uint32_t num_gates = xag.num_gates();

    // Annotations
    ControlIRBlock block;
    block.name = block_name;
    block.estimated_latency_ns = depth * clock_period_ns;
    block.lut_estimate = num_gates;           // each gate → one LUT (rough)
    block.ancilla_qubits = ands;              // each AND gate may need an ancilla
    block.deadline_ns = deadline_ns;
    block.verilog_file = "";                  // not stored here, but could be added
    block.num_gates = num_gates;
    block.num_ands = ands;
    block.depth = depth;
    block.feedforward_nodes = ff_nodes.size();
    block.rtl_cost = cost;

    // Build JSON
    nlohmann::json j;
    j["block_name"] = block.name;
    j["estimated_latency_ns"] = block.estimated_latency_ns;
    j["lut_estimate"] = block.lut_estimate;
    j["ancilla_qubits"] = block.ancilla_qubits;
    j["deadline_ns"] = block.deadline_ns;
    j["verilog_file"] = block.verilog_file;
    j["num_gates"] = block.num_gates;
    j["num_ands"] = block.num_ands;
    j["depth"] = block.depth;
    j["feedforward_nodes"] = block.feedforward_nodes;
    j["rtl_cost"] = block.rtl_cost;

    // Write to file
    std::ofstream os(json_output);
    if (!os.is_open()) {
        throw std::runtime_error("Cannot open output file: " + json_output);
    }
    os << j.dump(2) << std::endl;
}

} // namespace chronosynth::xag
