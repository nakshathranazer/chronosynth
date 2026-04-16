#include "chronosynth/xag/transformation_acceptance.h"
#include "chronosynth/xag/rtl_optimizer.h"

namespace chronosynth::xag {

bool should_accept_transformation(const mockturtle::xag_network& current,
                                  const mockturtle::xag_network& candidate,
                                  double tolerance) {
    // Compute RTL‑aware cost for both networks
    XAGOptimizer optimizer;
    double current_cost = optimizer.computeCost(current);
    double candidate_cost = optimizer.computeCost(candidate);
    
    // Accept only if candidate cost is strictly lower (with tolerance)
    return candidate_cost < current_cost - tolerance;
}

} // namespace chronosynth::xag
