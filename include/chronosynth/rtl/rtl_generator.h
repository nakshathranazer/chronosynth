#ifndef CHRONOSYNTH_RTL_RTL_GENERATOR_H
#define CHRONOSYNTH_RTL_RTL_GENERATOR_H

#include "chronosynth/control/hazard_detector.h"

#include <cstdint>
#include <string>
#include <vector>

namespace chronosynth::rtl {

// ---------------------------------------------------------------------
// Task 32 – Advanced RTL generator.
//
// Emits a SystemVerilog core with five pipeline stages
//     Fetch -> Decode -> Execute -> Memory -> Writeback
// plus four support units
//     chronosynth_hazard_unit
//     chronosynth_forwarding_unit
//     chronosynth_resource_arbiter
//     chronosynth_timing_monitor
//
// The hazard and forwarding units are *driven by* the HazardReport from
// Task 30: if the caller passes a report with N forwardable RAW hazards
// and M stall hazards, the emitted forwarding unit has N mux entries
// and the stall logic ORs M stall conditions.
// ---------------------------------------------------------------------

struct RTLConfig {
    int         data_width      = 32;
    int         addr_width      = 12;
    int         num_regs        = 32;
    int         num_resources   = 4;   // shared FU ports feeding the arbiter
    int         num_arb_channels= 4;   // requester channels on the arbiter
    int         hazard_flush_cycles = 3;
    std::string module_prefix   = "chronosynth";
    std::string target          = "generic";
};

class RTLGenerator {
public:
    explicit RTLGenerator(RTLConfig cfg = {});

    // Emit the whole file: typedefs, pipeline register structs, top module,
    // five stage modules, and the four support units.
    std::string generate(const control::HazardReport* report = nullptr) const;

    // Individual pieces (useful for unit tests and for tools that want to
    // splice the modules into an existing file).
    std::string generateTopModule() const;
    std::string generatePipelineStructs() const;
    std::string generateIFStage() const;
    std::string generateIDStage() const;
    std::string generateEXStage() const;
    std::string generateMEMStage() const;
    std::string generateWBStage() const;
    std::string generateHazardUnit(const control::HazardReport* r) const;
    std::string generateForwardingUnit(const control::HazardReport* r) const;
    std::string generateResourceArbiter() const;
    std::string generateTimingMonitor() const;

    void writeToFile(const std::string& path,
                     const control::HazardReport* report = nullptr) const;

    const RTLConfig& config() const { return cfg_; }

private:
    RTLConfig cfg_;
};

} // namespace chronosynth::rtl

#endif
