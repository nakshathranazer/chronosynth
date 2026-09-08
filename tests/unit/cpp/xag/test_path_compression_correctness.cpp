#include <iostream>
#include <cassert>
#include <mockturtle/networks/xag.hpp>
#include <mockturtle/algorithms/simulation.hpp>
#include <kitty/constructors.hpp>
#include <chronosynth/xag/path_compression.h>

using namespace mockturtle;
using namespace chronosynth::xag;

int main() {
    // Test 1: (~x0) XOR x1  (must preserve complement)
    xag_network xag1;
    auto a1 = xag1.create_pi();
    auto b1 = xag1.create_pi();
    auto not_a = xag1.create_not(a1);
    auto xor1 = xag1.create_xor(not_a, b1);
    xag1.create_po(xor1);

    default_simulator<kitty::dynamic_truth_table> sim1(2);
    auto sim_orig1 = simulate<kitty::dynamic_truth_table>(xag1, sim1);
    auto comp1 = xag_path_compression(xag1);
    auto sim_comp1 = simulate<kitty::dynamic_truth_table>(comp1, sim1);
    assert(sim_orig1[0] == sim_comp1[0]);
    std::cout << "Test 1 passed: (~x0) XOR x1 preserved.\n";

    // Test 2: simple XOR x0 ^ x1 (must preserve function)
    xag_network xag2;
    auto a2 = xag2.create_pi();
    auto b2 = xag2.create_pi();
    auto xor2 = xag2.create_xor(a2, b2);
    xag2.create_po(xor2);

    default_simulator<kitty::dynamic_truth_table> sim2(2);
    auto sim_orig2 = simulate<kitty::dynamic_truth_table>(xag2, sim2);
    auto comp2 = xag_path_compression(xag2);
    auto sim_comp2 = simulate<kitty::dynamic_truth_table>(comp2, sim2);
    assert(sim_orig2[0] == sim_comp2[0]);
    std::cout << "Test 2 passed: x0 XOR x1 preserved.\n";

    // Test 3: large tree depth reduction (should still be correct)
    xag_network xag3;
    auto a3 = xag3.create_pi();
    auto b3 = xag3.create_pi();
    auto c3 = xag3.create_pi();
    auto d3 = xag3.create_pi();
    auto e3 = xag3.create_pi();
    auto xor3a = xag3.create_xor(a3, b3);
    auto xor3b = xag3.create_xor(xor3a, c3);
    auto xor3c = xag3.create_xor(xor3b, d3);
    auto xor3d = xag3.create_xor(xor3c, e3);
    xag3.create_po(xor3d);

    default_simulator<kitty::dynamic_truth_table> sim3(5);
    auto sim_orig3 = simulate<kitty::dynamic_truth_table>(xag3, sim3);
    auto comp3 = xag_path_compression(xag3);
    auto sim_comp3 = simulate<kitty::dynamic_truth_table>(comp3, sim3);
    assert(sim_orig3[0] == sim_comp3[0]);
    std::cout << "Test 3 passed: deep XOR tree preserved.\n";

    std::cout << "All path compression correctness tests passed.\n";
    return 0;
}
