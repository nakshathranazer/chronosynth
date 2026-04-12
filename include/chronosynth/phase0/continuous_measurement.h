#ifndef CHRONOSYNTH_PHASE0_CONTINUOUS_MEASUREMENT_H
#define CHRONOSYNTH_PHASE0_CONTINUOUS_MEASUREMENT_H

#include <cstdint>
#include <vector>
#include <string>

namespace chronosynth::phase0 {

// Represents a streaming syndrome chunk
struct SyndromeChunk {
    uint64_t available_time_ns;   // when this chunk becomes available
    uint64_t bits;                // number of syndrome bits in this chunk
};

// Describes the overlapped schedule of a continuous measurement round
struct ContinuousRoundSchedule {
    uint64_t round_deadline_ns;           // 1000 ns
    uint64_t total_latency_ns;            // effective latency when overlapping (should be < 1000)
    std::vector<SyndromeChunk> chunks;    // streaming chunks
    uint64_t decoder_start_ns;            // when decoder processing begins (relative to round start)
    uint64_t next_ancilla_prep_start_ns;  // when next round's ancilla preparation can start (overlap point)
};

// Returns the schedule for a continuous measurement round (distance 5)
ContinuousRoundSchedule getContinuousRoundSchedule();

// Returns the amount of overlap (in ns) between decoder processing and next round's ancilla prep
uint64_t getOverlapAmountNs();

} // namespace chronosynth::phase0

#endif
