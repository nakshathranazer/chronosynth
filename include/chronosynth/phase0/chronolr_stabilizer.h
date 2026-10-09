#ifndef CHRONOSYNTH_PHASE0_CHRONOLR_STABILIZER_H
#define CHRONOSYNTH_PHASE0_CHRONOLR_STABILIZER_H

#include <cstdint>
#include <string>
#include <vector>

namespace chronosynth::phase0 {

// ---------------------------------------------------------------------
// One operation inside a stabilizer-extraction round.
//
// Timing convention (matches the pointer-2 spec):
//   * start_ns    = absolute start within the round
//   * duration_ns = how long the op physically takes
//   * deadline_ns = duration budget the op must fit inside; must be
//                   >= duration_ns, and equal to duration for a fixed-
//                   latency physical operation.
// ---------------------------------------------------------------------
struct StabilizerOp {
    std::string              kind;              // "prepare_x", "prepare_z",
                                                // "cx_sweep", "measure", "send"
    std::string              basis;             // "X"/"Z" for cx_sweep
    std::string              target;            // e.g. "decoder_fpga" for send
    uint64_t                 start_ns      = 0;
    uint64_t                 duration_ns   = 0;
    uint64_t                 deadline_ns   = 0;
    std::vector<uint64_t>    qubit_range;       // {lo, hi} for prepare ops
    int32_t                  parallel_group = -1; // -1 = strictly sequential
};

// ---------------------------------------------------------------------
// A full round: all ops, plus the geometry the round is built for.
// ---------------------------------------------------------------------
struct StabilizerRound {
    uint32_t                  distance            = 5;
    uint32_t                  num_x_stabilizers   = 12;
    uint32_t                  num_z_stabilizers   = 12;
    uint32_t                  syndrome_bits       = 24;
    uint64_t                  round_deadline_ns   = 1000;
    uint64_t                  total_latency_ns    = 0;
    std::vector<StabilizerOp> ops;
};

// Build a round for the given code distance.  Throws std::invalid_argument
// for distances other than 5 (the only one currently specified).
StabilizerRound buildStabilizerRound(uint32_t distance = 5);

// Throws std::runtime_error with a specific diagnostic on:
//   * zero-duration op
//   * duration > its own deadline
//   * op finishing after the round deadline
//   * syndrome_bits != x_stabilizers + z_stabilizers
void validateStabilizerRound(const StabilizerRound& r);

// Emit ChronolR source.  Calls validateStabilizerRound first.
std::string emitChronolR(const StabilizerRound& r);

// Convenience wrapper retained for callers that just want the string.
std::string getChronolRStabilizerFunction();

} // namespace chronosynth::phase0

#endif
