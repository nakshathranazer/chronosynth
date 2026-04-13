#include <iostream>
#include <cassert>
#include "chronosynth/hal/mock_control_hardware.h"

int main() {
    using namespace chronosynth::hal;

    MockControlHardware hw;

    // Test getPrimaryClockMHz
    assert(hw.getPrimaryClockMHz() == 100);
    std::cout << "Clock frequency: " << hw.getPrimaryClockMHz() << " MHz\n";

    // Test getAvailableResources
    auto resources = hw.getAvailableResources();
    assert(resources.size() == 3);
    assert(resources[0].name == "LUTs");
    assert(resources[0].capacity == 63400);
    assert(resources[1].name == "DSP48E");
    assert(resources[1].capacity == 220);
    assert(resources[2].name == "BRAM");
    assert(resources[2].capacity == 630);
    std::cout << "Available resources: ";
    for (const auto& r : resources) {
        std::cout << r.name << ":" << r.capacity << " ";
    }
    std::cout << std::endl;

    // Test validateSchedule: non-empty should pass
    try {
        hw.validateSchedule("some schedule");
        std::cout << "Validation passed for non-empty schedule\n";
    } catch (const std::exception& e) {
        std::cerr << "Unexpected validation failure: " << e.what() << std::endl;
        return 1;
    }

    // Test validateSchedule: empty should throw
    try {
        hw.validateSchedule("");
        std::cerr << "Expected validation failure for empty schedule, but none thrown\n";
        return 1;
    } catch (const std::runtime_error& e) {
        std::cout << "Correctly caught empty schedule: " << e.what() << std::endl;
    }

    std::cout << "All ControlHardware tests passed.\n";
    return 0;
}
