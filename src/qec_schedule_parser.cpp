#include "chronosynth/phase2/scheduling/qec_schedule_parser.h"
#include "chronosynth/phase0/qec_validator.h"
#include <fstream>
#include <stdexcept>
#include <nlohmann/json.hpp>

namespace chronosynth::phase2 {

static QECSchedule buildScheduleFromSpec(const nlohmann::json& spec) {
    QECSchedule sched;
    sched.round_deadline_ns = 1000; // fixed by spec
    const auto& sc = spec.at("surface_code");
    uint64_t num_ancilla = sc.value("x_stabilizers", 12) + sc.value("z_stabilizers", 12);
    (void)num_ancilla; // used later if needed

    // Fixed timings from Phase 0 plan
    sched.operations = {
        {"ancilla_prep", 50, 0, -1, {}},
        {"cx_sweep_x", 200, 50, 0, {}},
        {"cx_sweep_z", 200, 250, 0, {}},
        {"measure", 50, 450, 0, {}},
        {"decoder_send", 10, 500, 0, {}}
    };
    sched.total_latency_ns = 510; // sum of durations

    // Validate non-negative values (should never happen with fixed data)
    for (const auto& op : sched.operations) {
        if (op.duration_ns < 0 || op.start_time_ns < 0) {
            throw std::runtime_error("Negative timing in schedule for operation: " + op.op_type);
        }
    }
    return sched;
}

QECSchedule parseQECSpecToSchedule(const std::string& jsonFilePath) {
    // Validate spec first (throws on error)
    phase0::validateQECSpecFromFile(jsonFilePath);

    // Read the JSON (already validated, but parse again to extract fields)
    std::ifstream ifs(jsonFilePath);
    if (!ifs.is_open()) {
        throw std::runtime_error("Cannot open QEC spec file: " + jsonFilePath);
    }
    nlohmann::json spec;
    ifs >> spec;

    return buildScheduleFromSpec(spec);
}

} // namespace chronosynth::phase2
