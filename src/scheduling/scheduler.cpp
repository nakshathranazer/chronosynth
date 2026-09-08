#include "chronosynth/scheduling/scheduler.h"
#include <z3++.h>
#include <sstream>
#include <map>
#include <unordered_map>
#include <vector>
#include <functional>

namespace chronosynth::scheduling {

namespace {
// Helper to store constraints with tags for unsat core
struct Constraint {
    std::string tag;
    z3::expr expr;
};
}

Schedule Scheduler::schedule(const std::vector<Operation>& ops) {
    z3::context c;
    z3::optimize opt(c);

    std::unordered_map<uint64_t, z3::expr> t;
    for (const auto& op : ops)
        t.emplace(op.id, c.int_const(("t_" + std::to_string(op.id)).c_str()));

    std::vector<Constraint> constraints;

    // start >= 0
    for (const auto& op : ops) {
        constraints.push_back({"start_nonneg", t.at(op.id) >= 0});
    }

    // precedence
    for (const auto& op : ops) {
        for (auto pred : op.predecessors) {
            uint64_t pred_latency = 0;
            for (const auto& o : ops) if (o.id == pred) { pred_latency = o.latency_ns; break; }
            constraints.push_back({"precedence", t.at(op.id) >= t.at(pred) + static_cast<int>(pred_latency)});
        }
    }

    // deadlines
    for (const auto& op : ops) {
        if (op.deadline_ns.has_value())
            constraints.push_back({"deadline", t.at(op.id) + static_cast<int>(op.latency_ns) <= static_cast<int>(op.deadline_ns.value())});
    }

    // resource conflicts
    std::map<std::string, std::vector<uint64_t>> resource_ops;
    for (const auto& op : ops) if (!op.resource.empty()) resource_ops[op.resource].push_back(op.id);
    for (const auto& [res, ids] : resource_ops) {
        for (size_t i = 0; i < ids.size(); ++i)
            for (size_t j = i+1; j < ids.size(); ++j) {
                uint64_t a=ids[i], b=ids[j], la=0, lb=0;
                for (const auto& o : ops) { if (o.id == a) la=o.latency_ns; if (o.id == b) lb=o.latency_ns; }
                z3::expr_vector vec(c);
                vec.push_back(t.at(a) + static_cast<int>(la) <= t.at(b));
                vec.push_back(t.at(b) + static_cast<int>(lb) <= t.at(a));
                constraints.push_back({"resource_conflict", z3::mk_or(vec)});
            }
    }

    // memory port conflicts
    std::map<std::string, std::vector<uint64_t>> mem_ops;
    for (const auto& op : ops) if (op.memory_port.has_value()) mem_ops[op.memory_port.value()].push_back(op.id);
    for (const auto& [port, ids] : mem_ops) {
        for (size_t i = 0; i < ids.size(); ++i)
            for (size_t j = i+1; j < ids.size(); ++j) {
                uint64_t a=ids[i], b=ids[j], la=0, lb=0;
                for (const auto& o : ops) { if (o.id == a) la=o.latency_ns; if (o.id == b) lb=o.latency_ns; }
                z3::expr_vector vec(c);
                vec.push_back(t.at(a) + static_cast<int>(la) <= t.at(b));
                vec.push_back(t.at(b) + static_cast<int>(lb) <= t.at(a));
                constraints.push_back({"memory_conflict", z3::mk_or(vec)});
            }
    }

    // jitter
    for (const auto& op : ops) {
        if (op.jitter_ns.has_value())
            constraints.push_back({"jitter", t.at(op.id) % static_cast<int>(op.jitter_ns.value()) == 0});
    }

    // makespan variable and constraints
    z3::expr M = c.int_const("M");
    for (const auto& op : ops)
        constraints.push_back({"makespan", M >= t.at(op.id) + static_cast<int>(op.latency_ns)});
    opt.minimize(M);

    // Add all constraints to optimizer
    for (const auto& con : constraints)
        opt.add(con.expr);

    Schedule sched;
    z3::check_result res = opt.check();
    if (res == z3::sat) {
        z3::model model = opt.get_model();
        sched.feasible = true;
        for (const auto& op : ops)
            sched.start_times[op.id] = model.eval(t.at(op.id)).get_numeral_int64();
        sched.makespan_ns = model.eval(M).get_numeral_int64();
        sched.diagnostic = "Feasible schedule found (minimized makespan).";
    } else {
        sched.feasible = false;
        sched.diagnostic = "Unsat: Scheduling constraints cannot be satisfied.";
        // Try to extract unsat core for better diagnostics
        z3::solver solver(c);
        z3::expr_vector assumptions(c);
        std::vector<z3::expr> flags;
        std::unordered_map<std::string, int> flag_index;
        for (size_t i = 0; i < constraints.size(); ++i) {
            std::string flag_name = "p_" + std::to_string(i);
            z3::expr flag = c.bool_const(flag_name.c_str());
            solver.add(z3::implies(flag, constraints[i].expr));
            assumptions.push_back(flag);
            flags.push_back(flag);
            flag_index[flag_name] = i;
        }
        solver.set("unsat_core", true);
        z3::check_result core_res = solver.check(assumptions);
        if (core_res == z3::unsat) {
            z3::expr_vector core = solver.unsat_core();
            std::string core_msg = "Unsat core tags: ";
            for (unsigned i = 0; i < core.size(); ++i) {
                std::string flag_name = core[i].to_string();
                auto it = flag_index.find(flag_name);
                if (it != flag_index.end()) {
                    core_msg += constraints[it->second].tag + " ";
                }
            }
            sched.diagnostic = core_msg;
        }
    }
    return sched;
}

} // namespace chronosynth::scheduling
