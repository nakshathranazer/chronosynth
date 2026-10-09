#include "chronosynth/phase0/timing_budget.h"

namespace chronosynth::phase0 {

std::unordered_map<std::string, uint64_t> getTimingBudget() {
    const auto& b = defaultRoundBudget();
    return {
        {"measure_capture",        b.measure_capture_ns},
        {"syndrome_extraction",    b.syndrome_extraction_ns},
        {"decoder_execution",      b.decoder_execution_ns},
        {"correction_calculation", b.correction_calculation_ns},
        {"pulse_generation",       b.pulse_generation_ns},
    };
}

uint64_t getTotalBudgetNs() {
    return defaultRoundBudget().totalAllocatedNs();
}

uint64_t getSafetyMarginNs() {
    return defaultRoundBudget().marginNs();
}

} // namespace chronosynth::phase0
