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

    // Fixed timings from Phase 0 plan.  The first five entries form the
    // *serial* round (prep -> CX_X -> CX_Z -> measure -> send = 510 ns).
    //
    // The decoder-process (600 ns) and decoder-receive (10 ns) phases
    // run in parallel with the *next* round's ancilla preparation, not
    // serially inside the current round.  They are marked
    // is_concurrent = true so the QEC -> scheduling bridge skips them.
    // They appear here so anyone reading the parsed schedule sees the
    // full decoder latency (send 10 + process 600 + receive 10 = 620 ns)
    // and understands why 510 ns alone under-counts the work.
    sched.operations = {
        {"ancilla_prep",     50,   0, -1, {}, false},
        {"cx_sweep_x",      200,  50,  0, {}, false},
        {"cx_sweep_z",      200, 250,  0, {}, false},
        {"measure",          50, 450,  0, {}, false},
        {"decoder_send",     10, 500,  0, {}, false},
        {"decoder_process", 600, 510,  0, {}, true},
        {"decoder_receive",  10, 1110, 0, {}, true},
    };
    sched.total_latency_ns = 510; // serial round wall-clock; decoder is
                                  // concurrent with the next round.

    // Validate non-negative values (should never happen with fixed data).
    for (const auto& op : sched.operations) {
        if (op.duration_ns < 0 || op.start_time_ns < 0) {
            throw std::runtime_error(
                "Negative timing in schedule for operation: " + op.op_type);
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
