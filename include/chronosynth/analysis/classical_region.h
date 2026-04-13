#ifndef CHRONOSYNTH_ANALYSIS_CLASSICAL_REGION_H
#define CHRONOSYNTH_ANALYSIS_CLASSICAL_REGION_H

#include <string>
#include <vector>
#include <cstdint>

namespace chronosynth::analysis {

enum class RegionType {
    ORACLE,
    ARITHMETIC,
    FEEDFORWARD,
    UNKNOWN
};

struct ClassicalRegion {
    RegionType type;                // "oracle", "arithmetic", etc.
    uint64_t deadline_ns;           // timing deadline (e.g., 500 ns)
    uint64_t ancilla_qubits;        // number of ancilla qubits required
    uint64_t input_qubits;          // number of input qubits (N ≤ 8)
    std::vector<uint64_t> qubit_indices; // qubits involved
    std::string description;        // human-readable info
};

} // namespace chronosynth::analysis

#endif
