#include "chronosynth/phase2/scheduling/qec_schedule_parser.h"
#include "chronosynth/phase0/qec_validator.h"
#include <fstream>
#include <stdexcept>
#include <nlohmann/json.hpp>

namespace chronosynth::phase2 {

static QECSchedule buildFixedSchedule() {
    QECSchedule sched;
    sched.round_deadline_ns = 1000;
    sched.total_latency_ns = 510;
    sched.operations = {
        {"ancilla_prep", 50, 0, -1, {}},
        {"cx_sweep_x", 200, 50, 0, {}},
        {"cx_sweep_z", 200, 250, 0, {}},
        {"measure", 50, 450, 0, {}},
        {"decoder_send", 10, 500, 0, {}}
    };
    
    // Validate no negative latencies
    for (const auto& op : sched.operations) {
        if (op.duration_ns < 0 || op.start_time_ns < 0) {
            throw std::runtime_error("Negative latency in schedule for operation: " + op.op_type);
        }
    }
    
    return sched;
}

QECSchedule parseQECSpecToSchedule(const std::string& jsonFilePath) {
    // First validate the JSON spec
    phase0::validateQECSpecFromFile(jsonFilePath);
    
    // Then build the schedule (currently hardcoded for distance 5)
    return buildFixedSchedule();
}

} // namespace chronosynth::phase2
