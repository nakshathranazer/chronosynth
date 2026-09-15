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

        link.step(true, packed, true);
        assert(link.acceptedThisCycle());
        assert(!link.sinkValid());
        assert(link.metrics().transfers_sent == 1);

        for (int i = 1; i <= 9; ++i) {
            link.step(false, 0, false);
            assert(!link.sinkValid());
        }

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
        link.step(false, 0, false);
        assert(link.sinkValid());

        link.step(false, 0, false);
        assert(link.sinkValid());

        link.step(false, 0, true);
        assert(!link.sinkValid());
        std::cout << "Sink hold + consume OK.\n";
    }

    // ---- Test 4: source blocked on ready ----
    {
        InterFPGALink link(1);
        link.step(true, 0xBB, false);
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

    // ---- Test 6: clock retargeting -> latencyNs() != latencyCycles() ----
    {
        InterFPGALink link(10, /*clock_period_ns=*/2);
        assert(link.latencyCycles() == 10);
        assert(link.latencyNs() == 20);
        assert(link.clockPeriodNs() == 2);
        std::cout << "Clock retargeting: 10 cycles @ 2 ns = 20 ns OK.\n";
    }

    // ---- Test 7: elastic buffer with capacity 2 ----
    {
        InterFPGALink link(10, 1, /*capacity=*/2);
        assert(link.capacity() == 2);

        link.step(true, 0xAA, true);          // 1 in flight
        assert(link.acceptedThisCycle());
        link.step(true, 0xBB, true);          // 2 in flight
        assert(link.acceptedThisCycle());

        link.step(true, 0xCC, true);          // full -> rejected
        assert(!link.acceptedThisCycle());
        assert(link.metrics().transfers_sent == 2);
        assert(link.metrics().cycles_blocked_on_full == 1);
        std::cout << "Elastic buffer capacity=2 OK.\n";
    }

    // ---- Test 8: invalid ctor args throw ----
    {
        bool threw = false;
        try { InterFPGALink bad(10, 0); } catch (const std::invalid_argument&) { threw = true; }
        assert(threw);

        threw = false;
        try { InterFPGALink bad(10, 1, 0); } catch (const std::invalid_argument&) { threw = true; }
        assert(threw);
        std::cout << "Invalid ctor args rejected OK.\n";
    }

    std::cout << "All inter-FPGA link tests passed.\n";
    return 0;
}
