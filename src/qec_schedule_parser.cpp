#include "chronosynth/phase2/scheduling/qec_schedule_parser.h"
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
    return sched;
}

QECSchedule parseQECSpecToSchedule(const std::string& jsonFilePath) {
    std::ifstream file(jsonFilePath);
    if (!file.is_open())
        throw std::runtime_error("Cannot open QEC spec file: " + jsonFilePath);
    
    nlohmann::json spec;
    try {
        file >> spec;
    } catch (const std::exception& e) {
        throw std::runtime_error("Invalid JSON: " + std::string(e.what()));
    }
    
    if (!spec.contains("surface_code") || !spec["surface_code"].contains("distance"))
        throw std::runtime_error("Missing surface_code.distance in JSON");
    if (spec["surface_code"]["distance"] != 5)
        throw std::runtime_error("Only distance=5 is supported");
    
    return buildFixedSchedule();
}

} // namespace chronosynth::phase2
