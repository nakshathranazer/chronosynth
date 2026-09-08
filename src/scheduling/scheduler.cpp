#include "chronosynth/scheduling/scheduler.h"
#include <z3++.h>
#include <sstream>
#include <map>
#include <unordered_map>

namespace chronosynth::scheduling {

Schedule Scheduler::schedule(const std::vector<Operation>& ops) {
    z3::context c;
    z3::optimize opt(c);

    // Store expressions; use emplace to avoid default construction
    std::unordered_map<uint64_t, z3::expr> t;
    for (const auto& op : ops)
        t.emplace(op.id, c.int_const(("t_" + std::to_string(op.id)).c_str()));

    // start >= 0  (use at() – no default construction)
    for (const auto& op : ops) opt.add(t.at(op.id) >= 0);

    // Precedence
    for (const auto& op : ops) {
        for (auto pred : op.predecessors) {
            uint64_t pred_latency = 0;
            for (const auto& o : ops) if (o.id == pred) { pred_latency = o.latency_ns; break; }
            opt.add(t.at(op.id) >= t.at(pred) + static_cast<int>(pred_latency));
        }
    }

    // Deadlines (use deadline_ns)
    for (const auto& op : ops) {
        if (op.deadline_ns.has_value())
            opt.add(t.at(op.id) + static_cast<int>(op.latency_ns) <= static_cast<int>(op.deadline_ns.value()));
    }

    // Resource conflicts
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
                opt.add(z3::mk_or(vec));
            }
    }

    // Memory ports – key is std::string (matches memory_port type)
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
                opt.add(z3::mk_or(vec));
            }
    }

    // Jitter (use jitter_ns)
    for (const auto& op : ops) {
        if (op.jitter_ns.has_value())
            opt.add(t.at(op.id) % static_cast<int>(op.jitter_ns.value()) == 0);
    }

    // Objective: minimize makespan
    z3::expr M = c.int_const("M");
    for (const auto& op : ops) opt.add(M >= t.at(op.id) + static_cast<int>(op.latency_ns));
    opt.minimize(M);

    Schedule sched;
    z3::check_result res = opt.check();
    if (res == z3::sat) {
        z3::model model = opt.get_model();
        sched.feasible = true;
        for (const auto& op : ops)
            sched.start_times[op.id] = model.eval(t.at(op.id)).get_numeral_int64();
        sched.makespan_ns = model.eval(M).get_numeral_int64();
        sched.diagnostic = "Feasible schedule found.";
    } else {
        sched.feasible = false;
        sched.diagnostic = (res == z3::unsat) ? 
    "Unsat: Scheduling constraints cannot be satisfied (Resource conflict or deadline violation)" 
    : "Solver error.";
    }
    return sched;
}

} // namespace chronosynth::scheduling
