#ifndef CHRONOSYNTH_PHASE2_SCHEDULING_QEC_SCHEDULE_PARSER_H
#define CHRONOSYNTH_PHASE2_SCHEDULING_QEC_SCHEDULE_PARSER_H

#include <string>
#include <vector>
#include <cstdint>

namespace chronosynth::phase2 {

struct TimedOp {
    std::string op_type;
    uint64_t duration_ns;
    uint64_t start_time_ns;
    int resource_id;
    std::vector<int> target_qubits;

    // True if this op runs *concurrently with the next round* rather
    // than serially within the current round.  Used by the parser to
    // expose the decoder-process / decoder-receive phases inside
    // `operations` so that anyone inspecting the parsed schedule sees
    // the full latency picture — without inflating the round's serial
    // schedule that the Z3 / greedy schedulers actually work on.
    //
    // Any bridge function that builds a single round's scheduling ops
    // must `continue` past entries with is_concurrent == true.
    bool is_concurrent = false;
};

struct QECSchedule {
    uint64_t round_deadline_ns;
    uint64_t total_latency_ns;
    std::vector<TimedOp> operations;
};

QECSchedule parseQECSpecToSchedule(const std::string& jsonFilePath);

} // namespace chronosynth::phase2

#endif
