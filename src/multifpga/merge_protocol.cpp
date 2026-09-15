#include "chronosynth/multifpga/merge_protocol.h"

#include <algorithm>
#include <set>
#include <sstream>
#include <stdexcept>

namespace chronosynth::multifpga {

namespace {

// Never loosens a deadline.
void tightenDeadline(scheduling::Operation& op, uint64_t new_dl) {
    if (!op.deadline_ns.has_value() || op.deadline_ns.value() > new_dl) {
        op.deadline_ns = new_dl;
    }
}

} // namespace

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
        // 1. Which FPGAs does this cluster touch?
        std::set<uint32_t> fpgas;
        for (uint64_t op_id : cluster.op_ids) {
            auto it = op_to_fpga.find(op_id);
            if (it != op_to_fpga.end())
                fpgas.insert(static_cast<uint32_t>(it->second));
        }
        if (fpgas.size() <= 1)
            continue;

        result.cross_fpga_clusters.push_back(cluster.id);

        // 2. Deterministic home FPGA = lowest enum value.
        FPGAId home = static_cast<FPGAId>(*fpgas.begin());

        // 3. Compute the deadline that the merge's predecessors must meet.
        std::optional<uint64_t> home_dl;
        if (cluster.deadline_ns.has_value()) {
            const uint64_t dl = cluster.deadline_ns.value();
            home_dl = (dl > merge_overhead_ns_) ? (dl - merge_overhead_ns_) : 0;
        }

        // 4. Insert one transfer per non-home FPGA.
        std::vector<uint64_t> transfer_ids;
        std::unordered_map<uint32_t, uint64_t> transfer_latency_ns;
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
                    home_dl, preds);
                transfer_latency_ns[raw] = xfer.latency_ns;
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

        // 5. Insert the merge op (depends on every transfer).
        if (!transfer_ids.empty()) {
            scheduling::Operation merge_op;
            merge_op.id           = next_id;
            merge_op.latency_ns   = merge_overhead_ns_;
            merge_op.resource     = "merge_unit:" + MultiFPGASystem::fpgaName(home);
            merge_op.deadline_ns  = cluster.deadline_ns;
            merge_op.opcode       = "MERGE";
            merge_op.predecessors = transfer_ids;
            result.ops.push_back(merge_op);
            result.merge_op_ids.push_back(next_id);
            ++next_id;
        }

        // 6. Back-propagate deadlines onto all cluster source ops.
        if (home_dl.has_value()) {
            const uint64_t hdl = home_dl.value();
            for (uint64_t op_id : cluster.op_ids) {
                auto fit = op_to_fpga.find(op_id);
                if (fit == op_to_fpga.end()) continue;

                uint64_t op_dl = hdl;
                const uint32_t raw = static_cast<uint32_t>(fit->second);
                if (raw != static_cast<uint32_t>(home)) {
                    auto lt = transfer_latency_ns.find(raw);
                    const uint64_t lat = (lt == transfer_latency_ns.end()) ? 0 : lt->second;
                    op_dl = (hdl > lat) ? (hdl - lat) : 0;
                }

                for (auto& o : result.ops) {
                    if (o.id == op_id) { tightenDeadline(o, op_dl); break; }
                }
            }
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
        if (!op.deadline_ns.has_value()) continue;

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
