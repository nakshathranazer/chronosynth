#include <iostream>
#include <cassert>
#include "chronosynth/phase0/continuous_measurement.h"

int main() {
    using namespace chronosynth::phase0;

    auto sched = getContinuousRoundSchedule();
    assert(sched.round_deadline_ns == 1000);
    assert(sched.total_latency_ns == 600);
    assert(sched.decoder_start_ns == 450);
    assert(sched.next_ancilla_prep_start_ns == 500);
    assert(sched.chunks.size() == 4);
    assert(sched.chunks[0].available_time_ns == 450);
    assert(sched.chunks[0].bits == 6);

    auto overlap = getOverlapAmountNs();
    assert(overlap == 50);

    std::cout << "Continuous measurement test passed.\n";
    std::cout << "Overlap amount: " << overlap << " ns\n";
    std::cout << "Effective round latency: " << sched.total_latency_ns << " ns\n";
    return 0;
}
