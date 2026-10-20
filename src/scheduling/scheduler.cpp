#include "chronosynth/scheduling/scheduler.h"
#include <z3++.h>
#include <cctype>
#include <set>
#include <sstream>
#include <map>
#include <unordered_map>
#include <vector>
#include <algorithm>
#include <memory>

namespace {

using chronosynth::scheduling::Operation;

// ---------------------------------------------------------------------
// Unsat-core extraction.
//
// z3::optimize does not support unsat_core(), even with the option set.
// On UNSAT we re-run the *same* constraint set through a z3::solver,
// wrapping each constraint in (assumption => constraint) so that Z3 can
// return the minimal subset of assumptions that is inconsistent.  The
// tag attached to each constraint is what gets reported.
// ---------------------------------------------------------------------
std::string extractUnsatCore(
    z3::context& c,
    const std::vector<std::pair<std::string, z3::expr>>& constraints,
    const std::vector<Operation>& ops)
{
    z3::solver s(c);
    s.set("unsat_core", true);

    z3::expr_vector assumptions(c);
    std::unordered_map<std::string, std::string> name_to_tag;

    for (std::size_t i = 0; i < constraints.size(); ++i) {
        const std::string name = "__c" + std::to_string(i);
        z3::expr act = c.bool_const(name.c_str());
        s.add(z3::implies(act, constraints[i].second));
        assumptions.push_back(act);
        name_to_tag[name] = constraints[i].first;
    }

    if (s.check(assumptions) != z3::unsat) {
        return "Unsat: solver reported infeasible but no core could be "
               "extracted on re-check.";
    }

    z3::expr_vector core = s.unsat_core();
    std::ostringstream os;
    os << "Unsat core (" << core.size() << " constraint"
       << (core.size() == 1 ? "" : "s") << "): ";
    for (unsigned i = 0; i < core.size(); ++i) {
        const std::string sym = core[i].decl().name().str();
        auto it = name_to_tag.find(sym);
        if (i) os << ", ";
        os << (it != name_to_tag.end() ? it->second : sym);
    }

    // Prose: list every op that appears in the core with its latency
    // and deadline, so the caller can immediately see WHY the
    // constraint is tight.  For example "op4: latency=15 ns,
    // deadline=20 ns" makes it obvious that even a start-at-0 op has
    // only 5 ns of slack, and that if it depends on anything the
    // chain is infeasible.
    std::set<uint64_t> op_ids_in_core;
    for (unsigned i = 0; i < core.size(); ++i) {
        const std::string sym = core[i].decl().name().str();
        auto it = name_to_tag.find(sym);
        const std::string& tag = (it != name_to_tag.end()) ? it->second : sym;
        std::size_t pos = 0;
        while ((pos = tag.find("op", pos)) != std::string::npos) {
            std::size_t start = pos + 2;
            std::size_t end   = start;
            while (end < tag.size() &&
                   std::isdigit(static_cast<unsigned char>(tag[end]))) {
                ++end;
            }
            if (end > start) {
                try {
                    op_ids_in_core.insert(
                        std::stoull(tag.substr(start, end - start)));
                } catch (...) {}
            }
            pos = end;
        }
    }
    if (!op_ids_in_core.empty()) {
        os << "\n  Op context:";
        for (const auto& op : ops) {
            if (!op_ids_in_core.count(op.id)) continue;
            os << "\n    op" << op.id
               << ": latency=" << op.latency_ns << " ns";
            if (op.deadline_ns.has_value()) {
                os << ", deadline=" << op.deadline_ns.value() << " ns";
                if (op.latency_ns > op.deadline_ns.value()) {
                    os << "  <-- latency alone exceeds deadline";
                }
            } else {
                os << ", no deadline";
            }
            if (!op.predecessors.empty()) {
                os << ", preds={";
                for (std::size_t k = 0; k < op.predecessors.size(); ++k) {
                    if (k) os << ",";
                    os << "op" << op.predecessors[k];
                }
                os << "}";
            }
        }
    }
    return os.str();
}

} // namespace

namespace chronosynth::scheduling {

Schedule Scheduler::schedule(const std::vector<Operation>& ops,
                             const std::unordered_map<std::string, uint64_t>& resource_capacities) {
    z3::context c;
    z3::optimize opt(c);

    std::unordered_map<uint64_t, z3::expr> t;
    for (const auto& op : ops)
        t.emplace(op.id, c.int_const(("t_" + std::to_string(op.id)).c_str()));

    // Constraint collection (tagged, for the unsat core).
    std::vector<std::pair<std::string, z3::expr>> constraints;

    // start >= 0
    for (const auto& op : ops)
        constraints.push_back({"start_nonneg(op" + std::to_string(op.id) + ")",
                               t.at(op.id) >= 0});

    // precedence
    for (const auto& op : ops) {
        for (auto pred : op.predecessors) {
            uint64_t pred_latency = 0;
            for (const auto& o : ops) if (o.id == pred) { pred_latency = o.latency_ns; break; }
            constraints.push_back({"precedence(op" + std::to_string(op.id)
                                   + "<-op" + std::to_string(pred) + ")",
                                   t.at(op.id) >= t.at(pred) + static_cast<int>(pred_latency)});
        }
    }

    // deadlines
    for (const auto& op : ops)
        if (op.deadline_ns.has_value())
            constraints.push_back({"deadline(op" + std::to_string(op.id) + ")",
                                   t.at(op.id) + static_cast<int>(op.latency_ns)
                                       <= static_cast<int>(op.deadline_ns.value())});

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
                constraints.push_back({"memory_conflict(op" + std::to_string(a)
                                       + ",op" + std::to_string(b)
                                       + ",port=" + port + ")",
                                       z3::mk_or(vec)});
            }
    }

    // jitter
    for (const auto& op : ops)
        if (op.jitter_ns.has_value())
            constraints.push_back({"jitter(op" + std::to_string(op.id) + ")",
                                   t.at(op.id) % static_cast<int>(op.jitter_ns.value()) == 0});

    // makespan variable and objective
    z3::expr M = c.int_const("M");
    for (const auto& op : ops)
        constraints.push_back({"makespan(op" + std::to_string(op.id) + ")",
                               M >= t.at(op.id) + static_cast<int>(op.latency_ns)});
    opt.minimize(M);

    // Add all initial constraints to the optimizer.
    for (const auto& [tag, expr] : constraints)
        opt.add(expr);

    // Track every constraint ever added, including capacity ones, so the
    // unsat core on the capacity-enforcement path is meaningful.
    std::vector<std::pair<std::string, z3::expr>> all_constraints = constraints;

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
            ? extractUnsatCore(c, constraints, ops)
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
                            z3::expr conflict_expr = z3::mk_or(vec);
                            opt.add(conflict_expr);
                            all_constraints.push_back(
                                {"capacity(op" + std::to_string(a)
                                 + ",op" + std::to_string(b)
                                 + ",res=" + res + ")",
                                 conflict_expr});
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
                                z3::expr conflict_expr = z3::mk_or(vec);
                                opt.add(conflict_expr);
                                all_constraints.push_back(
                                    {"capacity(op" + std::to_string(a)
                                     + ",op" + std::to_string(b)
                                     + ",res=" + res + ")",
                                     conflict_expr});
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
                sched.diagnostic = (res == z3::unsat)
                    ? extractUnsatCore(c, all_constraints, ops)
                    : "Unsat after capacity constraints (solver error).";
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
