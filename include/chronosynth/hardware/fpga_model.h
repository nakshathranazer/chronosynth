#ifndef CHRONOSYNTH_HARDWARE_FPGA_MODEL_H
#define CHRONOSYNTH_HARDWARE_FPGA_MODEL_H

#include <cstdint>
#include <string>
#include <stdexcept>

namespace chronosynth::hardware {

class FPGAModel {
public:
    // Constructor with all parameters; throws std::invalid_argument if validation fails.
    FPGAModel(uint64_t lut_capacity,
              uint64_t dsp_slices,
              uint64_t block_rams,
              uint64_t clock_regions,
              uint64_t intra_region_delay_ps,
              uint64_t inter_region_delay_ps);

    // Getters
    uint64_t getLutCapacity() const { return lut_capacity_; }
    uint64_t getDspSlices() const { return dsp_slices_; }
    uint64_t getBlockRams() const { return block_rams_; }
    uint64_t getClockRegions() const { return clock_regions_; }
    uint64_t getIntraRegionDelayPs() const { return intra_region_delay_ps_; }
    uint64_t getInterRegionDelayPs() const { return inter_region_delay_ps_; }

    // Returns a string with a human-readable summary
    std::string toString() const;

private:
    uint64_t lut_capacity_;
    uint64_t dsp_slices_;
    uint64_t block_rams_;
    uint64_t clock_regions_;
    uint64_t intra_region_delay_ps_;
    uint64_t inter_region_delay_ps_;

    void validate(); // throws if any parameter is invalid
};

// Predefined model for Xilinx UltraScale+ (or similar) as per PDF spec.
FPGAModel getDefaultFPGAModel();

} // namespace chronosynth::hardware

#endif
