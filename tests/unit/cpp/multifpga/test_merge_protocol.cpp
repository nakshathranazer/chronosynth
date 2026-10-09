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
    // Needed by the per-home-FPGA test below: a cluster whose home is
    // Decoder and whose remote endpoint is Extra0 requires this link.
    sys.addLink(FPGAId::Extra0,     FPGAId::Decoder, 10);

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

    MergeProtocol mp(/*merge_overhead_ns*/ 20);

    auto r = mp.insertMergeOperations(ops, clusters, op_to_fpga, sys, 1000);
    assert(r.cross_fpga_clusters.size() == 1 && r.cross_fpga_clusters[0] == 100);
    assert(r.ops.size() == 5);
    assert(r.merge_op_ids.size() == 2);

    const auto& xfer = r.ops[3];
    assert(xfer.opcode == "FEEDBACK");
    assert(xfer.latency_ns == 10);
    assert(xfer.resource == "link:extra0->controller");
    assert(xfer.predecessors.size() == 1 && xfer.predecessors[0] == 1);
    assert(xfer.deadline_ns.has_value() && xfer.deadline_ns.value() == 480);
    std::cout << "[OK] cross-FPGA transfer: 10 ns, deadline 480 ns.\n";

    const auto& merge = r.ops[4];
    assert(merge.latency_ns == 20);
    assert(merge.resource == "merge_unit:controller");
    assert(merge.opcode   == "MERGE");
    assert(merge.deadline_ns.has_value() && merge.deadline_ns.value() == 500);
    assert(merge.predecessors.size() == 1 && merge.predecessors[0] == xfer.id);
    std::cout << "[OK] merge op: 20 ns, resource merge_unit:controller, opcode MERGE.\n";

    assert(r.ops[0].deadline_ns.value() == 480);
    assert(r.ops[1].deadline_ns.value() == 470);
    assert(r.ops[2].deadline_ns.value() == 480);
    std::cout << "[OK] deadlines back-propagated: op0=480, op1=470, op2=480.\n";

    scheduling::Scheduler sched;
    auto schedule = sched.schedule(r.ops);
    assert(schedule.feasible);

    std::string diag;
    bool ok = mp.validateDeadlines(r.ops, schedule, diag);
    assert(ok && "deadlines should be met");
    std::cout << "[OK] schedule feasible, makespan=" << schedule.makespan_ns
              << " ns, deadlines validated.\n";

    uint64_t xfer_start  = schedule.start_times.at(xfer.id);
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

    // ---- per-home-FPGA merge resource naming ----
    {
        std::unordered_map<uint64_t, FPGAId> m2 = {
            {0, FPGAId::Extra0}, {1, FPGAId::Decoder}, {2, FPGAId::Controller}
        };
        std::vector<Cluster> c2 = { {301, {0, 1}, std::nullopt} };
        auto r4 = mp.insertMergeOperations(ops, c2, m2, sys, 4000);
        bool found = false;
        for (const auto& o : r4.ops)
            if (o.opcode == "MERGE" && o.resource == "merge_unit:decoder") found = true;
        assert(found && "expected merge_unit:decoder for home=Decoder");
        std::cout << "[OK] per-home-FPGA merge resource naming works.\n";
    }

    std::cout << "\nAll merge-protocol tests passed.\n";
    return 0;
}
