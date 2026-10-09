#include "chronosynth/analysis/region_detector.h"
#include <set>
#include <stdexcept>

namespace chronosynth::analysis {

std::vector<ClassicalRegion> RegionDetector::detectRegions(const std::vector<GateOp>& circuit) {
    std::vector<ClassicalRegion> regions;
    size_t i = 0;
    while (i < circuit.size()) {
        // Skip non-classical gates
        if (!circuit[i].is_classical) {
            ++i;
            continue;
        }
        // Start of a classical block
        size_t start = i;
        std::set<uint64_t> involved_qubits;
        while (i < circuit.size() && circuit[i].is_classical) {
            for (auto q : circuit[i].qubits) {
                involved_qubits.insert(q);
            }
            ++i;
        }
        size_t end = i; // end index (exclusive)
        uint64_t num_input_qubits = involved_qubits.size();
        
        // Only consider blocks with ≤8 input qubits (oracle/arithmetic limit)
        if (num_input_qubits > 8) {
            continue; // skip large blocks (not isolated)
        }
        
        // Determine region type based on gate names in the block
        RegionType type = RegionType::UNKNOWN;
        uint64_t deadline = 0;
        for (size_t j = start; j < end; ++j) {
            const auto& op = circuit[j];
            if (op.name.find("oracle") != std::string::npos || op.name == "custom") {
                type = RegionType::ORACLE;
                deadline = oracle_deadline_ns_;
                break;
            } else if (op.name.find("add") != std::string::npos || 
                       op.name.find("mul") != std::string::npos ||
                       op.name == "arithmetic") {
                type = RegionType::ARITHMETIC;
                deadline = arithmetic_deadline_ns_;
                // not breaking because there could be multiple types; prioritize oracle
            }
        }
        if (type == RegionType::UNKNOWN && end > start) {
            // Default: treat as arithmetic if unknown classical block
            type = RegionType::ARITHMETIC;
            deadline = arithmetic_deadline_ns_;
        }
        
        // Ancilla estimate for reversible oracle networks.
        //
        // Model: each Toffoli-level primitive in a Bennett-style
        // reversible construction needs one ancilla target, and typical
        // synthesis pipelines pack two input qubits per Toffoli target.
        // That gives ceil(n/2).  This is a design-time estimate -- a real
        // synthesis pass would compute the exact number from the
        // decomposed Toffoli network; region detection runs earlier than
        // that pass, so it can only give a bound.
        uint64_t ancilla = (num_input_qubits + 1) / 2;
        
        // Collect qubit indices
        std::vector<uint64_t> qubits(involved_qubits.begin(), involved_qubits.end());
        
        regions.push_back(ClassicalRegion{
            type,
            deadline,
            ancilla,
            num_input_qubits,
            qubits,
            "Block from gate indices " + std::to_string(start) + " to " + std::to_string(end-1)
        });
    }
    return regions;
}

} // namespace chronosynth::analysis
