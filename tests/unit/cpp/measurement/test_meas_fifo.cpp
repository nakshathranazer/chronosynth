#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "chronosynth/measurement/meas_fifo.h"

using namespace chronosynth::measurement;

#ifndef YOSYS_BINARY_PATH
#error "YOSYS_BINARY_PATH must be defined by CMake"
#endif

// ---------------------------------------------------------------------
// Helpers.
// ---------------------------------------------------------------------
static MeasFifoEntry mkEntry(uint32_t syn, uint64_t t, uint32_t rnd = 0,
                             uint8_t flags = 0)
{
    MeasFifoEntry e;
    e.syndrome_bits = syn;
    e.timestamp_ns  = t;
    e.round_id      = rnd;
    e.flags         = flags;
    return e;
}

// ---------------------------------------------------------------------
// 1. FIFO size matches the spec: 128 × 64 = 8192 bytes = 8 KB.
// ---------------------------------------------------------------------
static void test_fifo_spec_size() {
    MeasurementFifo fifo;
    assert(fifo.capacity() == 128);
    assert(fifo.entryBytes() == 64);
    assert(fifo.totalBytes() == 8192);
    assert(fifo.totalBytes() == 8u * 1024u);
    assert(MeasFifoEntry::BITS == 512);
    std::cout << "[OK] FIFO is 128 x 64 B = 8192 B (8 KB).\n";
}

// ---------------------------------------------------------------------
// 2. Push / pop basic.
// ---------------------------------------------------------------------
static void test_fifo_push_pop() {
    MeasurementFifo fifo;
    assert(fifo.empty());
    assert(!fifo.full());

    for (uint32_t i = 0; i < 10; ++i)
        assert(fifo.push(mkEntry(0xAB000000u + i, 100 + i, i)));
    assert(fifo.occupancy() == 10);
    assert(!fifo.empty());

    MeasFifoEntry e;
    for (uint32_t i = 0; i < 10; ++i) {
        assert(fifo.pop(e));
        assert(e.syndrome_bits == 0xAB000000u + i);
        assert(e.timestamp_ns == 100 + i);
        assert(e.round_id     == i);
    }
    assert(fifo.empty());
    assert(!fifo.pop(e));
    std::cout << "[OK] FIFO push/pop FIFO order preserved.\n";
}

// ---------------------------------------------------------------------
// 3. Overflow -> drop counter increments, entry not stored.
// ---------------------------------------------------------------------
static void test_fifo_overflow() {
    MeasurementFifo fifo;
    for (uint32_t i = 0; i < fifo.capacity(); ++i)
        assert(fifo.push(mkEntry(i, i)));
    assert(fifo.full());
    assert(fifo.occupancy() == fifo.capacity());

    // Overflow.
    assert(!fifo.push(mkEntry(0xDEAD, 0xDEAD)));
    assert(!fifo.push(mkEntry(0xBEEF, 0xBEEF)));
    assert(fifo.stats().drops == 2);
    assert(fifo.occupancy() == fifo.capacity());

    std::cout << "[OK] FIFO overflow: 2 drops counted, occupancy unchanged.\n";
}

// ---------------------------------------------------------------------
// 4. High watermark + reset.
// ---------------------------------------------------------------------
static void test_fifo_watermark_reset() {
    MeasurementFifo fifo;
    for (uint32_t i = 0; i < 40; ++i) fifo.push(mkEntry(i, i));
    assert(fifo.stats().high_watermark == 40);

    MeasFifoEntry e;
    for (int i = 0; i < 30; ++i) fifo.pop(e);
    assert(fifo.occupancy() == 10);
    assert(fifo.stats().high_watermark == 40);   // still the peak

    fifo.reset();
    assert(fifo.occupancy() == 0);
    assert(fifo.empty());
    assert(fifo.stats().high_watermark == 40);   // lifetime counter kept
    std::cout << "[OK] high watermark preserved across reset.\n";
}

// ---------------------------------------------------------------------
// 5. FSM stays in MAIN_LOOP when no interrupt is pending.
// ---------------------------------------------------------------------
static void test_fsm_idle() {
    MeasurementFifo fifo;
    MeasurementInterruptController ctl;

    for (int i = 0; i < 5; ++i) {
        auto s = ctl.step(/*pending=*/false, /*adc_valid=*/false, {}, fifo);
        assert(s.state == MeasFsmState::MAIN_LOOP);
        assert(!s.isr_active);
        assert(!s.entered_isr_this_cycle);
    }
    assert(ctl.ctxSaves() == 0);
    assert(ctl.ctxRestores() == 0);
    std::cout << "[OK] FSM idle when no pending interrupt.\n";
}

// ---------------------------------------------------------------------
// 6. FSM enters ISR on pending, drains FIFO, returns to main.
//    Pre-load 3 entries, assert pending for one cycle, then watch.
// ---------------------------------------------------------------------
static void test_fsm_isr_drains_fifo() {
    MeasurementFifo fifo;
    for (uint32_t i = 0; i < 3; ++i) fifo.push(mkEntry(0xA0 + i, i));

    MeasurementInterruptController ctl;

    // Cycle 0: pending high -> transition MAIN_LOOP -> ISR_ENTER.
    auto s = ctl.step(true, false, {}, fifo);
    assert(s.entered_isr_this_cycle);
    assert(s.state == MeasFsmState::MAIN_LOOP);   // state AT start of cycle
    assert(ctl.state() == MeasFsmState::ISR_ENTER);

    // Now pending is de-asserted.  The ISR keeps running until FIFO empty.
    int cycles_popped = 0;
    for (int i = 0; i < 20 && ctl.isrActive(); ++i) {
        auto sn = ctl.step(false, false, {}, fifo);
        if (sn.popped_this_cycle) ++cycles_popped;
    }

    assert(cycles_popped == 3);
    assert(fifo.empty());
    assert(ctl.entriesHandled() == 3);
    assert(ctl.ctxSaves() == 1);
    assert(ctl.ctxRestores() == 1);
    assert(ctl.state() == MeasFsmState::MAIN_LOOP);

    std::cout << "[OK] FSM: entered ISR, drained 3 entries, returned to MAIN_LOOP.\n";
}

// ---------------------------------------------------------------------
// 7. Context save and restore happen exactly once per ISR invocation.
// ---------------------------------------------------------------------
static void test_fsm_context_cycles() {
    MeasurementFifo fifo;
    fifo.push(mkEntry(0x11, 1));

    MeasurementInterruptController ctl;
    ctl.step(true, false, {}, fifo);              // MAIN_LOOP -> ISR_ENTER

    // Walk through the entire ISR until we're back in MAIN_LOOP.
    std::vector<MeasFsmState> seen;
    for (int i = 0; i < 20; ++i) {
        seen.push_back(ctl.state());
        auto s = ctl.step(false, false, {}, fifo);
        if (s.exited_isr_this_cycle) break;
    }

    // Expect to see: ISR_ENTER, ISR_FETCH, ISR_EXECUTE, ISR_FETCH, ISR_EXIT.
    assert(seen.size() >= 5);
    assert(seen[0] == MeasFsmState::ISR_ENTER);
    assert(seen[1] == MeasFsmState::ISR_FETCH);
    assert(seen[2] == MeasFsmState::ISR_EXECUTE);
    assert(seen[3] == MeasFsmState::ISR_FETCH);
    assert(seen[4] == MeasFsmState::ISR_EXIT);

    assert(ctl.ctxSaves() == 1);
    assert(ctl.ctxRestores() == 1);
    assert(ctl.state() == MeasFsmState::MAIN_LOOP);
    std::cout << "[OK] FSM: exact state sequence and single save/restore.\n";
}

// ---------------------------------------------------------------------
// 8. ADC pushes while ISR is running land in the FIFO.
// ---------------------------------------------------------------------
static void test_fsm_adc_while_isr() {
    MeasurementFifo fifo;
    fifo.push(mkEntry(0x01, 0));
    fifo.push(mkEntry(0x02, 1));

    MeasurementInterruptController ctl;
    ctl.step(true, false, {}, fifo);       // enter ISR

    // Two cycles of ISR: also push a new ADC sample each cycle.
    ctl.step(false, true, mkEntry(0x03, 2), fifo);
    ctl.step(false, true, mkEntry(0x04, 3), fifo);

    // Drain to completion.
    while (ctl.isrActive())
        ctl.step(false, false, {}, fifo);

    // All 4 entries handled (2 original + 2 pushed during ISR).
    assert(ctl.entriesHandled() == 4);
    assert(fifo.empty());
    std::cout << "[OK] FSM: ADC pushes during ISR all get handled.\n";
}

// ---------------------------------------------------------------------
// 9. FIFO overflow while ISR running -> drops counted.
// ---------------------------------------------------------------------
static void test_fsm_overflow_during_isr() {
    MeasurementFifo fifo;
    // Fill FIFO completely.
    for (uint32_t i = 0; i < fifo.capacity(); ++i)
        fifo.push(mkEntry(i, i));

    MeasurementInterruptController ctl;
    ctl.step(true, false, {}, fifo);       // enter ISR

    // Push one extra per ISR cycle; should be dropped.
    // Cycle 1: still in ISR_ENTER, no pop yet -> push drops.
    ctl.step(false, true, mkEntry(0xDEAD, 99), fifo);
    assert(fifo.stats().drops == 1);

    // Cycle 2: ISR_FETCH pops, then push succeeds.
    ctl.step(false, true, mkEntry(0xBEEF, 100), fifo);
    assert(fifo.stats().drops == 1);
    assert(fifo.occupancy() == fifo.capacity());
    std::cout << "[OK] FSM: FIFO overflow while ISR running counted as drops.\n";
}

// ---------------------------------------------------------------------
// 10. Re-arming: after returning to MAIN_LOOP, a new pending enters ISR again.
// ---------------------------------------------------------------------
static void test_fsm_rearms() {
    MeasurementFifo fifo;
    MeasurementInterruptController ctl;

    // First ISR with 1 entry.
    fifo.push(mkEntry(0x10, 0));
    ctl.step(true, false, {}, fifo);
    while (ctl.isrActive()) ctl.step(false, false, {}, fifo);
    assert(ctl.ctxSaves() == 1);

    // Second ISR with 2 entries.
    fifo.push(mkEntry(0x20, 1));
    fifo.push(mkEntry(0x21, 2));
    ctl.step(true, false, {}, fifo);
    while (ctl.isrActive()) ctl.step(false, false, {}, fifo);

    assert(ctl.ctxSaves() == 2);
    assert(ctl.ctxRestores() == 2);
    assert(ctl.entriesHandled() == 3);
    std::cout << "[OK] FSM: re-arms on subsequent pending events.\n";
}

// ---------------------------------------------------------------------
// 11. JSON export.
// ---------------------------------------------------------------------
static void test_json() {
    MeasurementFifo fifo;
    fifo.push(mkEntry(0xAA, 1));
    fifo.push(mkEntry(0xBB, 2));
    auto j = fifo.toJson();
    assert(j["entry_bytes"] == 64);
    assert(j["depth"]       == 128);
    assert(j["total_bytes"] == 8192);
    assert(j["occupancy"]   == 2);
    assert(j["pushes"]      == 2);
    std::cout << "[OK] FIFO JSON export shape correct.\n";
}

// ---------------------------------------------------------------------
// 12. SV emission + Yosys synthesis.
// ---------------------------------------------------------------------
static void test_sv_yosys() {
    // Yosys's `hierarchy -top <X>` prunes every module not reachable
    // from X.  Since neither meas_fifo nor meas_isr instantiates the
    // other, running both through one Yosys invocation deletes the
    // second module before we can target it.
    //
    // Fix: synthesise each module in its own Yosys invocation.
    const std::string fifo_sv_path = "/tmp/chronosynth_meas_fifo.sv";
    const std::string isr_sv_path  = "/tmp/chronosynth_meas_isr.sv";

    {
        std::ofstream f(fifo_sv_path);
        f << emitMeasFifoSV();
    }
    {
        std::ofstream f(isr_sv_path);
        f << emitMeasIsrSV();
    }

    auto synthesise_one = [&](const std::string& sv_path,
                              const std::string& top,
                              const std::string& tag) {
        const std::string ys_path  = "/tmp/chronosynth_meas_" + tag + ".ys";
        const std::string log_path = "/tmp/chronosynth_meas_" + tag + ".log";

        {
            std::ofstream f(ys_path);
            f << "read_verilog -sv " << sv_path << "\n";
            f << "hierarchy -top " << top << "\n";
            f << "proc\n";
            f << "opt\n";
            f << "check\n";
        }

        const std::string cmd =
            std::string(YOSYS_BINARY_PATH) + " -s " + ys_path +
            " > " + log_path + " 2>&1";
        const int rc = std::system(cmd.c_str());
        if (rc != 0) {
            std::ifstream log(log_path);
            std::cerr << "\n[Yosys] synthesis failed for top=" << top
                      << " (tag=" << tag << ")\n";
            std::cerr << log.rdbuf() << "\n";
            std::cerr << "SV: " << sv_path << "\n";
            std::cerr << "YS: " << ys_path << "\n";
            std::cerr << "Log: " << log_path << "\n";
            std::abort();
        }
    };

    synthesise_one(fifo_sv_path, "chronosynth_meas_fifo", "fifo");
    synthesise_one(isr_sv_path,  "chronosynth_meas_isr",  "isr");

    std::cout << "[OK] Yosys synthesized meas_fifo + meas_isr cleanly "
                 "(one invocation each).\n";
}

static void test_sv_shape() {
    auto fifo_sv = emitMeasFifoSV();
    assert(fifo_sv.find("module chronosynth_meas_fifo") != std::string::npos);
    assert(fifo_sv.find("ENTRY_BITS = 512")             != std::string::npos);
    assert(fifo_sv.find("DEPTH      = 128")             != std::string::npos);
    assert(fifo_sv.find("8192 bytes")                   != std::string::npos);
    assert(fifo_sv.find("overflow")                     != std::string::npos);

    auto isr_sv = emitMeasIsrSV();
    assert(isr_sv.find("module chronosynth_meas_isr")   != std::string::npos);
    assert(isr_sv.find("measurement_pending")           != std::string::npos);
    assert(isr_sv.find("ctx_save")                      != std::string::npos);
    assert(isr_sv.find("ctx_restore")                   != std::string::npos);
    assert(isr_sv.find("S_MAIN_LOOP")                   != std::string::npos);
    assert(isr_sv.find("S_ISR_FETCH")                   != std::string::npos);
    std::cout << "[OK] emitted SV has required modules and signals.\n";
}

// ---------------------------------------------------------------------
// 13. Invalid ctor args.
// ---------------------------------------------------------------------
static void test_invalid_ctor() {
    auto expect_throw = [](auto fn) {
        bool threw = false;
        try { fn(); }
        catch (const std::invalid_argument&) { threw = true; }
        assert(threw);
    };

    expect_throw([]{
        MeasFifoConfig c; c.depth = 0;
        MeasurementFifo f(c);
    });
    expect_throw([]{
        MeasFifoConfig c; c.entry_bytes = 0;
        MeasurementFifo f(c);
    });
    expect_throw([]{
        MeasInterruptConfig c; c.isr_enter_cycles = 0;
        MeasurementInterruptController ctl(c);
    });
    expect_throw([]{
        MeasInterruptConfig c; c.isr_exit_cycles = 0;
        MeasurementInterruptController ctl(c);
    });
    expect_throw([]{ (void)emitMeasFifoSV({}, ""); });
    expect_throw([]{ (void)emitMeasIsrSV(""); });

    std::cout << "[OK] invalid ctor args rejected.\n";
}

int main() {
    std::cout << "=== Task 36: measurement interrupts + meas_fifo ===\n";
    std::cout << "Yosys: " << YOSYS_BINARY_PATH << "\n\n";

    test_fifo_spec_size();
    test_fifo_push_pop();
    test_fifo_overflow();
    test_fifo_watermark_reset();

    test_fsm_idle();
    test_fsm_isr_drains_fifo();
    test_fsm_context_cycles();
    test_fsm_adc_while_isr();
    test_fsm_overflow_during_isr();
    test_fsm_rearms();

    test_json();
    test_sv_shape();
    test_sv_yosys();
    test_invalid_ctor();

    std::cout << "\nAll measurement / meas_fifo tests passed.\n";
    return 0;
}
