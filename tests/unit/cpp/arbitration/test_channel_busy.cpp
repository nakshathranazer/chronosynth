#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include "chronosynth/arbitration/channel_busy.h"

using namespace chronosynth;
using namespace chronosynth::arbitration;

#ifndef YOSYS_BINARY_PATH
#error "YOSYS_BINARY_PATH must be defined by CMake"
#endif

// ---------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------
static ResourceRequest mkReq(uint64_t id, uint32_t ch,
                             uint64_t start_ns, uint64_t dur_ns)
{
    ResourceRequest r;
    r.op_id         = id;
    r.channel       = ch;
    r.start_time_ns = start_ns;
    r.duration_ns   = dur_ns;
    return r;
}

// ---------------------------------------------------------------------
// 1. ChannelBusyMask basics.
// ---------------------------------------------------------------------
static void test_mask_basics() {
    ChannelBusyMask m;
    assert(m.allFree());
    assert(!m.anyBusy());

    m.set(0);
    m.set(5);
    m.set(63);
    assert(m.isBusy(0));
    assert(m.isBusy(5));
    assert(m.isBusy(63));
    assert(!m.isBusy(1));
    assert(m.countBusy() == 3);
    assert(m.countFree(64) == 61);

    m.clear(5);
    assert(!m.isBusy(5));
    assert(m.countBusy() == 2);

    m.clearAll();
    assert(m.allFree());
    std::cout << "[OK] ChannelBusyMask set/clear/isBusy/count.\n";
}

static void test_mask_out_of_range() {
    ChannelBusyMask m;
    auto expect_throw = [&](auto fn) {
        bool threw = false;
        try { fn(); } catch (const std::out_of_range&) { threw = true; }
        assert(threw);
    };
    expect_throw([&]{ m.set(64); });
    expect_throw([&]{ m.clear(64); });
    expect_throw([&]{ (void)m.isBusy(64); });
    std::cout << "[OK] ChannelBusyMask rejects channel >= 64.\n";
}

static void test_mask_find() {
    ChannelBusyMask m;
    // Free bits: 0,1,3,5..63.  Busy: 2,4.
    m.set(2); m.set(4);

    assert(m.findFirstFree(0) == 0);
    assert(m.findFirstFree(1) == 1);
    assert(m.findFirstFree(2) == 3);
    assert(m.findFirstFree(3) == 3);
    assert(m.findFirstFree(4) == 5);

    assert(m.findFirstBusy(0) == 2);
    assert(m.findFirstBusy(3) == 4);
    assert(m.findFirstBusy(5) == -1);

    assert(m.findLastFree(63) == 63);
    assert(m.findLastFree(4) == 3);
    assert(m.findLastFree(2) == 1);

    // Fully busy -> no free slot.
    m.setAll();
    assert(m.findFirstFree(0) == -1);
    assert(m.findFirstBusy(0) == 0);

    std::cout << "[OK] ChannelBusyMask findFirstFree/findLastFree/findFirstBusy.\n";
}

// ---------------------------------------------------------------------
// 2. Compile-time arbitration.
// ---------------------------------------------------------------------
static void test_compile_time_clean() {
    ResourceArbitrator arb(8);
    std::vector<ResourceRequest> reqs = {
        mkReq(0, 0,   0, 10),
        mkReq(1, 0, 100, 10),    // same channel, no overlap
        mkReq(2, 1,   0, 10),    // different channel
        mkReq(3, 2,  50, 10),
    };
    auto rep = arb.validateSchedule(reqs);
    assert(!rep.has_conflict);
    std::cout << "[OK] compile-time: non-overlapping requests OK.\n";
}

static void test_compile_time_overlap() {
    ResourceArbitrator arb(8);
    std::vector<ResourceRequest> reqs = {
        mkReq(0, 3, 0,  100),
        mkReq(1, 3, 50, 100),   // overlaps [50,100)
    };
    auto rep = arb.validateSchedule(reqs);
    assert(rep.has_conflict);
    assert(rep.channel == 3);
    assert(rep.op_a == 0);
    assert(rep.op_b == 1);
    assert(rep.overlap_start_ns == 50);
    assert(rep.overlap_end_ns == 100);
    assert(rep.diagnostic.find("Channel 3") != std::string::npos);
    std::cout << "[OK] compile-time: same-channel overlap detected. "
              << rep.diagnostic << "\n";
}

static void test_compile_time_channel_oob() {
    ResourceArbitrator arb(4);
    std::vector<ResourceRequest> reqs = {
        mkReq(0, 4, 0, 10),   // channel 4 does not exist (0..3)
    };
    auto rep = arb.validateSchedule(reqs);
    assert(rep.has_conflict);
    assert(rep.diagnostic.find("only 4 channels") != std::string::npos);
    std::cout << "[OK] compile-time: channel out of range rejected.\n";
}

static void test_compile_time_zero_duration() {
    ResourceArbitrator arb(4);
    std::vector<ResourceRequest> reqs = { mkReq(0, 0, 0, 0) };
    auto rep = arb.validateSchedule(reqs);
    assert(rep.has_conflict);
    assert(rep.diagnostic.find("zero duration") != std::string::npos);
    std::cout << "[OK] compile-time: zero-duration request rejected.\n";
}

static void test_adjacent_windows_ok() {
    // [0,10) and [10,20) on same channel do not overlap (end-exclusive).
    ResourceArbitrator arb(4);
    std::vector<ResourceRequest> reqs = {
        mkReq(0, 0, 0,  10),
        mkReq(1, 0, 10, 10),
    };
    auto rep = arb.validateSchedule(reqs);
    assert(!rep.has_conflict);
    std::cout << "[OK] compile-time: adjacent windows accepted.\n";
}

// ---------------------------------------------------------------------
// 3. Runtime simulation: clean schedule -> zero hardware blocks.
// ---------------------------------------------------------------------
static void test_simulate_clean() {
    ResourceArbitrator arb(8);
    std::vector<ResourceRequest> reqs = {
        mkReq(0, 0,   0, 50),
        mkReq(1, 1,   0, 30),
        mkReq(2, 2,   0, 40),
        mkReq(3, 0, 100, 50),   // same channel, no overlap
    };
    auto cr = arb.validateSchedule(reqs);
    assert(!cr.has_conflict);

    auto sr = arb.simulate(reqs, /*T=*/10);
    assert(sr.grants.size() == reqs.size());
    assert(sr.hardware_block_count == 0);
    for (const auto& g : sr.grants) assert(!g.hardware_blocked);

    std::cout << "[OK] simulate: clean schedule -> 0 hardware blocks.\n";
}

// ---------------------------------------------------------------------
// 4. Runtime simulation: defensive path when compile-time was wrong.
//    Intentionally overlapping requests: the compiler would reject, but
//    the hardware simulation shows how the mask defends itself.
// ---------------------------------------------------------------------
static void test_simulate_defensive() {
    ResourceArbitrator arb(8);
    std::vector<ResourceRequest> reqs = {
        mkReq(0, 0,  0, 40),
        mkReq(1, 0, 10, 40),   // overlaps op 0 on channel 0
        mkReq(2, 0, 20, 40),   // overlaps op 0 and op 1
    };
    // Compile-time correctly identifies this as bad.
    auto cr = arb.validateSchedule(reqs);
    assert(cr.has_conflict);

    // Runtime still grants all three, deferring each to the next tick.
    auto sr = arb.simulate(reqs, /*T=*/10);
    assert(sr.grants.size() == 3);
    assert(sr.hardware_block_count >= 2);
    for (const auto& g : sr.grants)
        assert(g.channel == 0);

    // Order of grants is by ready_at, not by op_id.
    assert(sr.grants[0].op_id == 0);
    assert(sr.grants[0].granted_at_ns == 0);
    assert(sr.grants[1].granted_at_ns >= 40);
    assert(sr.grants[2].granted_at_ns >= sr.grants[1].released_at_ns);

    std::cout << "[OK] simulate: overlapping requests deferred; blocks="
              << sr.hardware_block_count << ".\n";
}

// ---------------------------------------------------------------------
// 5. Runtime simulation on distinct channels runs in parallel.
// ---------------------------------------------------------------------
static void test_simulate_parallel() {
    ResourceArbitrator arb(4);
    std::vector<ResourceRequest> reqs = {
        mkReq(0, 0, 0, 40),
        mkReq(1, 1, 0, 40),
        mkReq(2, 2, 0, 40),
        mkReq(3, 3, 0, 40),
    };
    auto sr = arb.simulate(reqs, 10);
    assert(sr.hardware_block_count == 0);
    for (const auto& g : sr.grants) assert(g.granted_at_ns == 0);
    std::cout << "[OK] simulate: four distinct channels granted in parallel.\n";
}

// ---------------------------------------------------------------------
// 6. Bridge from Operation/Schedule.
// ---------------------------------------------------------------------
static void test_requests_from_schedule() {
    scheduling::Schedule sched;
    sched.feasible = true;
    sched.start_times = { {0, 0}, {1, 0}, {2, 100} };

    std::vector<scheduling::Operation> ops(3);
    ops[0].id = 0; ops[0].resource = "dsp0"; ops[0].latency_ns = 50;
    ops[1].id = 1; ops[1].resource = "lut0"; ops[1].latency_ns = 40;
    ops[2].id = 2; ops[2].resource = "dsp0"; ops[2].latency_ns = 50;

    std::unordered_map<std::string, uint32_t> m = {
        {"dsp0", 0}, {"lut0", 1}
    };
    auto reqs = requestsFromSchedule(ops, sched, m);
    assert(reqs.size() == 3);

    ResourceArbitrator arb(4);
    auto cr = arb.validateSchedule(reqs);
    assert(!cr.has_conflict);

    // Unknown resource name throws.
    bool threw = false;
    std::unordered_map<std::string, uint32_t> empty;
    try { (void)requestsFromSchedule(ops, sched, empty); }
    catch (const std::out_of_range&) { threw = true; }
    assert(threw);

    std::cout << "[OK] requestsFromSchedule maps ops to channel requests.\n";
}

// ---------------------------------------------------------------------
// 7. SV emission shape.
// ---------------------------------------------------------------------
static void test_sv_shape() {
    auto sv = emitBusyMaskArbiterSV(8, "chronosynth");
    assert(sv.find("module chronosynth_busy_mask_arbiter") != std::string::npos);
    assert(sv.find("channel_busy")   != std::string::npos);
    assert(sv.find("conflict_stall") != std::string::npos);
    assert(sv.find("eligible")       != std::string::npos);
    assert(sv.find("busy_q")         != std::string::npos);
    // Defensive check present.
    assert(sv.find("|(req & busy_q)") != std::string::npos);
    std::cout << "[OK] emitted SV has required signals and defensive check.\n";
}

// ---------------------------------------------------------------------
// 8. Yosys synthesis of the emitted SV.
// ---------------------------------------------------------------------
static void test_sv_yosys_synthesis() {
    const std::string sv_path  = "/tmp/chronosynth_busy_mask_arbiter.sv";
    const std::string ys_path  = "/tmp/chronosynth_busy_mask_arbiter.ys";
    const std::string log_path = "/tmp/chronosynth_busy_mask_arbiter.log";

    auto sv = emitBusyMaskArbiterSV(8, "chronosynth");
    { std::ofstream f(sv_path); f << sv; }

    {
        std::ofstream s(ys_path);
        s << "read_verilog -sv " << sv_path << "\n";
        s << "hierarchy -top chronosynth_busy_mask_arbiter\n";
        s << "proc\n";
        s << "opt\n";
        s << "check\n";
    }

    std::string cmd = std::string(YOSYS_BINARY_PATH) + " -s " + ys_path
                    + " > " + log_path + " 2>&1";
    int rc = std::system(cmd.c_str());
    if (rc != 0) {
        std::ifstream log(log_path);
        std::cerr << "Yosys synthesis failed on busy-mask arbiter:\n"
                  << log.rdbuf() << "\n";
        std::cerr << "Generated SV:\n" << sv << "\n";
        std::abort();
    }
    std::cout << "[OK] Yosys synthesised chronosynth_busy_mask_arbiter cleanly.\n";
}

// ---------------------------------------------------------------------
// 9. JSON export.
// ---------------------------------------------------------------------
static void test_json() {
    ResourceArbitrator arb(4);

    // Conflict JSON.
    auto cr = arb.validateSchedule({ mkReq(0, 0, 0, 10), mkReq(1, 0, 5, 10) });
    auto cj = arb.toJson(cr);
    assert(cj["has_conflict"] == true);
    assert(cj["channel"] == 0);
    assert(cj["op_a"] == 0);
    assert(cj["op_b"] == 1);

    // Simulation JSON.
    auto sr = arb.simulate({ mkReq(0, 0, 0, 10) }, 5);
    auto sj = arb.toJson(sr);
    assert(sj["hardware_block_count"] == 0);
    assert(sj["grants"].is_array());
    assert(sj["grants"].size() == 1);
    assert(sj["grants"][0]["channel"] == 0);
    assert(sj["grants"][0]["granted_at_ns"] == 0);

    std::cout << "[OK] JSON export shape correct.\n";
}

// ---------------------------------------------------------------------
// 10. Invalid ctor args and empty input.
// ---------------------------------------------------------------------
static void test_invalid_ctor() {
    auto expect_throw = [](uint32_t n) {
        bool threw = false;
        try { ResourceArbitrator a(n); }
        catch (const std::invalid_argument&) { threw = true; }
        assert(threw);
    };
    expect_throw(0);
    expect_throw(65);

    bool threw = false;
    try { (void)emitBusyMaskArbiterSV(0, "x"); }
    catch (const std::invalid_argument&) { threw = true; }
    assert(threw);

    threw = false;
    try { (void)emitBusyMaskArbiterSV(8, ""); }
    catch (const std::invalid_argument&) { threw = true; }
    assert(threw);

    std::cout << "[OK] invalid ctor args rejected.\n";
}

static void test_empty() {
    ResourceArbitrator arb(4);
    auto cr = arb.validateSchedule({});
    assert(!cr.has_conflict);
    auto sr = arb.simulate({}, 10);
    assert(sr.grants.empty());
    assert(sr.hardware_block_count == 0);
    std::cout << "[OK] empty input handled.\n";
}

int main() {
    std::cout << "=== Task 35: resource arbitration (channel_busy bitmask) ===\n";
    std::cout << "Yosys: " << YOSYS_BINARY_PATH << "\n\n";

    test_mask_basics();
    test_mask_out_of_range();
    test_mask_find();

    test_compile_time_clean();
    test_compile_time_overlap();
    test_compile_time_channel_oob();
    test_compile_time_zero_duration();
    test_adjacent_windows_ok();

    test_simulate_clean();
    test_simulate_defensive();
    test_simulate_parallel();

    test_requests_from_schedule();

    test_sv_shape();
    test_sv_yosys_synthesis();

    test_json();
    test_invalid_ctor();
    test_empty();

    std::cout << "\nAll channel-busy / arbitration tests passed.\n";
    return 0;
}
