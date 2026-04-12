#include "chronosynth/phase0/qec_validator.h"
#include <fstream>
#include <stdexcept>

namespace chronosynth::phase0 {

static void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error("QEC spec validation failed: " + message);
    }
}

void validateQECSpec(const nlohmann::json& spec) {
    // Check surface code parameters
    if (!spec.contains("surface_code")) {
        throw std::runtime_error("Missing 'surface_code' object");
    }
    const auto& sc = spec["surface_code"];
    
    check(sc.contains("distance") && sc["distance"] == 5,
          "distance must be 5 (only supported value)");
    check(sc.contains("layout") && sc["layout"] == "rotated",
          "layout must be 'rotated'");
    check(sc.contains("data_qubits") && sc["data_qubits"] == 25,
          "data_qubits must be 25 for distance 5");
    check(sc.contains("x_stabilizers") && sc["x_stabilizers"] == 12,
          "x_stabilizers must be 12 for distance 5 rotated layout");
    check(sc.contains("z_stabilizers") && sc["z_stabilizers"] == 12,
          "z_stabilizers must be 12 for distance 5 rotated layout");
    check(sc.contains("syndrome_bits_per_round") && sc["syndrome_bits_per_round"] == 24,
          "syndrome_bits_per_round must be 24");

    // Check noise model
    if (spec.contains("noise_model")) {
        const auto& nm = spec["noise_model"];
        if (nm.contains("depolarizing_probability")) {
            double p = nm["depolarizing_probability"];
            check(p >= 0.0 && p <= 1.0,
                  "depolarizing_probability must be in [0,1]");
        }
        if (nm.contains("measurement_error_probability")) {
            double p = nm["measurement_error_probability"];
            check(p >= 0.0 && p <= 1.0,
                  "measurement_error_probability must be in [0,1]");
        }
    }

    // (Optional) Check ancilla count: for distance 5 rotated, there are 24 ancillas.
    // Not in JSON, but we can note it.
}

void validateQECSpecFromFile(const std::string& jsonFilePath) {
    std::ifstream file(jsonFilePath);
    if (!file.is_open()) {
        throw std::runtime_error("Cannot open QEC spec file: " + jsonFilePath);
    }
    nlohmann::json spec;
    try {
        file >> spec;
    } catch (const std::exception& e) {
        throw std::runtime_error("Invalid JSON: " + std::string(e.what()));
    }
    validateQECSpec(spec);
}

} // namespace chronosynth::phase0
