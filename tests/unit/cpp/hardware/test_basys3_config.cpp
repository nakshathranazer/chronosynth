#include <cassert>
#include <cstdio>
#include <string>

#include "chronosynth/hardware/basys3_config.h"
#include "chronosynth/hardware/fpga_model.h"

using namespace chronosynth::hardware;

int main() {
    std::puts("=== Task 52: Basys 3 hardware configuration ===");

    // Identity.
    assert(std::string(Basys3Config::kPartNumber) == "xc7a35tcpg236-1");
    assert(std::string(Basys3Config::kFamily) == "Artix-7");
    std::puts("[OK] part number and family");

    // Resource budget vs. Xilinx DS180 (XC7A35T column).
    assert(Basys3Config::kLutCapacity  == 20800);
    assert(Basys3Config::kFlipFlops    == 41600);
    assert(Basys3Config::kBlockRams36  == 50);
    assert(Basys3Config::kDsp48E1      == 90);
    assert(Basys3Config::kClockRegions == 4);
    std::puts("[OK] resource budget matches DS180");

    // Timing.
    assert(Basys3Config::kSystemClockHz       == 100'000'000ULL);
    assert(Basys3Config::kSystemClockPeriodPs == 10'000ULL);
    std::puts("[OK] 100 MHz / 10 ns period");

    // UART divisor check: 100e6/115200 = 868.05, we use 868 (±0.04%).
    assert(Basys3Config::kUartDivisor == 868);
    const double actual_baud = 100e6 / Basys3Config::kUartDivisor;
    const double err_pct = (actual_baud - 115200.0) / 115200.0 * 100.0;
    assert(err_pct > -1.0 && err_pct < 1.0);
    std::printf("[OK] UART divisor 868 (%.4f%% error)\n", err_pct);

    // Factory produces a valid FPGAModel that reports the same numbers.
    auto m = getBasys3FPGAModel();
    assert(m.getLutCapacity() == Basys3Config::kLutCapacity);
    assert(m.getDspSlices()   == Basys3Config::kDsp48E1);
    assert(m.getBlockRams()   == Basys3Config::kBlockRams36);
    assert(m.getClockRegions()== Basys3Config::kClockRegions);
    assert(m.getIntraRegionDelayPs() == Basys3Config::kIntraRegionDelayPs);
    assert(m.getInterRegionDelayPs() == Basys3Config::kInterRegionDelayPs);
    std::puts("[OK] FPGAModel factory");

    // Human-readable summary is non-empty and contains the family.
    auto s = Basys3Config::describe();
    assert(!s.empty());
    assert(s.find("Artix-7")   != std::string::npos);
    assert(s.find("20800")     != std::string::npos);
    assert(s.find("115200")    != std::string::npos);
    std::puts("[OK] describe() summary");

    std::puts("test_basys3_config: PASS");
    return 0;
}
