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
};

struct QECSchedule {
    uint64_t round_deadline_ns;
    uint64_t total_latency_ns;
    std::vector<TimedOp> operations;
};

QECSchedule parseQECSpecToSchedule(const std::string& jsonFilePath);

} // namespace chronosynth::phase2

#endif
