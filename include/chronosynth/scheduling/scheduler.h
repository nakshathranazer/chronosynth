#ifndef CHRONOSYNTH_SCHEDULING_SCHEDULER_H
#define CHRONOSYNTH_SCHEDULING_SCHEDULER_H

#include <cstdint>
#include <string>
#include <vector>
#include <unordered_map>
#include <optional>

namespace chronosynth::scheduling {

// An operation to be scheduled.
struct Operation {
    uint64_t id;
    uint64_t latency_ns;          // execution time
    std::string resource;         // e.g., "lut0", "dsp_slice_1"
    std::optional<uint64_t> deadline_ns;   // optional deadline
    std::optional<uint64_t> jitter_ns;     // optional alignment requirement (start must be multiple of jitter)
    std::optional<std::string> memory_port; // optional memory port for arbitration
    std::vector<uint64_t> predecessors;    // ids of ops that must finish before this one
    std::string opcode = "DIGITAL";        // opcode hint: PULSE, DIGITAL, MEASURE, FEEDBACK, WAIT
};

// A scheduled result.
struct Schedule {
    uint64_t makespan_ns;                 // total time
    std::unordered_map<uint64_t, uint64_t> start_times; // op id -> start time
    bool feasible;
    std::string diagnostic;               // if unsat, explanation
};

// Z3-based deterministic scheduler.
class Scheduler {
public:
    // Build and solve the CSP.
    // resource_capacities: optional map from resource type -> number of identical units.
    // If not provided or capacity==1, mutual exclusion is enforced (as before).
    Schedule schedule(const std::vector<Operation>& operations,
                      const std::unordered_map<std::string, uint64_t>& resource_capacities = {});
};

} // namespace chronosynth::scheduling

#endif
