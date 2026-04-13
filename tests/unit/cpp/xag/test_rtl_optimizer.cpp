#include <iostream>
#include <cassert>
#include <mockturtle/networks/xag.hpp>
#include <chronosynth/xag/rtl_optimizer.h>

using namespace mockturtle;
using namespace chronosynth::xag;

int main() {
    // Build a simple XAG: y = (x0 & x1) ^ x2
    xag_network xag;
    auto a = xag.create_pi();  // x0
    auto b = xag.create_pi();  // x1
    auto c = xag.create_pi();  // x2
    auto and_node = xag.create_and(a, b);
    auto xor_node = xag.create_xor(and_node, c);
    xag.create_po(xor_node);
    
    XAGOptimizer optimizer;
    double cost = optimizer.computeCost(xag);
    uint32_t ands = optimizer.computeAndCount(xag);
    uint32_t depth = optimizer.computeDepth(xag);
    uint32_t gates = xag.num_gates();
    
    std::cout << "Cost: " << cost << "\n";
    std::cout << "AND gates: " << ands << "\n";
    std::cout << "Depth: " << depth << "\n";
    std::cout << "Total gates: " << gates << "\n";
    
    // Sanity checks
    assert(ands == 1);
    assert(depth >= 2);  // AND then XOR
    assert(gates == 2);  // one AND, one XOR
    assert(cost > 0.0 && cost < 1.0);
    
    std::cout << "All tests passed.\n";
    return 0;
}
