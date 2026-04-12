#include <iostream>
#include <cassert>
#include <stdexcept>
#include "chronosynth/hardware/fpga_model.h"

int main() {
    using namespace chronosynth::hardware;

    // Test default model
    auto model = getDefaultFPGAModel();
    assert(model.getLutCapacity() == 63400);
    assert(model.getDspSlices() == 220);
    assert(model.getBlockRams() == 630);
    assert(model.getClockRegions() == 24);
    assert(model.getIntraRegionDelayPs() == 120);
    assert(model.getInterRegionDelayPs() == 300);
    std::cout << "Default model parameters OK.\n";
    std::cout << model.toString() << std::endl;

    // Test validation: zero LUT should throw
    try {
        FPGAModel bad(0, 220, 630, 24, 120, 300);
        std::cerr << "Expected exception for zero LUT capacity, but none thrown.\n";
        return 1;
    } catch (const std::invalid_argument& e) {
        std::cout << "Correctly caught: " << e.what() << std::endl;
    }

    // Test validation: intra >= inter should throw
    try {
        FPGAModel bad2(63400, 220, 630, 24, 300, 120);
        std::cerr << "Expected exception for intra >= inter, but none thrown.\n";
        return 1;
    } catch (const std::invalid_argument& e) {
        std::cout << "Correctly caught: " << e.what() << std::endl;
    }

    std::cout << "All FPGA model tests passed.\n";
    return 0;
}
