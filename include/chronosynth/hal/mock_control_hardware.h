#ifndef CHRONOSYNTH_HAL_MOCK_CONTROL_HARDWARE_H
#define CHRONOSYNTH_HAL_MOCK_CONTROL_HARDWARE_H

#include "chronosynth/hal/control_hardware.h"
#include <stdexcept>

namespace chronosynth::hal {

class MockControlHardware : public ControlHardware {
public:
    uint64_t getPrimaryClockMHz() const override {
        return 100; // 100 MHz for testing
    }

    std::vector<HardwareResource> getAvailableResources() const override {
        return {
            {"LUTs", 63400, 0},
            {"DSP48E", 220, 0},
            {"BRAM", 630, 0}
        };
    }

    void validateSchedule(const std::string& scheduleDescription) const override {
        // Simple mock validation: schedule must not be empty
        if (scheduleDescription.empty()) {
            throw std::runtime_error("Mock validation failed: empty schedule");
        }
        // Otherwise accept
    }
};

} // namespace chronosynth::hal

#endif
