#include <iostream>
#include <cassert>
#include <stdexcept>
#include "chronosynth/phase0/qec_validator.h"
#include <nlohmann/json.hpp>

int main() {
    using namespace chronosynth::phase0;
    
    // Valid spec (should not throw)
    nlohmann::json valid_spec = {
        {"surface_code", {
            {"distance", 5},
            {"layout", "rotated"},
            {"data_qubits", 25},
            {"x_stabilizers", 12},
            {"z_stabilizers", 12},
            {"syndrome_bits_per_round", 24}
        }},
        {"noise_model", {
            {"depolarizing_probability", 0.001},
            {"measurement_error_probability", 0.005}
        }}
    };
    try {
        validateQECSpec(valid_spec);
        std::cout << "Valid spec passed\n";
    } catch (const std::exception& e) {
        std::cerr << "Unexpected error: " << e.what() << std::endl;
        return 1;
    }
    
    // Invalid distance
    nlohmann::json invalid_distance = valid_spec;
    invalid_distance["surface_code"]["distance"] = 3;
    try {
        validateQECSpec(invalid_distance);
        std::cerr << "Expected error for distance=3, but none thrown\n";
        return 1;
    } catch (const std::runtime_error& e) {
        std::cout << "Correctly caught: " << e.what() << std::endl;
    }
    
    // Missing x_stabilizers
    nlohmann::json missing_x = valid_spec;
    missing_x["surface_code"].erase("x_stabilizers");
    try {
        validateQECSpec(missing_x);
        std::cerr << "Expected error for missing x_stabilizers\n";
        return 1;
    } catch (const std::runtime_error& e) {
        std::cout << "Correctly caught: " << e.what() << std::endl;
    }
    
    // Invalid noise probability
    nlohmann::json bad_prob = valid_spec;
    bad_prob["noise_model"]["depolarizing_probability"] = 1.5;
    try {
        validateQECSpec(bad_prob);
        std::cerr << "Expected error for probability >1\n";
        return 1;
    } catch (const std::runtime_error& e) {
        std::cout << "Correctly caught: " << e.what() << std::endl;
    }
    
    std::cout << "All validation tests passed.\n";
    return 0;
}
