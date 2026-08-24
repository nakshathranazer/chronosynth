#include "chronosynth/phase0/timing_budget.h"
#include <unordered_map>

namespace chronosynth::phase0 {

std::unordered_map<std::string, uint64_t> getTimingBudget() {
    return {
        {"measure_capture", 138},       // Looking at the qubits and recording results
        {"syndrome_extraction", 192},   // Running the quantum circuit that checks for errors
        {"decoder_execution", 425},     // Classical computer figuring out where the errors are
        {"correction_calculation", 95}, // Deciding what pulses to apply to fix errors
        {"pulse_generation", 94}        // Sending the correction pulses
    };
}

uint64_t getTotalBudgetNs() {
    return 138 + 192 + 425 + 95 + 94; // = 944
}

uint64_t getSafetyMarginNs() {
    // Deadline is 1000 ns, total budget is 944 ns → margin 56 ns
    return 1000 - getTotalBudgetNs();
}

} // namespace chronosynth::phase0
