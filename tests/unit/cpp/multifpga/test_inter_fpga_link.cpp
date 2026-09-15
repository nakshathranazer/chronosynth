#include <cassert>
#include <iostream>
#include "chronosynth/multifpga/inter_fpga_link.h"

using namespace chronosynth::multifpga;

int main() {
    // ---- Test 1: payload packing round-trip ----
    {
        SyndromePacket p{0x00ABCDEF, 12345};
        uint64_t packed = packSyndromePacket(p);
        auto unpacked = unpackSyndromePacket(packed);
        assert(unpacked.syndrome_bits == p.syndrome_bits);
        assert(unpacked.timestamp_ns  == p.timestamp_ns);
        std::cout << "Packing round-trip OK.\n";
    }

    // ---- Test 2: latency is exactly 10 cycles ----
    {
        InterFPGALink link(10);
        SyndromePacket p{0xDEAD, 42};
        uint64_t packed = packSyndromePacket(p);

        // Cycle 0: source presents valid, dest ready -> accepted
        link.step(true, packed, true);
        assert(link.acceptedThisCycle());
        assert(!link.sinkValid());
        assert(link.metrics().transfers_sent == 1);

        // Cycles 1..9: nothing arrives at sink
        for (int i = 1; i <= 9; ++i) {
            link.step(false, 0, false);
            assert(!link.sinkValid());
        }

        // Cycle 10: transfer arrives
        link.step(false, 0, false);
        assert(link.sinkValid());
        assert(link.sinkPayload() == packed);
        assert(link.metrics().transfers_received == 1);
        std::cout << "Latency=10 cycles OK.\n";
    }

    // ---- Test 3: sink not ready -> transfer waits at sink ----
    {
        InterFPGALink link(2);
        link.step(true, 0xAA, true);
        link.step(false, 0, false);
        link.step(false, 0, false);   // arrives
        assert(link.sinkValid());

        // Not ready: sink stays valid
        link.step(false, 0, false);
        assert(link.sinkValid());

        // Ready: cleared next cycle
        link.step(false, 0, true);
        assert(!link.sinkValid());
        std::cout << "Sink hold + consume OK.\n";
    }

    // ---- Test 4: source blocked on ready ----
    {
        InterFPGALink link(1);
        link.step(true, 0xBB, false);  // valid but not ready
        assert(!link.acceptedThisCycle());
        assert(link.metrics().cycles_blocked_on_ready == 1);
        assert(link.metrics().transfers_sent == 0);
        std::cout << "Source-blocked-on-ready metric OK.\n";
    }

    // ---- Test 5: idle cycles counted ----
    {
        InterFPGALink link(1);
        for (int i = 0; i < 5; ++i) link.step(false, 0, false);
        assert(link.metrics().cycles_idle == 5);
        std::cout << "Idle cycle metric OK.\n";
    }

    std::cout << "All inter-FPGA link tests passed.\n";
    return 0;
}
