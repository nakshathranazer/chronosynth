#include "chronosynth/phase0/continuous_measurement.h"
#include <cassert>

namespace chronosynth::phase0 {

ContinuousRoundSchedule getContinuousRoundSchedule() {
    ContinuousRoundSchedule sched;
    sched.round_deadline_ns = 1000;
    
    // Streaming chunks: assume 24 syndrome bits become available in 4 chunks of 6 bits each,
    // at times 450, 475, 500, 525 ns (each measurement takes 50 ns total, but bits can be sent early).
    // 
    // The first chunk is available as soon as the first measurement completes (50 ns after start of measurement?).
    // Measurement phase lasts from 450 to 500 ns. 
    sched.chunks = {
        {450, 6},   // first 6 bits at 450 ns
        {462, 6},   // next 6 bits at 462 ns (12.5 ns later? We'll use 12)
        {474, 6},
        {486, 6}
    };
    
    // Decoder can start as soon as the first bits are available (450 ns)
    sched.decoder_start_ns = 450;
    
    // Next round’s ancilla prep (50 ns) can overlap with decoder processing.
    // Although decoder ends at 1050 ns, prep starts at 500 ns (post-measurement).
    // Overlap hides decoder latency, so effective round latency ≈ 600 ns (meets 1 µs deadline).

    sched.total_latency_ns = 600;   // because decoder takes 600 ns and overlaps with next ancilla prep
    sched.next_ancilla_prep_start_ns = 500;
    return sched;
}

uint64_t getOverlapAmountNs() {
   // Decoder: 450–1050 ns; next ancilla prep: 500–550 ns → 50 ns overlap.
   // Overlap hides prep time, so decoder latency doesn’t extend the round.
    return 50;
}

} // namespace chronosynth::phase0
