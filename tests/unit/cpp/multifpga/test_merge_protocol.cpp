#include <cassert>
#include <iostream>
#include <unordered_map>
#include <vector>

#include "chronosynth/multifpga/merge_protocol.h"
#include "chronosynth/multifpga/multi_fpga_system.h"
#include "chronosynth/scheduling/scheduler.h"

using namespace chronosynth;
using namespace chronosynth::multifpga;

int main() {
    std::cout << "=== Task 25: Cross-FPGA Merge Protocol tests ===\n";

    MultiFPGASystem sys;
    sys.addFPGA(FPGAId::Controller, "controller");
    sys.addFPGA(FPGAId::Decoder,    "decoder");
    sys.addFPGA(FPGAId::Extra0,     "extra0");

    sys.addLink(FPGAId::Controller, FPGAId::Decoder, 10);
    sys.addLink(FPGAId::Decoder,    FPGAId::Controller, 10);
    sys.addLink(FPGAId::Extra0,     FPGAId::Controller, 10);
    sys.addLink(FPGAId::Controller, FPGAId::Extra0, 10);

    std::vector<scheduling::Operation> ops = {
        {0, 50, "dsp0", std::nullopt, std::nullopt, std::nullopt, {}, "DIGITAL"},
        {1, 30, "dsp1", std::nullopt, std::nullopt, std::nullopt, {}, "DIGITAL"},
        {2, 20, "lut0", std::nullopt, std::nullopt, std::nullopt, {}, "DIGITAL"},
    };

    std::unordered_map<uint64_t, FPGAId> op_to_fpga = {
        {0, FPGAId::Controller},
        {1, FPGAId::Extra0},
        {2, FPGAId::Controller},
    };

    std::vector<Cluster> clusters = {
        {100, {0, 1, 2}, std::optional<uint64_t>(500)}
    };

    MergeProtocol mp(10, 20);

    auto r = mp.insertMergeOperations(ops, clusters, op_to_fpga, sys, 1000);
    assert(r.cross_fpga_clusters.size() == 1 && r.cross_fpga_clusters[0] == 100);
    assert(r.ops.size() == 5);
    assert(r.merge_op_ids.size() == 2);

    const auto& xfer = r.ops[3];
    assert(xfer.opcode == "FEEDBACK");
    assert(xfer.latency_ns == 10);
    assert(xfer.resource == "link:extra0->controller");
    assert(xfer.predecessors.size() == 1 && xfer.predecessors[0] == 1);

    const auto& merge = r.ops[4];
    assert(merge.latency_ns == 20);
    assert(merge.resource == "merge_unit");
    assert(merge.deadline_ns.has_value() && merge.deadline_ns.value() == 500);
    assert(merge.predecessors.size() == 1 && merge.predecessors[0] == xfer.id);
    std::cout << "[OK] cross-FPGA cluster inserted transfer + merge ops.\n";

    scheduling::Scheduler sched;
    auto schedule = sched.schedule(r.ops);
    assert(schedule.feasible);

    std::string diag;
    bool ok = mp.validateDeadlines(r.ops, schedule, diag);
    assert(ok && "deadlines should be met");
    std::cout << "[OK] Z3 schedule feasible, makespan=" << schedule.makespan_ns
              << " ns, deadlines validated.\n";

    uint64_t xfer_start = schedule.start_times.at(xfer.id);
    uint64_t merge_start = schedule.start_times.at(merge.id);
    assert(merge_start >= xfer_start + xfer.latency_ns);
    std::cout << "[OK] transfer -> merge precedence respected.\n";

    std::vector<Cluster> single = { {200, {0, 2}, std::nullopt} };
    auto r2 = mp.insertMergeOperations(ops, single, op_to_fpga, sys, 2000);
    assert(r2.cross_fpga_clusters.empty());
    assert(r2.ops.size() == ops.size());
    assert(r2.merge_op_ids.empty());
    std::cout << "[OK] single-FPGA cluster skipped.\n";

    scheduling::Schedule bad;
    bad.feasible = true;
    bad.makespan_ns = 10000;
    for (const auto& op : r.ops) bad.start_times[op.id] = 0;
    bad.start_times[merge.id] = 490;

    std::string bad_diag;
    bool bad_ok = mp.validateDeadlines(r.ops, bad, bad_diag);
    assert(!bad_ok);
    assert(bad_diag.find("exceeds deadline") != std::string::npos);
    std::cout << "[OK] deadline violation detected:\n" << bad_diag;

    MultiFPGASystem empty;
    empty.addFPGA(FPGAId::Controller, "controller");
    empty.addFPGA(FPGAId::Extra0,     "extra0");
    auto r3 = mp.insertMergeOperations(ops, clusters, op_to_fpga, empty, 3000);
    assert(!r3.diagnostic.empty());
    assert(r3.cross_fpga_clusters.size() == 1);
    std::cout << "[OK] missing link handled gracefully: " << r3.diagnostic;

    std::cout << "\nAll merge-protocol tests passed.\n";
    return 0;
}
