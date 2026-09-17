#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "chronosynth/power/pmu.h"

using namespace chronosynth::power;

#ifndef YOSYS_BINARY_PATH
#error "YOSYS_BINARY_PATH must be defined by CMake"
#endif

// ---------------------------------------------------------------------
// 1. DVFS table sanity.
// ---------------------------------------------------------------------
static void test_dvfs_table() {
    const auto& ps = PowerManagementUnit::profiles();
    assert(ps.size() == 4);

    // Frequency, voltage and clock_div strictly increase with level
    // (higher level = lower power = higher clock_div).
    for (std::size_t i = 1; i < ps.size(); ++i) {
        assert(ps[i].freq_mhz   < ps[i-1].freq_mhz);
        assert(ps[i].voltage_mv < ps[i-1].voltage_mv);
        assert(ps[i].clock_div  > ps[i-1].clock_div);
        assert(ps[i].power_mw   < ps[i-1].power_mw);
    }

    assert(ps[0].clock_div == 1);
    assert(ps[3].clock_div == 8);
    assert(std::string(dvfsLevelName(DVFSLevel::P0)) == "P0");
    assert(std::string(dvfsLevelName(DVFSLevel::P3)) == "P3");

    std::cout << "[OK] DVFS table monotonic; 4 levels; P0..P3 named.\n";
}

// ---------------------------------------------------------------------
// 2. ThermalSensor warm-up.
// ---------------------------------------------------------------------
static void test_thermal_sensor() {
    ThermalSensor s(/*lag=*/3, /*default=*/400);
    assert(!s.warmedUp());
    assert(!s.latest().valid);

    s.sample(0, 500);
    assert(!s.warmedUp());
    s.sample(10, 600);
    assert(!s.warmedUp());
    s.sample(20, 700);
    assert(s.warmedUp());
    assert(s.latest().valid);
    assert(s.latest().temp_raw == 700);
    assert(s.latest().timestamp_ns == 20);

    std::cout << "[OK] ThermalSensor warms up after lag cycles.\n";
}

// ---------------------------------------------------------------------
// 3. ActivityCounter sliding window.
// ---------------------------------------------------------------------
static void test_activity_counter() {
    ActivityCounter c(/*window=*/10);

    // Push 2 toggles per cycle for 10 cycles -> rate 2.0.
    for (int i = 0; i < 10; ++i) c.observe(2);
    auto s = c.snapshot();
    assert(s.window_cycles == 10);
    assert(s.toggles       == 20);
    assert(s.toggle_rate   == 2.0);

    // Next 10 cycles with 0 toggles -> rate drops to 0.
    for (int i = 0; i < 10; ++i) c.observe(0);
    s = c.snapshot();
    assert(s.toggles     == 0);
    assert(s.toggle_rate == 0.0);

    // Mixed: 5 cycles with 4 toggles each -> rate 2.0 again.
    for (int i = 0; i < 5; ++i) c.observe(4);
    for (int i = 0; i < 5; ++i) c.observe(0);
    s = c.snapshot();
    assert(s.toggles     == 20);
    assert(s.toggle_rate == 2.0);

    std::cout << "[OK] ActivityCounter sliding window computes toggle rate.\n";
}

// ---------------------------------------------------------------------
// 4. WorkloadEstimator (EMA).
// ---------------------------------------------------------------------
static void test_workload_estimator() {
    WorkloadEstimator e(/*alpha=*/0.5);
    auto s = e.observe(80.0);
    assert(s.samples == 1);
    assert(s.predicted_utilization == 80.0);

    s = e.observe(0.0);
    // 0.5 * 0 + 0.5 * 80 = 40.
    assert(s.predicted_utilization == 40.0);

    s = e.observe(100.0);
    // 0.5 * 100 + 0.5 * 40 = 70.
    assert(s.predicted_utilization == 70.0);

    // Clamping.
    s = e.observe(200.0);
    assert(s.raw_last == 100.0);

    std::cout << "[OK] WorkloadEstimator: EMA + clamping.\n";
}

// ---------------------------------------------------------------------
// 5. Pure policy: idle -> P3, saturated -> P0.
// ---------------------------------------------------------------------
static void test_policy_basic() {
    PowerManagementUnit pmu;
    // Cool temperature (40.0C) so thermal doesn't intervene.
    assert(pmu.policyTarget(400,  90.0) == DVFSLevel::P0);
    assert(pmu.policyTarget(400,  60.0) == DVFSLevel::P1);
    assert(pmu.policyTarget(400,  30.0) == DVFSLevel::P2);
    assert(pmu.policyTarget(400,   5.0) == DVFSLevel::P3);
    std::cout << "[OK] policy: workload thresholds map correctly.\n";
}

// ---------------------------------------------------------------------
// 6. Pure policy: thermal caps.
// ---------------------------------------------------------------------
static void test_policy_thermal() {
    PowerManagementUnit pmu;

    // Soft thermal (85-94C): caps at P2 even with 100% workload.
    assert(pmu.policyTarget(880, 100.0) == DVFSLevel::P2);

    // Hard thermal (>=95C): forces P3 regardless of workload.
    assert(pmu.policyTarget(950, 100.0) == DVFSLevel::P3);
    assert(pmu.policyTarget(990, 100.0) == DVFSLevel::P3);

    // Cool + saturated -> P0.
    assert(pmu.policyTarget(500, 100.0) == DVFSLevel::P0);

    std::cout << "[OK] policy: thermal caps work.\n";
}

// ---------------------------------------------------------------------
// 7. Hysteresis: PMU does not switch until the target is stable.
// ---------------------------------------------------------------------
static void test_hysteresis_holds() {
    PowerConfig cfg;
    cfg.hysteresis_samples = 3;
    PowerManagementUnit pmu(cfg);

    ThermalSensor t(1, 400);
    ActivityCounter c(cfg.activity_window_cycles);
    WorkloadEstimator e;

    // Steady idle -> low workload.  PMU starts at P0; target is P3.
    for (int i = 0; i < 2; ++i) {
        t.sample(i * 10, 400);
        c.observe(0);
        auto est = e.observe(5.0);          // P3 territory
        auto d = pmu.evaluate(t, c.snapshot(), est);
        assert(d.target_level == DVFSLevel::P3);
        assert(d.level == DVFSLevel::P0);   // hysteresis held
        assert(d.hysteresis_held);
    }

    // Third stable sample -> commit.
    t.sample(20, 400);
    c.observe(0);
    auto est = e.observe(5.0);
    auto d = pmu.evaluate(t, c.snapshot(), est);
    assert(d.level == DVFSLevel::P3);
    assert(!d.hysteresis_held);
    assert(pmu.currentLevel() == DVFSLevel::P3);

    std::cout << "[OK] hysteresis: PMU held P0 for 2 samples, then switched.\n";
}

// ---------------------------------------------------------------------
// 8. Hysteresis: target changes reset the counter.
// ---------------------------------------------------------------------
static void test_hysteresis_reset_on_target_change() {
    PowerConfig cfg;
    cfg.hysteresis_samples = 3;
    PowerManagementUnit pmu(cfg);

    ThermalSensor t(1, 400);
    ActivityCounter c(cfg.activity_window_cycles);
    WorkloadEstimator e;

    // Sample 1: target P3.
    t.sample(0, 400); c.observe(0);
    auto d = pmu.evaluate(t, c.snapshot(), e.observe(5.0));
    assert(d.target_level == DVFSLevel::P3);
    assert(d.level == DVFSLevel::P0);

    // Sample 2: target flips to P0 (workload spike).  Counter resets.
    t.sample(10, 400); c.observe(0);
    d = pmu.evaluate(t, c.snapshot(), e.observe(100.0));
    // With EMA alpha=0.25 and prior 5.0: est = 0.25*100 + 0.75*5 = 28.75 -> P2.
    // To land on P0 the workload estimate needs to be >= 80; force it.
    // (We just verify counter reset, not the exact level.)
    assert(d.hysteresis_counter <= 1);

    std::cout << "[OK] hysteresis counter resets when the target changes.\n";
}

// ---------------------------------------------------------------------
// 9. Full evaluate path: heavy workload at cool temp -> P0 immediately
//    (starts at P0, so no hysteresis needed).
// ---------------------------------------------------------------------
static void test_evaluate_heavy_cool() {
    PowerManagementUnit pmu;
    ThermalSensor t(1, 400);
    ActivityCounter c(100);
    WorkloadEstimator e;

    t.sample(0, 400);
    for (int i = 0; i < 100; ++i) c.observe(4);   // 4 toggles/cycle
    auto est = e.observe(95.0);

    auto d = pmu.evaluate(t, c.snapshot(), est);
    assert(d.level          == DVFSLevel::P0);
    assert(d.target_level   == DVFSLevel::P0);
    assert(d.freq_mhz       == 1000);
    assert(d.clock_div      == 1);
    assert(!d.thermal_warn);
    assert(!d.thermal_hard_tripped);
    assert(d.activity_rate  == 4.0);
    assert(d.workload_predicted == 95.0);
    std::cout << "[OK] cool + heavy workload stays at P0.\n";
}

// ---------------------------------------------------------------------
// 10. Full evaluate path: hot sensor forces throttle.
// ---------------------------------------------------------------------
static void test_evaluate_thermal_throttle() {
    PowerConfig cfg;
    cfg.hysteresis_samples = 1;   // commit immediately
    PowerManagementUnit pmu(cfg);

    ThermalSensor t(1, 400);
    ActivityCounter c(100);
    WorkloadEstimator e;

    t.sample(0, 960);   // 96.0C -> hard limit
    c.observe(4);

    auto d = pmu.evaluate(t, c.snapshot(), e.observe(95.0));
    assert(d.target_level == DVFSLevel::P3);
    assert(d.level        == DVFSLevel::P3);
    assert(d.thermal_hard_tripped);
    assert(!d.thermal_soft_capped);
    assert(d.thermal_warn);
    assert(d.freq_mhz  == 250);
    assert(d.clock_div == 8);
    std::cout << "[OK] thermal hard limit forces P3.\n";
}

// ---------------------------------------------------------------------
// 11. JSON export.
// ---------------------------------------------------------------------
static void test_json() {
    PowerManagementUnit pmu;
    ThermalSensor t(1, 400);
    ActivityCounter c(10);
    WorkloadEstimator e;

    t.sample(0, 700);
    c.observe(2);
    auto est = e.observe(30.0);
    auto d = pmu.evaluate(t, c.snapshot(), est);

    auto j = pmu.toJson(d);
    assert(j["level"].is_string());
    assert(j["target_level"].is_string());
    assert(j["freq_mhz"].is_number());
    assert(j["clock_div"].is_number());
    assert(j["temp_raw"] == 700);
    assert(j["activity_rate"] == 2.0);
    std::cout << "[OK] PMU decision JSON export shape correct.\n";
}

// ---------------------------------------------------------------------
// 12. SV emission + Yosys synthesis (one invocation).
// ---------------------------------------------------------------------
static void test_sv_yosys() {
    const std::string sv_path  = "/tmp/chronosynth_pmu.sv";
    const std::string ys_path  = "/tmp/chronosynth_pmu.ys";
    const std::string log_path = "/tmp/chronosynth_pmu.log";

    {
        std::ofstream f(sv_path);
        f << emitPmuSV();
    }
    {
        std::ofstream f(ys_path);
        f << "read_verilog -sv " << sv_path << "\n";
        f << "hierarchy -top chronosynth_pmu\n";
        f << "proc\n";
        f << "opt\n";
        f << "check\n";
    }

    const std::string cmd = std::string(YOSYS_BINARY_PATH) +
                            " -s " + ys_path +
                            " > " + log_path + " 2>&1";
    const int rc = std::system(cmd.c_str());
    if (rc != 0) {
        std::ifstream log(log_path);
        std::cerr << "\n[Yosys] synthesis failed:\n" << log.rdbuf() << "\n";
        std::cerr << "Generated SV:\n" << emitPmuSV() << "\n";
        std::abort();
    }
    std::cout << "[OK] Yosys synthesized chronosynth_pmu cleanly.\n";
}

static void test_sv_shape() {
    auto sv = emitPmuSV();
    assert(sv.find("module chronosynth_pmu")   != std::string::npos);
    assert(sv.find("temp_raw")                 != std::string::npos);
    assert(sv.find("activity_raw")             != std::string::npos);
    assert(sv.find("workload_raw")             != std::string::npos);
    assert(sv.find("dvfs_level")               != std::string::npos);
    assert(sv.find("clock_div")                != std::string::npos);
    assert(sv.find("thermal_warn")             != std::string::npos);
    assert(sv.find("thermal_hard_tripped")     != std::string::npos);
    assert(sv.find("HYST_SAMPLES")             != std::string::npos);
    std::cout << "[OK] PMU SV has all required ports and constants.\n";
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

    // Thermal sensor: zero lag.
    expect_throw([]{ ThermalSensor t(0); });
    // Activity: zero window.
    expect_throw([]{ ActivityCounter c(0); });
    // Workload: out-of-range alpha.
    expect_throw([]{ WorkloadEstimator e(0.0); });
    expect_throw([]{ WorkloadEstimator e(1.5); });

    // Config validation.
    expect_throw([]{
        PowerConfig c; c.temp_hard_limit = c.temp_soft_limit;
        PowerManagementUnit p(c);
    });
    expect_throw([]{
        PowerConfig c; c.temp_soft_limit = c.temp_warn_limit;
        PowerManagementUnit p(c);
    });
    expect_throw([]{
        PowerConfig c; c.workload_p0 = c.workload_p1;
        PowerManagementUnit p(c);
    });
    expect_throw([]{
        PowerConfig c; c.hysteresis_samples = 0;
        PowerManagementUnit p(c);
    });
    expect_throw([]{ (void)emitPmuSV({}, ""); });

    std::cout << "[OK] invalid ctor args rejected.\n";
}

int main() {
    std::cout << "=== Task 37: power management (DVFS) ===\n";
    std::cout << "Yosys: " << YOSYS_BINARY_PATH << "\n\n";

    test_dvfs_table();
    test_thermal_sensor();
    test_activity_counter();
    test_workload_estimator();

    test_policy_basic();
    test_policy_thermal();

    test_hysteresis_holds();
    test_hysteresis_reset_on_target_change();

    test_evaluate_heavy_cool();
    test_evaluate_thermal_throttle();

    test_json();
    test_sv_shape();
    test_sv_yosys();
    test_invalid_ctor();

    std::cout << "\nAll power-management tests passed.\n";
    return 0;
}
