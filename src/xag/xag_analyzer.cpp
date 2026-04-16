#include <iostream>
#include <string>
#include <mockturtle/networks/xag.hpp>
#include <mockturtle/io/verilog_reader.hpp>
#include <lorina/verilog.hpp>
#include <chronosynth/xag/feedforward_detector.h>
#include <chronosynth/xag/rtl_optimizer.h>
#include <nlohmann/json.hpp>
#include "chronosynth/xag/congestion_model.h"

using json = nlohmann::json;

int main(int argc, char* argv[]) {
    if (argc != 2) {
        std::cerr << "Usage: " << argv[0] << " <verilog_file.v>\n";
        return 1;
    }
    std::string filename = argv[1];
    mockturtle::xag_network xag;
    if (lorina::read_verilog(filename, mockturtle::verilog_reader(xag)) != lorina::return_code::success) {
        std::cerr << "Failed to read Verilog file: " << filename << "\n";
        return 1;
    }
    uint32_t num_pis = xag.num_pis();
    std::vector<uint32_t> meas_inputs = (num_pis > 0) ? std::vector<uint32_t>{num_pis - 1} : std::vector<uint32_t>();
    auto ff_nodes = chronosynth::xag::find_feedforward_regions(xag, meas_inputs);
    
    chronosynth::xag::XAGOptimizer optimizer;
    double cost = optimizer.computeCost(xag);
    uint32_t ands = optimizer.computeAndCount(xag);
    uint32_t depth = optimizer.computeDepth(xag);
    
    json j;
    j["num_gates"] = xag.num_gates();
    j["num_ands"] = ands;
    j["depth"] = depth;
    j["feedforward_nodes"] = ff_nodes.size();
    j["rtl_cost"] = cost;
    auto congestion = chronosynth::xag::compute_congestion_metrics(xag);
    j["fanout_penalty"] = congestion.fanout_penalty;
    j["avg_manhattan_distance"] = congestion.avg_manhattan_distance;
    j["memory_port_penalty"] = congestion.memory_port_penalty;
    std::cout << j.dump(2) << std::endl;
    return 0;
}
#include "chronosynth/xag/congestion_model.h"
