#include "chronosynth/scheduling/scheduler.h"
#include <z3++.h>
#include <iostream>
#include <sstream>
#include <set>
#include <map>

namespace chronosynth::scheduling {

Schedule Scheduler::schedule(const std::vector<Operation>& ops) {
    Schedule result;
    result.feasible = false;
    result.makespan_ns = 0;

    if (ops.empty()) {
        result.feasible = true;
        result.makespan_ns = 0;
        result.diagnostic = "Empty schedule, no constraints.";
        return result;
    }

    z3::context ctx;
    z3::solver solver(ctx);
    solver.set("unsat_core", true);

    std::map<uint64_t, z3::expr> start_vars;
    std::vector<std::pair<z3::expr, std::string>> constraint_infos;

    auto add_constraint = [&](z3::expr expr, const std::string& desc) {
        z3::expr assumption = ctx.bool_const(("ass" + std::to_string(constraint_infos.size())).c_str());
        // For older Z3 (4.8.x), use solver.add(expr, assumption) instead of assert_and_track.
        solver.add(expr, assumption);
        constraint_infos.push_back({assumption, desc});
        return assumption;
    };

    // Create start variables and add basic constraints.
    for (const auto& op : ops) {
        z3::expr var = ctx.int_const(("t" + std::to_string(op.id)).c_str());
        start_vars.emplace(op.id, var);
        add_constraint(var >= 0, "Start time of op " + std::to_string(op.id) + " must be >= 0");
        if (op.deadline_ns.has_value()) {
            add_constraint(var + ctx.int_val(op.latency_ns) <= ctx.int_val(op.deadline_ns.value()),
                           "Op " + std::to_string(op.id) + " must finish by " + std::to_string(op.deadline_ns.value()) + " ns");
        }
    }

    // 1. Precedence
    for (const auto& op : ops) {
        for (auto pred_id : op.predecessors) {
            auto it = start_vars.find(pred_id);
            if (it != start_vars.end()) {
                const Operation* pred_op = nullptr;
                for (const auto& o : ops) {
                    if (o.id == pred_id) { pred_op = &o; break; }
                }
                if (pred_op) {
                    std::string desc = "Op " + std::to_string(op.id) + " must start after op " + std::to_string(pred_id) + " finishes (latency " + std::to_string(pred_op->latency_ns) + " ns)";
                    add_constraint(start_vars.at(op.id) >= start_vars.at(pred_id) + ctx.int_val(pred_op->latency_ns), desc);
                }
            }
        }
    }

    // 2. Resource conflicts
    std::map<std::string, std::vector<uint64_t>> resource_ops;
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
                std::string desc = "Resource " + res + " conflict between ops " + std::to_string(id1) + " and " + std::to_string(id2);
                z3::expr before1 = start_vars.at(id1) + ctx.int_val(lat1) <= start_vars.at(id2);
                z3::expr before2 = start_vars.at(id2) + ctx.int_val(lat2) <= start_vars.at(id1);
                z3::expr_vector args(ctx);
                args.push_back(before1);
                args.push_back(before2);
                add_constraint(z3::mk_or(args), desc);
            }
        }
    }

    // 3. Jitter
    for (const auto& op : ops) {
        if (op.jitter_ns.has_value() && op.jitter_ns.value() > 0) {
            std::string desc = "Op " + std::to_string(op.id) + " start must be multiple of " + std::to_string(op.jitter_ns.value()) + " ns";
            add_constraint(start_vars.at(op.id) % ctx.int_val(op.jitter_ns.value()) == 0, desc);
        }
    }

    // 4. Memory port conflicts
    std::map<std::string, std::vector<uint64_t>> port_ops;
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
                std::string desc = "Memory port " + port + " conflict between ops " + std::to_string(id1) + " and " + std::to_string(id2);
                z3::expr before1 = start_vars.at(id1) + ctx.int_val(lat1) <= start_vars.at(id2);
                z3::expr before2 = start_vars.at(id2) + ctx.int_val(lat2) <= start_vars.at(id1);
                z3::expr_vector args(ctx);
                args.push_back(before1);
                args.push_back(before2);
                add_constraint(z3::mk_or(args), desc);
            }
        }
    }

    z3::expr_vector assumptions(ctx);
    for (const auto& [ass, desc] : constraint_infos) {
        assumptions.push_back(ass);
    }

    z3::check_result check = solver.check(assumptions);
    if (check == z3::sat) {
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
        z3::expr_vector core = solver.unsat_core();
        std::stringstream ss;
        ss << "Unsat. Core constraints:\n";
        if (core.size() == 0) {
            ss << "No core constraints extracted.\n";
        } else {
            for (unsigned i = 0; i < core.size(); ++i) {
                bool found = false;
                for (const auto& [ass, desc] : constraint_infos) {
                    if (ass.id() == core[i].id()) {
                        ss << "- " << desc << "\n";
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    ss << "- Unnamed constraint (assumption id " << core[i].id() << ")\n";
                }
            }
        }
        result.diagnostic = ss.str();
    }

    return result;
}

} // namespace chronosynth::scheduling
