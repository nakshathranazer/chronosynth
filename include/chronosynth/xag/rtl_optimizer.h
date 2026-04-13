#ifndef CHRONOSYNTH_XAG_RTL_OPTIMIZER_H
#define CHRONOSYNTH_XAG_RTL_OPTIMIZER_H

#include <mockturtle/networks/xag.hpp>
#include <cstdint>
#include <utility>

namespace chronosynth::xag {

struct OptimizationWeights {
    double t_count_weight = 0.4;
    double latency_weight = 0.4;
    double lut_weight = 0.2;
};

struct OptimizationStats {
    uint32_t original_gates;
    uint32_t optimized_gates;
    uint32_t original_and_gates;
    uint32_t optimized_and_gates;
    uint32_t original_depth;
    uint32_t optimized_depth;
    double original_cost;
    double optimized_cost;
};

class XAGOptimizer {
public:
    explicit XAGOptimizer(const OptimizationWeights& weights = OptimizationWeights());
    
    double computeCost(const mockturtle::xag_network& xag);
    std::pair<mockturtle::xag_network, OptimizationStats> optimize(const mockturtle::xag_network& xag);
    
    // Public helper methods (used by analyzer)
    uint32_t computeAndCount(const mockturtle::xag_network& xag);
    uint32_t computeDepth(const mockturtle::xag_network& xag);
    uint32_t computeFanoutPenalty(const mockturtle::xag_network& xag);
    uint32_t computeLUTEstimate(const mockturtle::xag_network& xag);
    
private:
    OptimizationWeights weights_;
};

} // namespace chronosynth::xag

#endif
