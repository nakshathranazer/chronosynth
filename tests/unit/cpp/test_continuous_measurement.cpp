#include <iostream>
#include <cassert>
#include "chronosynth/phase0/continuous_measurement.h"
#include "chronosynth/hardware/decoder_model.h"

int main() {
    using namespace chronosynth::phase0;
    using namespace chronosynth::hardware;

    auto sched = getContinuousRoundSchedule();
    assert(sched.round_deadline_ns == 1000);

    // The overlap schedule's decoder latency is whatever DecoderModel
    // says, which is whatever DecoderPipeline says.  Assert the
    // relationship rather than a literal so this test cannot drift.
    assert(sched.total_latency_ns == DecoderModel{}.latency_ns);

    assert(sched.decoder_start_ns == 450);
    assert(sched.next_ancilla_prep_start_ns == 500);
    assert(sched.chunks.size() == 4);
    assert(sched.chunks[0].available_time_ns == 450);
    assert(sched.chunks[0].bits == 6);

    // The overlap amount is bounded by the ancilla-prep window (50 ns),
    // regardless of decoder latency.  This is the whole point of the
    // continuous-measurement schedule: prep for the next round runs in
    // parallel with the decoder for the current round.
    auto overlap = getOverlapAmountNs();
    assert(overlap == 50);

    std::cout << "Continuous measurement test passed.\n";
    std::cout << "Decoder latency (from DecoderModel): "
              << sched.total_latency_ns << " ns\n";
    std::cout << "Overlap amount: " << overlap << " ns\n";
    return 0;
}
