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

// A logical cluster of ops that must be merged (possibly across FPGAs).
struct Cluster {
    uint64_t id;
    std::vector<uint64_t> op_ids;          // scheduling::Operation::id values
    std::optional<uint64_t> deadline_ns;   // cluster-level deadline (propagated to merge op)
};

struct MergeProtocolResult {
    std::vector<scheduling::Operation> ops;   // original ops + inserted transfers + merge
    std::vector<uint64_t> merge_op_ids;       // ids of all inserted ops (transfers + merge)
    std::vector<uint64_t> cross_fpga_clusters;// clusters that were multi-FPGA
    std::string diagnostic;
};

class MergeProtocol {
public:
    MergeProtocol(uint32_t link_latency_cycles = 10,
                  uint64_t merge_overhead_ns    = 20)
        : link_latency_cycles_(link_latency_cycles),
          merge_overhead_ns_(merge_overhead_ns) {}

    MergeProtocolResult insertMergeOperations(
        const std::vector<scheduling::Operation>& ops,
        const std::vector<Cluster>& clusters,
        const std::unordered_map<uint64_t, FPGAId>& op_to_fpga,
        const MultiFPGASystem& system,
        uint64_t next_op_id_base) const;

    bool validateDeadlines(const std::vector<scheduling::Operation>& ops,
                           const scheduling::Schedule& schedule,
                           std::string& diagnostic) const;

    uint32_t linkLatencyCycles() const { return link_latency_cycles_; }
    uint64_t mergeOverheadNs()   const { return merge_overhead_ns_; }

private:
    uint32_t link_latency_cycles_;
    uint64_t merge_overhead_ns_;
};

} // namespace chronosynth::multifpga

#endif
