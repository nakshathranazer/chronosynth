#include "chronosynth/scheduling/scheduler.h"
#include <z3++.h>
#include <iostream>
#include <sstream>
#include <set>

namespace chronosynth::scheduling {

Schedule Scheduler::schedule(const std::vector<Operation>& ops) {
    Schedule result;
    result.feasible = false;
    result.makespan_ns = 0;

    if (ops.empty()) {
        result.feasible = true;
        result.makespan_ns = 0;
        return result;
    }

    z3::context ctx;
    z3::solver solver(ctx);

    // Create integer variables for start times – use emplace to avoid default construction.
    std::unordered_map<uint64_t, z3::expr> start_vars;
    for (const auto& op : ops) {
        z3::expr var = ctx.int_const(("t" + std::to_string(op.id)).c_str());
        start_vars.emplace(op.id, var);
        solver.add(var >= 0);
        if (op.deadline_ns.has_value()) {
            solver.add(var + ctx.int_val(op.latency_ns) <= ctx.int_val(op.deadline_ns.value()));
        }
    }

    // 1. Precedence constraints
    for (const auto& op : ops) {
        for (auto pred_id : op.predecessors) {
            auto it = start_vars.find(pred_id);
            if (it != start_vars.end()) {
                const Operation* pred_op = nullptr;
                for (const auto& o : ops) {
                    if (o.id == pred_id) { pred_op = &o; break; }
                }
                if (pred_op) {
                    solver.add(start_vars.at(op.id) >= it->second + ctx.int_val(pred_op->latency_ns));
                }
            }
        }
    }

    // 2. Resource conflicts
    std::unordered_map<std::string, std::vector<uint64_t>> resource_ops;
    for (const auto& op : ops) {
        if (!op.resource.empty()) {
            resource_ops[op.resource].push_back(op.id);
        }
    }
    for (const auto& [res, ids] : resource_ops) {
        for (size_t i = 0; i < ids.size(); ++i) {
            for (size_t j = i + 1; j < ids.size(); ++j) {
                uint64_t id1 = ids[i], id2 = ids[j];
                uint64_t lat1 = 0, lat2 = 0;
                for (const auto& op : ops) {
                    if (op.id == id1) lat1 = op.latency_ns;
                    if (op.id == id2) lat2 = op.latency_ns;
                }
                z3::expr before1 = start_vars.at(id1) + ctx.int_val(lat1) <= start_vars.at(id2);
                z3::expr before2 = start_vars.at(id2) + ctx.int_val(lat2) <= start_vars.at(id1);
                z3::expr_vector args(ctx);
                args.push_back(before1);
                args.push_back(before2);
                solver.add(z3::mk_or(args));
            }
        }
    }

    // 3. Jitter/Alignment
    for (const auto& op : ops) {
        if (op.jitter_ns.has_value() && op.jitter_ns.value() > 0) {
            solver.add(start_vars.at(op.id) % ctx.int_val(op.jitter_ns.value()) == 0);
        }
    }

    // 4. Memory port conflicts
    std::unordered_map<std::string, std::vector<uint64_t>> port_ops;
    for (const auto& op : ops) {
        if (op.memory_port.has_value() && !op.memory_port->empty()) {
            port_ops[op.memory_port.value()].push_back(op.id);
        }
    }
    for (const auto& [port, ids] : port_ops) {
        for (size_t i = 0; i < ids.size(); ++i) {
            for (size_t j = i + 1; j < ids.size(); ++j) {
                uint64_t id1 = ids[i], id2 = ids[j];
                uint64_t lat1 = 0, lat2 = 0;
                for (const auto& op : ops) {
                    if (op.id == id1) lat1 = op.latency_ns;
                    if (op.id == id2) lat2 = op.latency_ns;
                }
                z3::expr before1 = start_vars.at(id1) + ctx.int_val(lat1) <= start_vars.at(id2);
                z3::expr before2 = start_vars.at(id2) + ctx.int_val(lat2) <= start_vars.at(id1);
                z3::expr_vector args(ctx);
                args.push_back(before1);
                args.push_back(before2);
                solver.add(z3::mk_or(args));
            }
        }
    }

    if (solver.check() == z3::sat) {
        result.feasible = true;
        z3::model model = solver.get_model();
        for (const auto& op : ops) {
            z3::expr val = model.eval(start_vars.at(op.id));
            result.start_times[op.id] = val.get_numeral_int64();
        }
        uint64_t max_ts = 0;
        for (const auto& op : ops) {
            uint64_t end = result.start_times[op.id] + op.latency_ns;
            if (end > max_ts) max_ts = end;
        }
        result.makespan_ns = max_ts;
        result.diagnostic = "Scheduling successful";
    } else {
        result.feasible = false;
        std::stringstream ss;
        ss << "Unsat. No feasible schedule found. Try relaxing deadlines or resource constraints.";
        result.diagnostic = ss.str();
    }

    return result;
}

} // namespace chronosynth::scheduling
