#ifndef CHRONOSYNTH_HAL_MOCK_CONTROL_HARDWARE_H
#define CHRONOSYNTH_HAL_MOCK_CONTROL_HARDWARE_H

#include "chronosynth/hal/control_hardware.h"
#include "chronosynth/hardware/fpga_model.h"
#include <stdexcept>
#include <utility>

namespace chronosynth::hal {

// Mock control hardware.
//
// Deliberately *not* a second source of truth for the device: it wraps
// a hardware::FPGAModel and reports the model's numbers.  If the FPGA
// model changes, this class changes with it automatically; the numbers
// 63400 / 220 / 630 appear in exactly one file (fpga_model.cpp).
class MockControlHardware : public ControlHardware {
public:
    MockControlHardware()
        : model_(hardware::getDefaultFPGAModel()) {}

    explicit MockControlHardware(hardware::FPGAModel model)
        : model_(std::move(model)) {}

    // Round-level control clock (100 MHz / 10 ns per tick).  This is a
    // *different* clock from the FPGA core clock; it is the cadence at
    // which the control layer issues round-level commands.  It is not
    // derived from FPGAModel because FPGAModel doesn't model it.
    uint64_t getPrimaryClockMHz() const override { return 100; }

    std::vector<HardwareResource> getAvailableResources() const override {
        return {
            {"LUTs",   model_.getLutCapacity(), 0},
            {"DSP48E", model_.getDspSlices(),   0},
            {"BRAM",   model_.getBlockRams(),   0},
        };
    }

    void validateSchedule(const std::string& scheduleDescription) const override {
        if (scheduleDescription.empty())
            throw std::runtime_error("Mock validation failed: empty schedule");
    }

    const hardware::FPGAModel& model() const { return model_; }

private:
    hardware::FPGAModel model_;
};

} // namespace chronosynth::hal

#endif
