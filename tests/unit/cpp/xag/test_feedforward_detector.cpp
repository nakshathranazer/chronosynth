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
    auto a = xag.create_pi();  // x0 (signal)
    auto b = xag.create_pi();  // x1
    auto c = xag.create_pi();  // x2 (measurement input)
    auto and_node_sig = xag.create_and(a, b);
    auto xor_node_sig = xag.create_xor(and_node_sig, c);
    xag.create_po(xor_node_sig);
    
    // Convert signals to node IDs
    auto and_node = xag.get_node(and_node_sig);
    auto xor_node = xag.get_node(xor_node_sig);
    auto c_node = xag.get_node(c);
    
    // Truth table extraction
    uint64_t tt = compute_node_truth_table(xag, xor_node, 3);
    std::cout << "Truth table extraction returned: " << tt << std::endl;
    
    // Feedforward detection: mark input index 2 (x2) as measurement
    std::vector<uint32_t> meas_inputs = {2};
    auto ff_nodes = find_feedforward_regions(xag, meas_inputs);
    
    // Debug output
    std::cout << "Feedforward nodes count: " << ff_nodes.size() << std::endl;
    for (auto n : ff_nodes) {
        std::cout << "  Node: " << n << std::endl;
    }
    std::cout << "Expected nodes: c=" << c_node << ", xor=" << xor_node << ", and=" << and_node << std::endl;
    
    assert(ff_nodes.size() == 2);
    assert(ff_nodes.count(c_node) == 1);
    assert(ff_nodes.count(xor_node) == 1);
    assert(ff_nodes.count(and_node) == 0);
    std::cout << "Feedforward region detection OK.\n";
    return 0;
}
