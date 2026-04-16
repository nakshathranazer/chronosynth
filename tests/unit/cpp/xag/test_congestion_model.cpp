#include <iostream>
#include <cassert>
#include <mockturtle/networks/xag.hpp>
#include <mockturtle/views/depth_view.hpp>
#include "chronosynth/xag/congestion_model.h"

int main() {
    // Build a simple XAG with known structure
    mockturtle::xag_network xag;
    auto a = xag.create_pi();
    auto b = xag.create_pi();
    auto c = xag.create_pi();
    auto and1 = xag.create_and(a, b);
    auto and2 = xag.create_and(and1, c); // deep tree
    auto xor1 = xag.create_xor(and1, and2);
    xag.create_po(xor1);

    auto metrics = chronosynth::xag::compute_congestion_metrics(xag);
    std::cout << "Fanout penalty: " << metrics.fanout_penalty << std::endl;
    std::cout << "Avg Manhattan distance: " << metrics.avg_manhattan_distance << std::endl;
    std::cout << "Memory port penalty: " << metrics.memory_port_penalty << std::endl;

    assert(metrics.fanout_penalty >= 0);
    assert(metrics.avg_manhattan_distance >= 0);
    assert(metrics.memory_port_penalty >= 0);
    std::cout << "Congestion model test passed.\n";
    return 0;
}
