#include "chronosynth/hardware/fpga_model.h"
#include <sstream>
#include <stdexcept>
#include <string>

namespace chronosynth::hardware {

FPGAModel::FPGAModel(uint64_t lut_capacity,
                     uint64_t dsp_slices,
                     uint64_t block_rams,
                     uint64_t clock_regions,
                     uint64_t intra_region_delay_ps,
                     uint64_t inter_region_delay_ps,
                     uint64_t flip_flops)
    : lut_capacity_(lut_capacity),
      flip_flops_(flip_flops),
      dsp_slices_(dsp_slices),
      block_rams_(block_rams),
      clock_regions_(clock_regions),
      intra_region_delay_ps_(intra_region_delay_ps),
      inter_region_delay_ps_(inter_region_delay_ps) {
    validate();
}

void FPGAModel::validate() {
    if (lut_capacity_ == 0) throw std::invalid_argument("LUT capacity must be > 0");
    if (dsp_slices_ == 0) throw std::invalid_argument("DSP slices must be > 0");
    if (block_rams_ == 0) throw std::invalid_argument("Block RAMs must be > 0");
    if (clock_regions_ == 0) throw std::invalid_argument("Clock regions must be > 0");
    if (intra_region_delay_ps_ == 0) throw std::invalid_argument("Intra-region delay must be > 0");
    if (inter_region_delay_ps_ == 0) throw std::invalid_argument("Inter-region delay must be > 0");
    if (intra_region_delay_ps_ >= inter_region_delay_ps_)
        throw std::invalid_argument("Intra-region delay must be less than inter-region delay");
    // flip_flops_ == 0 is allowed; it means "not modelled".
}

ResourceManager FPGAModel::getResourceManager() const {
    ResourceManager rm;
    rm.addResource({Resource::Type::LUT, "lut", lut_capacity_, 0.0});
    if (flip_flops_ > 0)
        rm.addResource({Resource::Type::FF, "ff", flip_flops_, 0.0});
    rm.addResource({Resource::Type::DSP, "dsp", dsp_slices_, 0.0});
    rm.addResource({Resource::Type::BRAM, "bram", block_rams_, 0.0});
    return rm;
}

std::string FPGAModel::toString() const {
    std::ostringstream oss;
    oss << "FPGA Model:\n"
        << "  LUT capacity: " << lut_capacity_ << "\n"
        << "  Flip-flops:   "
        << (flip_flops_ > 0 ? std::to_string(flip_flops_)
                            : std::string("(not modelled)"))
        << "\n"
        << "  DSP48E slices: " << dsp_slices_ << "\n"
        << "  Block RAMs: " << block_rams_ << "\n"
        << "  Clock regions: " << clock_regions_ << "\n"
        << "  Intra-region delay: " << intra_region_delay_ps_ << " ps\n"
        << "  Inter-region delay: " << inter_region_delay_ps_ << " ps";
    return oss.str();
}

FPGAModel getDefaultFPGAModel() {
    // FF tracking intentionally off by default → preserves every
    // existing caller's observable behaviour.
    return FPGAModel(63400, 220, 630, 24, 120, 300, /*flip_flops=*/0);
}

} // namespace chronosynth::hardware
