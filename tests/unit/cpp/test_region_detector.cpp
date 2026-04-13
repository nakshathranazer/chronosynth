#include <iostream>
#include <cassert>
#include "chronosynth/analysis/region_detector.h"

using namespace chronosynth::analysis;

int main() {
    // Build a sample circuit:
    // q0 -- H -- oracle(q0,q1) -- add(q0,q2) -- measure
    // q1 -- H -------------------------------
    // q2 -- X -------------------------------
    std::vector<GateOp> circuit = {
        {"h", {0}, false, 0},
        {"h", {1}, false, 0},
        {"oracle", {0,1}, true, 100},
        {"add", {0,2}, true, 50},
        {"measure", {0}, false, 0}
    };
    
    RegionDetector detector;
    detector.setDefaultOracleDeadlineNs(500);
    detector.setDefaultArithmeticDeadlineNs(400);
    
    auto regions = detector.detectRegions(circuit);
    
    assert(regions.size() == 1);
    const auto& region = regions[0];
    assert(region.type == RegionType::ORACLE);
    assert(region.deadline_ns == 500);
    // The block involves qubits {0,1,2} → 3 distinct qubits
    assert(region.input_qubits == 3);
    assert(region.ancilla_qubits == 2);
    assert(region.qubit_indices.size() == 3);
    
    std::cout << "Region detected: type=" << static_cast<int>(region.type)
              << " deadline=" << region.deadline_ns
              << " input_qubits=" << region.input_qubits
              << " ancilla=" << region.ancilla_qubits << "\n";
    
    // Test separate classical blocks separated by quantum gate
    std::vector<GateOp> circuit2 = {
        {"oracle", {0,1}, true, 100},
        {"h", {0}, false, 0},
        {"add", {2,3}, true, 50}
    };
    auto regions2 = detector.detectRegions(circuit2);
    assert(regions2.size() == 2);
    assert(regions2[0].type == RegionType::ORACLE);
    assert(regions2[1].type == RegionType::ARITHMETIC);
    std::cout << "Two regions detected correctly.\n";
    
    // Test large input block (>8 qubits) should be skipped
    std::vector<GateOp> large_block;
    for (int i = 0; i < 10; ++i) {
        large_block.push_back({"oracle", {static_cast<uint64_t>(i)}, true, 100});
    }
    auto regions3 = detector.detectRegions(large_block);
    assert(regions3.empty());
    std::cout << "Large block correctly skipped.\n";
    
    std::cout << "All region detector tests passed.\n";
    return 0;
}
