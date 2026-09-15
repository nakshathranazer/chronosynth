#ifndef CHRONOSYNTH_MULTIFPGA_MERGE_PROTOCOL_H
#define CHRONOSYNTH_MULTIFPGA_MERGE_PROTOCOL_H

#include "chronosynth/multifpga/multi_fpga_system.h"
#include "chronosynth/scheduling/scheduler.h"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace chronosynth::multifpga {

struct Cluster {
    uint64_t id;
    std::vector<uint64_t> op_ids;
    std::optional<uint64_t> deadline_ns;
};

struct MergeProtocolResult {
    std::vector<scheduling::Operation> ops;
    std::vector<uint64_t> merge_op_ids;
    std::vector<uint64_t> cross_fpga_clusters;
    std::string diagnostic;
};

class MergeProtocol {
public:
    // merge_overhead_ns : extra latency of the merge op itself.
    // Link latency always comes from the system's InterFPGALink (cycles * ns/cycle).
    explicit MergeProtocol(uint64_t merge_overhead_ns = 20)
        : merge_overhead_ns_(merge_overhead_ns) {}

    MergeProtocolResult insertMergeOperations(
        const std::vector<scheduling::Operation>& ops,
        const std::vector<Cluster>& clusters,
        const std::unordered_map<uint64_t, FPGAId>& op_to_fpga,
        const MultiFPGASystem& system,
        uint64_t next_op_id_base) const;

    bool validateDeadlines(const std::vector<scheduling::Operation>& ops,
                           const scheduling::Schedule& schedule,
                           std::string& diagnostic) const;

    uint64_t mergeOverheadNs() const { return merge_overhead_ns_; }

private:
    uint64_t merge_overhead_ns_;
};

} // namespace chronosynth::multifpga

#endif
