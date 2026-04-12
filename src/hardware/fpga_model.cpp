#include "chronosynth/hardware/fpga_model.h"
#include <sstream>
#include <stdexcept>

namespace chronosynth::hardware {

FPGAModel::FPGAModel(uint64_t lut_capacity,
                     uint64_t dsp_slices,
                     uint64_t block_rams,
                     uint64_t clock_regions,
                     uint64_t intra_region_delay_ps,
                     uint64_t inter_region_delay_ps)
    : lut_capacity_(lut_capacity),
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
    // Optionally check that intra_region_delay < inter_region_delay (usually true)
    if (intra_region_delay_ps_ >= inter_region_delay_ps_) {
        throw std::invalid_argument("Intra-region delay must be less than inter-region delay");
    }
}

std::string FPGAModel::toString() const {
    std::ostringstream oss;
    oss << "FPGA Model:\n"
        << "  LUT capacity: " << lut_capacity_ << "\n"
        << "  DSP48E slices: " << dsp_slices_ << "\n"
        << "  Block RAMs: " << block_rams_ << "\n"
        << "  Clock regions: " << clock_regions_ << "\n"
        << "  Intra-region delay: " << intra_region_delay_ps_ << " ps\n"
        << "  Inter-region delay: " << inter_region_delay_ps_ << " ps";
    return oss.str();
}

FPGAModel getDefaultFPGAModel() {
    // Parameters from PDF: LUT 63,400; DSP 220; BRAM 630; clock regions 24;
    // intra 120ps; inter 300ps.
    return FPGAModel(63400, 220, 630, 24, 120, 300);
}

} // namespace chronosynth::hardware
