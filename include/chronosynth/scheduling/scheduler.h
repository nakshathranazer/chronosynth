#ifndef CHRONOSYNTH_SCHEDULING_SCHEDULER_H
#define CHRONOSYNTH_SCHEDULING_SCHEDULER_H

#include <cstdint>
#include <string>
#include <vector>
#include <unordered_map>
#include <optional>

namespace chronosynth::scheduling {

struct Operation {
    uint64_t id;
    uint64_t latency_ns;
    std::string resource;
    std::optional<uint64_t> deadline_ns;
    std::optional<uint64_t> jitter_ns;
    std::optional<std::string> memory_port;
    std::vector<uint64_t> predecessors;
    std::string opcode = "DIGITAL";
    uint64_t payload = 0;                 // NEW: generic 64-bit payload
};

struct Schedule {
    uint64_t makespan_ns;
    std::unordered_map<uint64_t, uint64_t> start_times;
    bool feasible;
    std::string diagnostic;
};

class Scheduler {
public:
    Schedule schedule(const std::vector<Operation>& operations,
                      const std::unordered_map<std::string, uint64_t>& resource_capacities = {});
};

} // namespace chronosynth::scheduling

#endif
