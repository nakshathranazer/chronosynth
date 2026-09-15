#include <cassert>
#include <iostream>
#include "chronosynth/multifpga/multi_fpga_system.h"
#include "chronosynth/scheduling/scheduler.h"

using namespace chronosynth;
using namespace chronosynth::multifpga;

int main() {
    MultiFPGASystem sys;
    sys.addFPGA(FPGAId::Controller, "controller");
    sys.addFPGA(FPGAId::Decoder,    "decoder");

    // Default latency = 10 cycles
    auto link = sys.addLink(FPGAId::Controller, FPGAId::Decoder);
    assert(link->latencyCycles() == 10);

    // ---- Resource naming ----
    assert(MultiFPGASystem::linkResourceName(FPGAId::Controller, FPGAId::Decoder)
           == "link:controller->decoder");

    // ---- makeTransferOp produces a FEEDBACK op on the link resource ----
    auto op0 = sys.makeTransferOp(0, FPGAId::Controller, FPGAId::Decoder,
                                  /*timestamp_ns*/ 100, /*syndrome_bits*/ 0xABCD,
                                  /*deadline*/ 1000);
    assert(op0.id == 0);
    assert(op0.latency_ns == 10);
    assert(op0.resource == "link:controller->decoder");
    assert(op0.opcode == "FEEDBACK");
    assert(op0.deadline_ns.has_value() && op0.deadline_ns.value() == 1000);

    // Second transfer that depends on the first (e.g., streaming second chunk)
    auto op1 = sys.makeTransferOp(1, FPGAId::Controller, FPGAId::Decoder,
                                  /*timestamp_ns*/ 200, /*syndrome_bits*/ 0x1234,
                                  /*deadline*/ 2000, /*predecessors*/ {0});
    assert(op1.predecessors.size() == 1 && op1.predecessors[0] == 0);
    std::cout << "makeTransferOp OK.\n";

    // ---- Z3 serializes the two transfers on the shared link ----
    std::vector<scheduling::Operation> ops{op0, op1};
    scheduling::Scheduler sched;
    auto result = sched.schedule(ops);
    assert(result.feasible);
    // op0 and op1 share a resource -> they must be serialized.
    // op1 also depends on op0, so it can only start after op0 finishes.
    // Expected makespan: 10 (op0) + 10 (op1) = 20.
    assert(result.makespan_ns == 20);
    assert(result.start_times.at(1) >= result.start_times.at(0) + 10);
    std::cout << "Z3 schedule serialized both transfers: makespan="
              << result.makespan_ns << " ns\n";

    // ---- Two independent links can run in parallel ----
    sys.addFPGA(FPGAId::Extra0, "extra0");
    sys.addLink(FPGAId::Controller, FPGAId::Extra0, 5);
    assert(sys.allLinkIds().size() == 2);

    auto op2 = sys.makeTransferOp(2, FPGAId::Controller, FPGAId::Extra0,
                                  /*timestamp_ns*/ 0, /*syndrome_bits*/ 0,
                                  /*deadline*/ 100);
    auto op3 = sys.makeTransferOp(3, FPGAId::Controller, FPGAId::Decoder,
                                  /*timestamp_ns*/ 0, /*syndrome_bits*/ 0,
                                  /*deadline*/ 100);
    std::vector<scheduling::Operation> ops2{op2, op3};
    auto result2 = sched.schedule(ops2);
    assert(result2.feasible);
    // Different links -> can overlap. Max(5, 10) = 10.
    assert(result2.makespan_ns == 10);
    std::cout << "Two independent links overlap: makespan="
              << result2.makespan_ns << " ns\n";

    // ---- Cycle-accurate simulation of one actual transfer ----
    {
        SyndromePacket p{0x00ABCDEF, 1234};
        uint64_t packed = packSyndromePacket(p);
        link->resetMetrics();
        link->step(true, packed, true);              // accepted
        for (int i = 0; i < 10; ++i) link->step(false, 0, false);
        assert(link->sinkValid());
        assert(link->sinkPayload() == packed);
        std::cout << "Cycle-accurate link simulation OK.\n";
    }

    std::cout << "All multi-FPGA system tests passed.\n";
    return 0;
}
