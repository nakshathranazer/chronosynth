#include "chronosynth/scheduling/scheduler.h"
#include <z3++.h>
#include <sstream>
#include <map>
#include <unordered_map>
#include <vector>
#include <algorithm>
#include <memory>

namespace chronosynth::scheduling {

Schedule Scheduler::schedule(const std::vector<Operation>& ops,
                             const std::unordered_map<std::string, uint64_t>& resource_capacities) {
    z3::context c;
    z3::optimize opt(c);

    std::unordered_map<uint64_t, z3::expr> t;
    for (const auto& op : ops)
        t.emplace(op.id, c.int_const(("t_" + std::to_string(op.id)).c_str()));

    // Constraint collection (optional, for unsat core)
    std::vector<std::pair<std::string, z3::expr>> constraints;

    // start >= 0
    for (const auto& op : ops)
        constraints.push_back({"start_nonneg", t.at(op.id) >= 0});

    // precedence
    for (const auto& op : ops) {
        for (auto pred : op.predecessors) {
            uint64_t pred_latency = 0;
            for (const auto& o : ops) if (o.id == pred) { pred_latency = o.latency_ns; break; }
            constraints.push_back({"precedence", t.at(op.id) >= t.at(pred) + static_cast<int>(pred_latency)});
        }
    }

    // deadlines
    for (const auto& op : ops)
        if (op.deadline_ns.has_value())
            constraints.push_back({"deadline", t.at(op.id) + static_cast<int>(op.latency_ns) <= static_cast<int>(op.deadline_ns.value())});

    // memory port conflicts (always mutual exclusion)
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
    for (const auto& op : ops)
        if (op.jitter_ns.has_value())
            constraints.push_back({"jitter", t.at(op.id) % static_cast<int>(op.jitter_ns.value()) == 0});

    // makespan variable and objective
    z3::expr M = c.int_const("M");
    for (const auto& op : ops)
        constraints.push_back({"makespan", M >= t.at(op.id) + static_cast<int>(op.latency_ns)});
    opt.minimize(M);

    // Add all initial constraints
    for (const auto& [tag, expr] : constraints)
        opt.add(expr);

    Schedule sched;
    std::unique_ptr<z3::model> model;   // pointer, to avoid default constructor issue

    z3::check_result res = opt.check();
    if (res == z3::sat) {
        model = std::make_unique<z3::model>(opt.get_model());
        sched.feasible = true;
        for (const auto& op : ops)
            sched.start_times[op.id] = model->eval(t.at(op.id)).get_numeral_int64();
        sched.makespan_ns = model->eval(M).get_numeral_int64();
        sched.diagnostic = "Feasible schedule found (minimized makespan).";
    } else {
        sched.feasible = false;
        sched.diagnostic = (res == z3::unsat)
            ? "Unsat: Scheduling constraints cannot be satisfied (Resource conflict or deadline violation)"
            : "Solver error.";
        return sched;
    }

    // ---- Iterative resource capacity enforcement ----
    bool capacity_ok = false;
    std::map<std::string, std::vector<uint64_t>> resource_ops;
    for (const auto& op : ops)
        if (!op.resource.empty())
            resource_ops[op.resource].push_back(op.id);

    do {
        capacity_ok = true;

        for (const auto& [res, ids] : resource_ops) {
            uint64_t cap = 1;
            auto it = resource_capacities.find(res);
            if (it != resource_capacities.end())
                cap = it->second;

            if (cap == 1) {
                for (size_t i = 0; i < ids.size(); ++i) {
                    for (size_t j = i+1; j < ids.size(); ++j) {
                        uint64_t a = ids[i], b = ids[j];
                        uint64_t start_a = sched.start_times.at(a);
                        uint64_t start_b = sched.start_times.at(b);
                        uint64_t lat_a = 0, lat_b = 0;
                        for (const auto& o : ops) {
                            if (o.id == a) lat_a = o.latency_ns;
                            if (o.id == b) lat_b = o.latency_ns;
                        }
                        if (start_a < start_b + lat_b && start_b < start_a + lat_a) {
                            z3::expr_vector vec(c);
                            vec.push_back(t.at(a) + static_cast<int>(lat_a) <= t.at(b));
                            vec.push_back(t.at(b) + static_cast<int>(lat_b) <= t.at(a));
                            opt.add(z3::mk_or(vec));
                            capacity_ok = false;
                        }
                    }
                }
            } else {
                std::vector<uint64_t> time_points;
                for (auto id : ids) {
                    time_points.push_back(sched.start_times.at(id));
                    time_points.push_back(sched.start_times.at(id) + ops.at(id).latency_ns);
                }
                std::sort(time_points.begin(), time_points.end());
                time_points.erase(std::unique(time_points.begin(), time_points.end()), time_points.end());

                for (size_t k = 0; k < time_points.size()-1; ++k) {
                    uint64_t t0 = time_points[k];
                    uint64_t t1 = time_points[k+1];
                    if (t0 == t1) continue;

                    std::vector<uint64_t> active;
                    for (auto id : ids) {
                        uint64_t start = sched.start_times.at(id);
                        uint64_t end = start + ops.at(id).latency_ns;
                        if (start < t1 && end > t0)
                            active.push_back(id);
                    }
                    if (active.size() > cap) {
                        for (size_t i = 0; i < active.size(); ++i) {
                            for (size_t j = i+1; j < active.size(); ++j) {
                                uint64_t a = active[i], b = active[j];
                                uint64_t la = ops.at(a).latency_ns, lb = ops.at(b).latency_ns;
                                z3::expr_vector vec(c);
                                vec.push_back(t.at(a) + static_cast<int>(la) <= t.at(b));
                                vec.push_back(t.at(b) + static_cast<int>(lb) <= t.at(a));
                                opt.add(z3::mk_or(vec));
                            }
                        }
                        capacity_ok = false;
                    }
                }
            }
        }

        if (!capacity_ok) {
            res = opt.check();
            if (res != z3::sat) {
                sched.feasible = false;
                sched.diagnostic = "Unsat after capacity constraints.";
                return sched;
            }
            model = std::make_unique<z3::model>(opt.get_model());
            sched.feasible = true;
            for (const auto& op : ops)
                sched.start_times[op.id] = model->eval(t.at(op.id)).get_numeral_int64();
            sched.makespan_ns = model->eval(M).get_numeral_int64();
            sched.diagnostic = "Feasible schedule found (minimized makespan).";
        }
    } while (!capacity_ok);

    return sched;
}

} // namespace chronosynth::scheduling
