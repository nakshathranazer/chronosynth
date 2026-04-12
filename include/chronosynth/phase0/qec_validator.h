#ifndef CHRONOSYNTH_PHASE0_QEC_VALIDATOR_H
#define CHRONOSYNTH_PHASE0_QEC_VALIDATOR_H

#include <string>
#include <nlohmann/json.hpp>

namespace chronosynth::phase0 {

// Throws std::runtime_error with a diagnostic if validation fails.
// Validates:
// - Surface code geometry for distance 5 rotated layout:
//   - data_qubits = 25
//   - x_stabilizers = 12
//   - z_stabilizers = 12
//   - syndrome_bits_per_round = 24
// - Noise model probabilities in [0,1]
// - No negative latencies in the schedule (if schedule is provided)
void validateQECSpec(const nlohmann::json& spec);

// Convenience overload that reads the JSON file and validates.
void validateQECSpecFromFile(const std::string& jsonFilePath);

} // namespace chronosynth::phase0

#endif
