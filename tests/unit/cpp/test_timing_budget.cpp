#ifdef NDEBUG
#undef NDEBUG
#endif
#include <iostream>
#include <cassert>
#include "chronosynth/phase0/timing_budget.h"
#include "chronosynth/phase0/round_budget.h"

int main() {
    using namespace chronosynth::phase0;

    const auto& b = defaultRoundBudget();
    const auto budget = getTimingBudget();

    // The public map must be a faithful projection of the budget struct.
    assert(budget.at("measure_capture")        == b.measure_capture_ns);
    assert(budget.at("syndrome_extraction")    == b.syndrome_extraction_ns);
    assert(budget.at("decoder_execution")      == b.decoder_execution_ns);
    assert(budget.at("correction_calculation") == b.correction_calculation_ns);
    assert(budget.at("pulse_generation")       == b.pulse_generation_ns);

    // The aggregate accessors must agree with the struct's computed
    // values, not with an independent literal.
    assert(getTotalBudgetNs() == b.totalAllocatedNs());
    assert(getSafetyMarginNs() == b.marginNs());

    // Structural invariants.
    assert(b.totalAllocatedNs() + b.marginNs() == b.round_deadline_ns);
    assert(b.marginNs() > 0);
    assert(b.quantumPhaseNs() >= 510);

    // A few concrete numbers as a canary: if these change, someone has
    // intentionally re-tuned the budget and needs to review the
    // static_asserts in round_budget.h.
    assert(b.round_deadline_ns == 1000);
    assert(b.measure_capture_ns == 50);
    assert(b.syndrome_extraction_ns == 470);

    std::cout << "Timing budget test passed: total = " << getTotalBudgetNs()
              << " ns, margin = " << getSafetyMarginNs() << " ns,"
              << " quantum phase = " << b.quantumPhaseNs() << " ns\n";
    return 0;
}
