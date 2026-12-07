#ifndef CHRONOSYNTH_HARDWARE_BASYS3_CONFIG_H
#define CHRONOSYNTH_HARDWARE_BASYS3_CONFIG_H

#include "chronosynth/hardware/fpga_model.h"

#include <cstdint>
#include <string>

namespace chronosynth::hardware {

// ---------------------------------------------------------------------
// Task 52 — Basys 3 board configuration.
//
// Numbers come from Xilinx DS180 (Artix-7 family datasheet, XC7A35T
// column) and Digilent's Basys 3 reference manual (clock, UART pins).
// One source of truth: hardware_models/basys3.json should not exist;
// this header is authoritative.
//
//  XC7A35T-1CPG236C
//    - 33,280 logic cells → 20,800 6-input LUTs, 41,600 flip-flops
//    - 50 × 36 Kb block RAM  =  1,800 Kb total
//    - 90 × DSP48E1 slices
//    - 4 clock regions
//  Basys 3
//    - 100 MHz single-ended oscillator on pin W5
//    - USB-UART bridge is an FT2232H; the FPGA-side UART sits on
//      pins B18 (rx, from host) and A18 (tx, to host)
//    - 16 user LEDs, 16 switches, 4 seven-segment digits
// ---------------------------------------------------------------------

struct Basys3Config {
    // ---- Silicon identity -------------------------------------------
    static constexpr const char* kPartNumber = "xc7a35tcpg236-1";
    static constexpr const char* kFamily     = "Artix-7";

    // ---- Resource budget (Xilinx DS180, XC7A35T column) ------------
    static constexpr uint64_t kLutCapacity  = 20800;
    static constexpr uint64_t kFlipFlops    = 41600;
    static constexpr uint64_t kBlockRams36  = 50;
    static constexpr uint64_t kDsp48E1      = 90;
    static constexpr uint64_t kClockRegions = 4;

    // ---- Timing -----------------------------------------------------
    static constexpr uint64_t kSystemClockHz       = 100'000'000ULL;
    static constexpr uint64_t kSystemClockPeriodPs = 10'000ULL;   // 10 ns

    // Intra-region wire delay on a 7-series part at 100 MHz ≈ 120 ps;
    // cross-region routing ≈ 300 ps.  Same numbers as getDefaultFPGAModel.
    static constexpr uint64_t kIntraRegionDelayPs = 120;
    static constexpr uint64_t kInterRegionDelayPs = 300;

    // ---- UART (host link) ------------------------------------------
    static constexpr uint64_t kUartBaud     = 115200;
    // CLK / BAUD = 100e6 / 115200 = 868.05 → use 868 (0.04% error).
    static constexpr uint64_t kUartDivisor  = 868;
    // Pin map (Digilent Basys 3 reference manual)
    static constexpr const char* kUartRxPinName = "B18";
    static constexpr const char* kUartTxPinName = "A18";

    // ---- User I/O --------------------------------------------------
    static constexpr int kNumLeds         = 16;
    static constexpr int kNumSwitches     = 16;
    static constexpr int kNumSevenSeg     = 4;
    static constexpr int kNumDigitalOut   = 4;   // control-IR digital channels
    static constexpr int kNumMeasurementIn= 8;   // decoder syndrome bits

    // ---- Constraint file path (relative to repo root) --------------
    // The .xdc we emit references these pin names; see xdc_emitter.cpp.
    static constexpr const char* kXdcFilename = "basys3.xdc";

    // ---- Helpers ---------------------------------------------------
    static std::string describe();
};

// Convenience factory: an FPGAModel initialised from Basys3Config.
// Downstream code that wants Basys-3 numbers uses this, not a raw
// constructor, so a future board swap is one edit.
FPGAModel getBasys3FPGAModel();

} // namespace chronosynth::hardware

#endif
