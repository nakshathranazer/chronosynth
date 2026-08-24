#include <iostream>
#include <mockturtle/networks/xag.hpp>
#include <mockturtle/views/depth_view.hpp>
#include "chronosynth/xag/path_compression.h"

using namespace mockturtle;

int main() {
    // Build a deep XOR tree: y = (((x0 ^ x1) ^ x2) ^ x3) ^ x4
    xag_network xag;
    auto a = xag.create_pi();
    auto b = xag.create_pi();
    auto c = xag.create_pi();
    auto d = xag.create_pi();
    auto e = xag.create_pi();
    auto xor1 = xag.create_xor(a, b);
    auto xor2 = xag.create_xor(xor1, c);
    auto xor3 = xag.create_xor(xor2, d);
    auto xor4 = xag.create_xor(xor3, e);
    xag.create_po(xor4);

    depth_view depth_orig{xag};
    uint32_t orig_depth = depth_orig.depth();
    std::cout << "Original depth: " << orig_depth << std::endl;

    auto compressed = chronosynth::xag::xag_path_compression(xag);
    depth_view depth_comp{compressed};
    uint32_t comp_depth = depth_comp.depth();
    std::cout << "Compressed depth: " << comp_depth << std::endl;

    if (comp_depth >= orig_depth) {
        std::cerr << "ERROR: Path compression did NOT reduce depth. "
                  << "Original: " << orig_depth << ", Compressed: " << comp_depth << std::endl;
        return 1;
    }

    std::cout << "Path compression test passed.\n";
    return 0;
}
