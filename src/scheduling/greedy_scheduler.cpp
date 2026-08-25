#include "chronosynth/scheduling/greedy_scheduler.h"
#include <queue>
#include <set>
#include <sstream>

namespace chronosynth::scheduling {

std::optional<Schedule> GreedyScheduler::schedule(const std::vector<Operation>& ops) {
    std::unordered_map<uint64_t, std::vector<uint64_t>> adj;
    std::unordered_map<uint64_t, size_t> indegree;
    for (const auto& op : ops) indegree[op.id] = 0;
    for (const auto& op : ops) {
        for (auto pred : op.predecessors) {
            adj[pred].push_back(op.id);
            indegree[op.id]++;
        }
    }

    std::queue<uint64_t> q;
    for (const auto& [id, deg] : indegree)
        if (deg == 0) q.push(id);

    std::vector<uint64_t> topo;
    while (!q.empty()) {
        auto id = q.front(); q.pop();
        topo.push_back(id);
        for (auto succ : adj[id])
            if (--indegree[succ] == 0) q.push(succ);
    }
    if (topo.size() != ops.size()) {
        Schedule sched;
        sched.feasible = false;
        sched.diagnostic = "Greedy scheduler: cycle detected in precedence graph.";
        return sched;
    }

    Schedule sched;
    sched.feasible = true;
    sched.makespan_ns = 0;
    std::unordered_map<uint64_t, uint64_t> start_times;
    std::unordered_map<std::string, std::vector<std::pair<uint64_t, uint64_t>>> resource_intervals;

    for (auto id : topo) {
        const Operation* op = nullptr;
        for (const auto& o : ops) if (o.id == id) { op = &o; break; }
        if (!op) continue;

        uint64_t earliest = 0;
        for (auto pred : op->predecessors) {
            if (start_times.find(pred) != start_times.end()) {
                uint64_t pred_latency = 0;
                for (const auto& o : ops) if (o.id == pred) { pred_latency = o.latency_ns; break; }
                earliest = std::max(earliest, start_times[pred] + pred_latency);
            }
        }

        if (!op->resource.empty()) {
            auto& intervals = resource_intervals[op->resource];
            uint64_t candidate = earliest;
            bool conflict = true;
            while (conflict) {
                conflict = false;
                for (const auto& [st, en] : intervals) {
                    if (candidate < en && candidate + op->latency_ns > st) {
                        candidate = en;
                        conflict = true;
                        break;
                    }
                }
            }
            earliest = candidate;
            intervals.push_back({earliest, earliest + op->latency_ns});
        }

        if (op->memory_port.has_value()) {
            std::string mem_res = "mem_" + std::to_string(op->memory_port.value());
            auto& intervals = resource_intervals[mem_res];
            uint64_t candidate = earliest;
            bool conflict = true;
            while (conflict) {
                conflict = false;
                for (const auto& [st, en] : intervals) {
                    if (candidate < en && candidate + op->latency_ns > st) {
                        candidate = en;
                        conflict = true;
                        break;
                    }
                }
            }
            earliest = candidate;
            intervals.push_back({earliest, earliest + op->latency_ns});
        }

        if (op->jitter.has_value() && op->jitter.value() > 0) {
            uint64_t rem = earliest % op->jitter.value();
            if (rem != 0) earliest += op->jitter.value() - rem;
        }

        start_times[id] = earliest;
        sched.makespan_ns = std::max(sched.makespan_ns, earliest + op->latency_ns);
    }

    sched.start_times = start_times;
    std::ostringstream diag;
    bool all_ok = true;
    for (const auto& op : ops) {
        if (op.deadline.has_value()) {
            uint64_t end = start_times[op.id] + op.latency_ns;
            if (end > op.deadline.value()) {
                all_ok = false;
                diag << "Op " << op.id << " misses deadline (start=" << start_times[op.id]
                     << ", latency=" << op.latency_ns << ", deadline=" << op.deadline.value() << ")\n";
            }
        }
    }
    sched.diagnostic = diag.str();
    return sched;
}

} // namespace chronosynth::scheduling
