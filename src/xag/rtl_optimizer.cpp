#include "chronosynth/xag/rtl_optimizer.h"
#include <mockturtle/algorithms/cleanup.hpp>
#include <mockturtle/views/depth_view.hpp>
#include "chronosynth/xag/path_compression.h"
#include <algorithm>

namespace chronosynth::xag {

XAGOptimizer::XAGOptimizer(const OptimizationWeights& weights) : weights_(weights) {}

uint32_t XAGOptimizer::computeAndCount(const mockturtle::xag_network& xag) {
    uint32_t ands = 0;
    xag.foreach_gate([&](auto node) {
        if (xag.is_and(node)) ++ands;
    });
    return ands;
}

uint32_t XAGOptimizer::computeDepth(const mockturtle::xag_network& xag) {
    mockturtle::depth_view depth{xag};
    uint32_t max_depth = 0;
    xag.foreach_po([&](auto const& po) {
        auto node = xag.get_node(po);
        max_depth = std::max(max_depth, depth.level(node));
    });
    return max_depth;
}

uint32_t XAGOptimizer::computeFanoutPenalty(const mockturtle::xag_network& xag) {
    uint32_t penalty = 0;
    xag.foreach_node([&](auto node) {
        if (xag.is_constant(node) || xag.is_pi(node)) return;
        uint32_t fanout = xag.fanout_size(node);
        if (fanout > 1) penalty += (fanout - 1);
    });
    return penalty;
}

// Improved LUT estimate: assume each gate with <=6 inputs is one LUT,
// larger fan-in requires additional LUTs (roughly one per extra 6 inputs).
uint32_t XAGOptimizer::computeLUTEstimate(const mockturtle::xag_network& xag) {
    uint32_t luts = 0;
    xag.foreach_gate([&](auto node) {
        uint32_t fanin = 0;
        xag.foreach_fanin(node, [&](auto const&) { ++fanin; });
        if (fanin <= 6) {
            ++luts;
        } else {
            // Each 6-input LUT can cover up to 6 inputs
            luts += (fanin + 5) / 6;
        }
    });
    return luts;
}

double XAGOptimizer::computeCost(const mockturtle::xag_network& xag) {
    uint32_t ands = computeAndCount(xag);
    uint32_t depth = computeDepth(xag);
    uint32_t fanout_penalty = computeFanoutPenalty(xag);
    uint32_t lut_est = computeLUTEstimate(xag);
    
    const double depth_norm = 100.0;
    const double fanout_norm = 1000.0;
    const double ands_norm = 100.0;
    const double lut_norm = 100.0;
    
    double t_cost = static_cast<double>(ands) / ands_norm;
    double latency_cost = (static_cast<double>(depth) / depth_norm) +
                          (static_cast<double>(fanout_penalty) / fanout_norm);
    double lut_cost = static_cast<double>(lut_est) / lut_norm;
    
    return weights_.t_count_weight * t_cost +
           weights_.latency_weight * latency_cost +
           weights_.lut_weight * lut_cost;
}

std::pair<mockturtle::xag_network, OptimizationStats> XAGOptimizer::optimize(const mockturtle::xag_network& xag) {
    OptimizationStats stats;
    stats.original_gates = xag.num_gates();
    stats.original_and_gates = computeAndCount(xag);
    stats.original_depth = computeDepth(xag);
    stats.original_cost = computeCost(xag);
    
    mockturtle::xag_network opt = xag_path_compression(xag);
    
    stats.optimized_gates = opt.num_gates();
    stats.optimized_and_gates = computeAndCount(opt);
    stats.optimized_depth = computeDepth(opt);
    stats.optimized_cost = computeCost(opt);
    
    return {opt, stats};
}

} // namespace chronosynth::xag
