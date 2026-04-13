#ifndef CHRONOSYNTH_ANALYSIS_REGION_DETECTOR_H
#define CHRONOSYNTH_ANALYSIS_REGION_DETECTOR_H

#include "chronosynth/analysis/classical_region.h"
#include <string>
#include <vector>
#include <cstdint>

namespace chronosynth::analysis {

// Simplified gate operation for analysis
struct GateOp {
    std::string name;               // e.g., "x", "cx", "oracle", "add"
    std::vector<uint64_t> qubits;   // qubits involved
    bool is_classical;              // true if this gate is part of classical logic (oracle, arithmetic)
    uint64_t latency_ns;            // estimated latency
};

// Detector that identifies classical regions (oracle/arithmetic blocks)
class RegionDetector {
public:
    // Analyze a list of gate operations, return list of classical regions.
    // The detector identifies contiguous blocks of classical gates with ≤8 input qubits.
    std::vector<ClassicalRegion> detectRegions(const std::vector<GateOp>& circuit);

    // Set default deadlines (e.g., from timing budget)
    void setDefaultOracleDeadlineNs(uint64_t ns) { oracle_deadline_ns_ = ns; }
    void setDefaultArithmeticDeadlineNs(uint64_t ns) { arithmetic_deadline_ns_ = ns; }

private:
    uint64_t oracle_deadline_ns_ = 500;     // default 500 ns
    uint64_t arithmetic_deadline_ns_ = 400; // default 400 ns
};

} // namespace chronosynth::analysis

#endif
