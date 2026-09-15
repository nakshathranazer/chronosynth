#include "chronosynth/multifpga/merge_protocol.h"

#include <algorithm>
#include <set>
#include <sstream>
#include <stdexcept>

namespace chronosynth::multifpga {

MergeProtocolResult MergeProtocol::insertMergeOperations(
    const std::vector<scheduling::Operation>& ops,
    const std::vector<Cluster>& clusters,
    const std::unordered_map<uint64_t, FPGAId>& op_to_fpga,
    const MultiFPGASystem& system,
    uint64_t next_op_id_base) const
{
    MergeProtocolResult result;
    result.ops = ops;
    uint64_t next_id = next_op_id_base;
    std::ostringstream diag;

    for (const auto& cluster : clusters) {
        std::set<uint32_t> fpgas;
        for (uint64_t op_id : cluster.op_ids) {
            auto it = op_to_fpga.find(op_id);
            if (it != op_to_fpga.end())
                fpgas.insert(static_cast<uint32_t>(it->second));
        }
        if (fpgas.size() <= 1)
            continue;

        result.cross_fpga_clusters.push_back(cluster.id);

        FPGAId home = static_cast<FPGAId>(*fpgas.begin());

        std::vector<uint64_t> transfer_ids;
        for (uint32_t raw : fpgas) {
            FPGAId src = static_cast<FPGAId>(raw);
            if (src == home) continue;

            std::vector<uint64_t> preds;
            for (uint64_t op_id : cluster.op_ids) {
                auto it = op_to_fpga.find(op_id);
                if (it != op_to_fpga.end() && it->second == src)
                    preds.push_back(op_id);
            }

            try {
                scheduling::Operation xfer = system.makeTransferOp(
                    next_id, src, home,
                    /*timestamp_ns*/ 0, /*syndrome_bits*/ 0,
                    cluster.deadline_ns, preds);
                xfer.latency_ns = std::max<uint64_t>(xfer.latency_ns, link_latency_cycles_);
                result.ops.push_back(xfer);
                transfer_ids.push_back(next_id);
                result.merge_op_ids.push_back(next_id);
                ++next_id;
            } catch (const std::out_of_range&) {
                diag << "No link registered for cluster " << cluster.id
                     << " from FPGA " << raw << " to home FPGA "
                     << static_cast<uint32_t>(home) << "\n";
            }
        }

        if (!transfer_ids.empty()) {
            scheduling::Operation merge_op;
            merge_op.id          = next_id;
            merge_op.latency_ns  = merge_overhead_ns_;
            merge_op.resource    = "merge_unit";
            merge_op.deadline_ns = cluster.deadline_ns;
            merge_op.opcode      = "DIGITAL";
            merge_op.predecessors = transfer_ids;
            result.ops.push_back(merge_op);
            result.merge_op_ids.push_back(next_id);
            ++next_id;
        }
    }

    result.diagnostic = diag.str();
    return result;
}

bool MergeProtocol::validateDeadlines(
    const std::vector<scheduling::Operation>& ops,
    const scheduling::Schedule& schedule,
    std::string& diagnostic) const
{
    if (!schedule.feasible) {
        diagnostic = "Schedule is infeasible; cannot validate deadlines.";
        return false;
    }

    std::ostringstream diag;
    bool ok = true;

    for (const auto& op : ops) {
        auto it = schedule.start_times.find(op.id);
        if (it == schedule.start_times.end()) {
            diag << "Op " << op.id << " has no start time in schedule.\n";
            ok = false;
            continue;
        }
        if (!op.deadline_ns.has_value())
            continue;

        const uint64_t finish = it->second + op.latency_ns;
        if (finish > op.deadline_ns.value()) {
            diag << "Op " << op.id
                 << " (resource=" << op.resource
                 << ") finishes at " << finish
                 << " ns, exceeds deadline " << op.deadline_ns.value()
                 << " ns\n";
            ok = false;
        }
    }

    diagnostic = diag.str();
    return ok;
}

} // namespace chronosynth::multifpga
