#include "chronosynth/hardware/basys3_config.h"

#include <sstream>

namespace chronosynth::hardware {

std::string Basys3Config::describe() {
    std::ostringstream oss;
    oss << "Basys 3 (" << kFamily << " " << kPartNumber << ")\n"
        << "  LUT6   : " << kLutCapacity  << "\n"
        << "  FF     : " << kFlipFlops    << "\n"
        << "  BRAM36 : " << kBlockRams36  << "\n"
        << "  DSP48E1: " << kDsp48E1      << "\n"
        << "  Clock  : " << kSystemClockHz  << " Hz ("
                        << kSystemClockPeriodPs << " ps/cycle)\n"
        << "  UART   : " << kUartBaud
                        << " baud (divisor " << kUartDivisor
                        << "), rx=" << kUartRxPinName
                        << " tx=" << kUartTxPinName << "\n";
    return oss.str();
}

FPGAModel getBasys3FPGAModel() {
    // FPGAModel requires (lut, dsp, bram, clock_regions, intra_ps, inter_ps).
    // Flip-flops wired in Part B (Task 53); all 7 fields populated.
    return FPGAModel(
        Basys3Config::kLutCapacity,
        Basys3Config::kDsp48E1,
        Basys3Config::kBlockRams36,
        Basys3Config::kClockRegions,
        Basys3Config::kIntraRegionDelayPs,
        Basys3Config::kInterRegionDelayPs,
        Basys3Config::kFlipFlops);
}

} // namespace chronosynth::hardware
