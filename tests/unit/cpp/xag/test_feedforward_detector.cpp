#include <iostream>
#include <cassert>
#include <mockturtle/networks/xag.hpp>
#include <kitty/constructors.hpp>
#include <chronosynth/xag/feedforward_detector.h>

using namespace mockturtle;
using namespace chronosynth::xag;

int main() {
    // Build a simple XAG: y = (x0 & x1) ^ x2
    xag_network xag;
    auto a = xag.create_pi();  // x0
    auto b = xag.create_pi();  // x1
    auto c = xag.create_pi();  // x2 (measurement input)
    auto and_node = xag.create_and(a, b);
    auto xor_node = xag.create_xor(and_node, c);
    xag.create_po(xor_node);
    
    // Test truth table extraction for the xor_node
    uint64_t tt = compute_node_truth_table(xag, xor_node, 3);
    uint64_t expected = 0;
    for (uint32_t i = 0; i < 8; ++i) {
        uint32_t x0 = (i >> 0) & 1;
        uint32_t x1 = (i >> 1) & 1;
        uint32_t x2 = (i >> 2) & 1;
        bool out = ((x0 & x1) ^ x2);
        if (out) expected |= (1ull << i);
    }
    assert(tt == expected);
    std::cout << "Truth table extraction OK.\n";
    
    // Feedforward detection: mark input index 2 (x2) as measurement
    std::vector<uint32_t> meas_inputs = {2};
    auto ff_nodes = find_feedforward_regions(xag, meas_inputs);
    assert(ff_nodes.size() == 2);
    assert(ff_nodes.count(c) == 1);
    assert(ff_nodes.count(xor_node) == 1);
    assert(ff_nodes.count(and_node) == 0);
    std::cout << "Feedforward region detection OK.\n";
    return 0;
}
