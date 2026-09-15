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

    auto link = sys.addLink(FPGAId::Controller, FPGAId::Decoder);
    assert(link->latencyCycles() == 10);
    assert(link->latencyNs()     == 10);   // default 1 ns / cycle

    assert(MultiFPGASystem::linkResourceName(FPGAId::Controller, FPGAId::Decoder)
           == "link:controller->decoder");
    assert(MultiFPGASystem::fpgaName(FPGAId::Extra2) == "extra2");

    auto op0 = sys.makeTransferOp(0, FPGAId::Controller, FPGAId::Decoder,
                                  100, 0xABCD, 1000);
    assert(op0.id == 0);
    assert(op0.latency_ns == 10);
    assert(op0.resource == "link:controller->decoder");
    assert(op0.opcode == "FEEDBACK");
    assert(op0.deadline_ns.has_value() && op0.deadline_ns.value() == 1000);
    assert(op0.payload == packSyndromePacket({0xABCD, 100}));
    std::cout << "makeTransferOp OK (latency=10 ns, payload preserved).\n";

    auto op1 = sys.makeTransferOp(1, FPGAId::Controller, FPGAId::Decoder,
                                  200, 0x1234, 2000, {0});
    assert(op1.predecessors.size() == 1 && op1.predecessors[0] == 0);

    std::vector<scheduling::Operation> ops{op0, op1};
    scheduling::Scheduler sched;
    auto result = sched.schedule(ops);
    assert(result.feasible);
    assert(result.makespan_ns == 20);
    std::cout << "Z3 serialized both transfers: makespan=" << result.makespan_ns << " ns\n";

    sys.addFPGA(FPGAId::Extra0, "extra0");
    sys.addLink(FPGAId::Controller, FPGAId::Extra0, 5);
    assert(sys.allLinkIds().size() == 2);

    auto op2 = sys.makeTransferOp(2, FPGAId::Controller, FPGAId::Extra0, 0, 0, 100);
    auto op3 = sys.makeTransferOp(3, FPGAId::Controller, FPGAId::Decoder,    0, 0, 100);
    std::vector<scheduling::Operation> ops2{op2, op3};
    auto result2 = sched.schedule(ops2);
    assert(result2.feasible);
    assert(result2.makespan_ns == 10);
    std::cout << "Two independent links overlap: makespan=" << result2.makespan_ns << " ns\n";

    // ---- Cycle-accurate simulation ----
    {
        SyndromePacket p{0x00ABCDEF, 1234};
        uint64_t packed = packSyndromePacket(p);
        link->resetMetrics();
        link->step(true, packed, true);
        for (int i = 0; i < 10; ++i) link->step(false, 0, false);
        assert(link->sinkValid());
        assert(link->sinkPayload() == packed);
        std::cout << "Cycle-accurate link simulation OK.\n";
    }

    // ---- Clock retargeting: 2 ns/cycle -> 20 ns link latency ----
    {
        MultiFPGASystem sys_2ns(/*clock_period_ns=*/2);
        sys_2ns.addFPGA(FPGAId::Controller, "controller");
        sys_2ns.addFPGA(FPGAId::Decoder,    "decoder");
        auto l2 = sys_2ns.addLink(FPGAId::Controller, FPGAId::Decoder, 10);
        assert(l2->latencyCycles() == 10);
        assert(l2->latencyNs()     == 20);

        auto op_slow = sys_2ns.makeTransferOp(0, FPGAId::Controller, FPGAId::Decoder, 0, 0);
        assert(op_slow.latency_ns == 20);
        std::cout << "Clock retargeting: system 2 ns/cycle -> transfer 20 ns OK.\n";
    }

    std::cout << "All multi-FPGA system tests passed.\n";
    return 0;
}
