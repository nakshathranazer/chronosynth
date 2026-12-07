#ifndef CHRONOSYNTH_HARDWARE_FPGA_MODEL_H
#define CHRONOSYNTH_HARDWARE_FPGA_MODEL_H

#include <cstdint>
#include <string>
#include <stdexcept>
#include "resource.h"

namespace chronosynth::hardware {

class FPGAModel {
public:
    // Phase 5 (Task 53): flip_flops is the 7th parameter, defaults to
    // 0 = "not modelled".  When 0, getResourceManager() omits the "ff"
    // resource so legacy callers see identical behaviour.
    FPGAModel(uint64_t lut_capacity,
              uint64_t dsp_slices,
              uint64_t block_rams,
              uint64_t clock_regions,
              uint64_t intra_region_delay_ps,
              uint64_t inter_region_delay_ps,
              uint64_t flip_flops = 0);

    uint64_t getLutCapacity() const { return lut_capacity_; }
    uint64_t getFlipFlops()   const { return flip_flops_;   }
    uint64_t getDspSlices()   const { return dsp_slices_;   }
    uint64_t getBlockRams()   const { return block_rams_;   }
    uint64_t getClockRegions()const { return clock_regions_; }
    uint64_t getIntraRegionDelayPs() const { return intra_region_delay_ps_; }
    uint64_t getInterRegionDelayPs() const { return inter_region_delay_ps_; }

    ResourceManager getResourceManager() const;
    std::string toString() const;

private:
    uint64_t lut_capacity_;
    uint64_t flip_flops_;            // 0 => not modelled
    uint64_t dsp_slices_;
    uint64_t block_rams_;
    uint64_t clock_regions_;
    uint64_t intra_region_delay_ps_;
    uint64_t inter_region_delay_ps_;

    void validate();
};

FPGAModel getDefaultFPGAModel();

} // namespace chronosynth::hardware

#endif
