#include <iostream>
#include <cassert>
#include "chronosynth/phase0/timing_budget.h"

int main() {
    using namespace chronosynth::phase0;

    auto budget = getTimingBudget();
    assert(budget["measure_capture"] == 138);
    assert(budget["syndrome_extraction"] == 192);
    assert(budget["decoder_execution"] == 425);
    assert(budget["correction_calculation"] == 95);
    assert(budget["pulse_generation"] == 94);

    assert(getTotalBudgetNs() == 944);
    assert(getSafetyMarginNs() == 56);

    std::cout << "Timing budget test passed: total = " << getTotalBudgetNs()
              << " ns, margin = " << getSafetyMarginNs() << " ns\n";
    return 0;
}
