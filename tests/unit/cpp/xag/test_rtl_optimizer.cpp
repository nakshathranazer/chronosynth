#include <iostream>
#include <cassert>
#include <mockturtle/networks/xag.hpp>
#include <kitty/constructors.hpp>
#include <mockturtle/algorithms/exact_mc_synthesis.hpp>
#include <chronosynth/xag/rtl_optimizer.h>

using namespace mockturtle;
using namespace chronosynth::xag;

int main() {
    // 3‑input majority function
    kitty::dynamic_truth_table tt(3);
    kitty::create_majority(tt);
    
    exact_mc_synthesis_params ps;
    ps.verbose = false;
    auto xag = exact_mc_synthesis<xag_network, bill::solvers::z3>(tt, ps);
    assert(xag.num_gates() > 0);
    
    XAGOptimizer optimizer;
    double initial_cost = optimizer.computeCost(xag);
    std::cout << "Initial cost: " << initial_cost << "\n";
    
    auto [optimized, stats] = optimizer.optimize(xag);
    std::cout << "Optimized cost: " << stats.optimized_cost << "\n";
    std::cout << "Gates: " << stats.original_gates << " -> " << stats.optimized_gates << "\n";
    
    // Verify correctness
    default_simulator<kitty::dynamic_truth_table> sim(tt.num_vars());
    auto sim_original = simulate<kitty::dynamic_truth_table>(xag, sim);
    auto sim_optimized = simulate<kitty::dynamic_truth_table>(optimized, sim);
    assert(sim_original[0] == sim_optimized[0]);
    std::cout << "Functional equivalence verified.\n";
    
    // Cost should not increase significantly
    assert(stats.optimized_cost <= initial_cost + 0.01);
    return 0;
}
