#include "chronosynth/scheduling/greedy_scheduler.h"
#include <algorithm>
#include <unordered_map>
#include <map>
#include <set>
#include <queue>
#include <vector>

namespace chronosynth::scheduling {

std::optional<Schedule> GreedyScheduler::schedule(const std::vector<Operation>& ops) {
    if (ops.empty()) {
        Schedule empty;
        empty.feasible = true;
        empty.makespan_ns = 0;
        empty.diagnostic = "Empty schedule.";
        return empty;
    }

    // Build a map from id to Operation pointer.
    std::unordered_map<uint64_t, const Operation*> id_to_op;
    for (const auto& op : ops) {
        id_to_op[op.id] = &op;
    }

    // Compute indegree for topological sorting.
    std::unordered_map<uint64_t, uint64_t> indegree;
    for (const auto& op : ops) {
        indegree[op.id] = 0;
    }
    for (const auto& op : ops) {
        for (auto pred_id : op.predecessors) {
            indegree[op.id]++; // increment indegree of successor
        }
    }

    // Priority queue: sort by deadline (earliest first), then by id.
    auto cmp = [&](uint64_t a, uint64_t b) {
        auto da = id_to_op[a]->deadline_ns;
        auto db = id_to_op[b]->deadline_ns;
        if (da.has_value() && db.has_value() && da.value() != db.value())
            return da.value() > db.value(); // min-heap: smallest deadline first
        if (da.has_value()) return false;
        if (db.has_value()) return true;
        return a > b;
    };
    std::priority_queue<uint64_t, std::vector<uint64_t>, decltype(cmp)> pq(cmp);

    // Initialize queue with nodes with indegree 0.
    for (const auto& [id, deg] : indegree) {
        if (deg == 0) {
            pq.push(id);
        }
    }

    std::vector<uint64_t> topo_order;
    while (!pq.empty()) {
        uint64_t id = pq.top(); pq.pop();
        topo_order.push_back(id);
        // For each successor of this node, decrement indegree.
        // Find successors by scanning all ops whose predecessors include this id.
        for (const auto& op : ops) {
            if (std::find(op.predecessors.begin(), op.predecessors.end(), id) != op.predecessors.end()) {
                uint64_t succ = op.id;
                if (--indegree[succ] == 0) {
                    pq.push(succ);
                }
            }
        }
    }

    // If topo_order size < ops.size(), there is a cycle – but we assume acyclic.
    if (topo_order.size() != ops.size()) {
        // Fallback: sort by id (should not happen).
        for (const auto& op : ops) {
            if (std::find(topo_order.begin(), topo_order.end(), op.id) == topo_order.end()) {
                topo_order.push_back(op.id);
            }
        }
    }

    // Now schedule in topological order.
    std::unordered_map<uint64_t, uint64_t> start_times;
    std::map<std::string, uint64_t> resource_end_time;
    std::map<std::string, uint64_t> port_end_time;

    bool feasible = true;
    std::string diagnostic;

    for (uint64_t id : topo_order) {
        const auto& op = *id_to_op[id];
        uint64_t earliest_start = 0;

        // Precedence: all predecessors must have start times.
        for (auto pred_id : op.predecessors) {
            auto it = start_times.find(pred_id);
            if (it != start_times.end()) {
                const Operation* pred_op = id_to_op.at(pred_id);
                earliest_start = std::max(earliest_start, it->second + pred_op->latency_ns);
            }
        }

        uint64_t start = earliest_start;

        // Resource conflict
        if (!op.resource.empty()) {
            auto it = resource_end_time.find(op.resource);
            if (it != resource_end_time.end()) {
                start = std::max(start, it->second);
            }
        }
        // Memory port conflict
        if (op.memory_port.has_value() && !op.memory_port->empty()) {
            auto it = port_end_time.find(op.memory_port.value());
            if (it != port_end_time.end()) {
                start = std::max(start, it->second);
            }
        }

        // Jitter alignment
        if (op.jitter_ns.has_value() && op.jitter_ns.value() > 0) {
            uint64_t j = op.jitter_ns.value();
            start = ((start + j - 1) / j) * j;
        }

        // Check deadline (soft)
        if (op.deadline_ns.has_value() && start + op.latency_ns > op.deadline_ns.value()) {
            feasible = false;
            diagnostic = "Op " + std::to_string(op.id) + " misses deadline (start=" + std::to_string(start) +
                         ", latency=" + std::to_string(op.latency_ns) +
                         ", deadline=" + std::to_string(op.deadline_ns.value()) + ")";
        }

        start_times[op.id] = start;
        if (!op.resource.empty()) {
            resource_end_time[op.resource] = start + op.latency_ns;
        }
        if (op.memory_port.has_value() && !op.memory_port->empty()) {
            port_end_time[op.memory_port.value()] = start + op.latency_ns;
        }
    }

    // Compute makespan
    uint64_t makespan = 0;
    for (const auto& [id, st] : start_times) {
        const auto& op = *id_to_op[id];
        makespan = std::max(makespan, st + op.latency_ns);
    }

    Schedule result;
    result.feasible = feasible;
    result.makespan_ns = makespan;
    result.start_times = start_times;
    result.diagnostic = feasible ? "Greedy schedule succeeded" : "Greedy schedule: " + diagnostic;
    return result;
}

} // namespace chronosynth::scheduling
