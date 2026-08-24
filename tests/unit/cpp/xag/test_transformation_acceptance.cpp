#include <iostream>
#include <cassert>
#include <mockturtle/networks/xag.hpp>
#include <mockturtle/views/depth_view.hpp>
#include <chronosynth/xag/transformation_acceptance.h>
#include <chronosynth/xag/rtl_optimizer.h>

int main() {
    // Build a simple XAG: y = (x0 & x1) ^ x2
    mockturtle::xag_network xag;
    auto a = xag.create_pi();
    auto b = xag.create_pi();
    auto c = xag.create_pi();
    auto and_node = xag.create_and(a, b);
    auto xor_node = xag.create_xor(and_node, c);
    xag.create_po(xor_node);
    
    // Build a worse candidate: add an extra AND gate that increases depth and gate count
    mockturtle::xag_network worse;
    auto wa = worse.create_pi();
    auto wb = worse.create_pi();
    auto wc = worse.create_pi();
    auto wand1 = worse.create_and(wa, wb);
    auto wxor1 = worse.create_xor(wand1, wc);
    // Add an extra AND that uses wxor1 and wc, increasing depth and AND count
    auto w_extra_and = worse.create_and(wxor1, wc);
    auto w_xor2 = worse.create_xor(w_extra_and, wxor1);
    worse.create_po(w_xor2);
    
    chronosynth::xag::XAGOptimizer opt;
    double cost_orig = opt.computeCost(xag);
    double cost_worse = opt.computeCost(worse);
    std::cout << "Original cost: " << cost_orig << std::endl;
    std::cout << "Worse cost: " << cost_worse << std::endl;
    
    // Ensure worse cost is actually higher
    assert(cost_worse > cost_orig);
    
    bool accept = chronosynth::xag::should_accept_transformation(xag, worse);
    std::cout << "Accept: " << accept << std::endl;
    assert(!accept);  // should not accept a worse candidate
    
    std::cout << "All tests passed.\n";
    return 0;
}
