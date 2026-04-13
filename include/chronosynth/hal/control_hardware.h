#ifndef CHRONOSYNTH_HAL_CONTROL_HARDWARE_H
#define CHRONOSYNTH_HAL_CONTROL_HARDWARE_H

#include <cstdint>
#include <string>
#include <vector>
#include <memory>

namespace chronosynth::hal {

// Forward declaration of a resource structure (can be extended later)
struct HardwareResource {
    std::string name;
    uint64_t capacity;      // e.g., number of LUTs, DSP slices, etc.
    uint64_t used;          // currently used amount
};

// Abstract base class for all control hardware (FPGA, quantum electronics, etc.)
class ControlHardware {
public:
    virtual ~ControlHardware() = default;

    // Returns the primary clock frequency in Hz (or period in ns? We'll use frequency in MHz for simplicity)
    virtual uint64_t getPrimaryClockMHz() const = 0;

    // Returns a list of available hardware resources (LUTs, DSPs, BRAMs, etc.)
    virtual std::vector<HardwareResource> getAvailableResources() const = 0;

    // Validates a given schedule (represented as a string or a more complex structure)
    // Throws std::runtime_error if schedule violates hardware constraints.
    virtual void validateSchedule(const std::string& scheduleDescription) const = 0;
};

} // namespace chronosynth::hal

#endif
