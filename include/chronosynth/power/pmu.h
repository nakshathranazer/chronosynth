#ifndef CHRONOSYNTH_POWER_PMU_H
#define CHRONOSYNTH_POWER_PMU_H

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <nlohmann/json.hpp>

namespace chronosynth::power {

// ---------------------------------------------------------------------
// Task 37 – Power management.
//
//   * ThermalSensor        – on-die temperature, 0.1 °C resolution.
//   * ActivityCounter      – per-block toggle counter + rate.
//   * WorkloadEstimator    – weighted moving average of utilisation.
//   * PowerManagementUnit  – combines them and recommends a DVFS level.
//
// DVFS levels (highest performance -> lowest power):
//   P0: full frequency, full voltage
//   P1: 3/4 frequency, -5% voltage
//   P2: 1/2 frequency, -15% voltage
//   P3: 1/4 frequency, -25% voltage (min)
//
// Policy (in priority order):
//   1. Hard thermal limit   -> force P3 (regardless of workload)
//   2. Soft thermal limit   -> cap at P2 (highest allowed)
//   3. Workload             -> P0 if util >= 80; P1 if >= 50;
//                              P2 if >= 20; else P3
//   4. Hysteresis           -> require the target to differ by at least
//                              `hysteresis_margin` for `hysteresis_samples`
//                              consecutive cycles before switching.
// ---------------------------------------------------------------------

enum class DVFSLevel : uint8_t {
    P0 = 0,   // max performance
    P1 = 1,
    P2 = 2,
    P3 = 3    // min power
};

const char* dvfsLevelName(DVFSLevel l);

struct DVFSProfile {
    DVFSLevel level;
    uint32_t  freq_mhz;
    uint32_t  voltage_mv;
    uint32_t  clock_div;    // 1, 2, 4, 8
    uint32_t  power_mw;     // relative power at this operating point
};

struct PowerConfig {
    // Temperature thresholds, 0.1 °C resolution.
    uint32_t temp_hard_limit   = 950;   // 95.0 °C -> force P3
    uint32_t temp_soft_limit   = 850;   // 85.0 °C -> cap at P2
    uint32_t temp_warn_limit   = 750;   // 75.0 °C -> assert thermal_warn

    // Workload thresholds (%).
    uint32_t workload_p0       = 80;
    uint32_t workload_p1       = 50;
    uint32_t workload_p2       = 20;

    // Hysteresis: target must stay != current for this many consecutive
    // samples before PMU commits the change.
    uint32_t hysteresis_samples = 3;

    // Sensor / counter window.
    uint32_t activity_window_cycles = 1000;
};

// ---------------------------------------------------------------------
// ThermalSensor.
// ---------------------------------------------------------------------
struct ThermalReading {
    uint64_t timestamp_ns = 0;
    uint32_t temp_raw     = 0;   // 0.1 °C units (850 == 85.0 °C)
    bool     valid        = false;
};

class ThermalSensor {
public:
    // sample_lag_cycles: how many calls before a reading appears valid.
    explicit ThermalSensor(uint32_t sample_lag_cycles = 2,
                           uint32_t default_temp_raw = 400);

    void sample(uint64_t now_ns, uint32_t temp_raw);
    const ThermalReading& latest() const { return latest_; }
    bool warmedUp() const { return warm_count_ >= lag_; }

    uint32_t warmCount() const { return warm_count_; }
    uint32_t lagCycles() const { return lag_; }

private:
    uint32_t       lag_;
    uint32_t       warm_count_ = 0;
    ThermalReading latest_;
};

// ---------------------------------------------------------------------
// ActivityCounter.
// ---------------------------------------------------------------------
struct ActivitySnapshot {
    uint64_t window_cycles = 0;
    uint64_t toggles       = 0;
    double   toggle_rate   = 0.0;   // toggles per cycle
};

class ActivityCounter {
public:
    explicit ActivityCounter(uint32_t window_cycles = 1000);

    // `toggles_this_cycle` is the number of signal transitions observed
    // on this block's monitored nets during the most recent cycle.
    void observe(uint32_t toggles_this_cycle);

    ActivitySnapshot snapshot() const;
    uint64_t totalToggles() const { return total_toggles_; }
    uint32_t windowCycles() const { return window_cycles_; }

    void reset();

private:
    uint32_t window_cycles_;
    uint64_t total_toggles_ = 0;
    uint64_t cycle_count_   = 0;
    // Ring of per-cycle counts for the sliding window.
    std::vector<uint32_t> ring_;
    uint32_t              ring_idx_ = 0;
};

// ---------------------------------------------------------------------
// WorkloadEstimator – exponential moving average.
// ---------------------------------------------------------------------
struct WorkloadEstimate {
    double   predicted_utilization = 0.0;   // 0..100
    double   raw_last              = 0.0;
    uint64_t samples               = 0;
};

class WorkloadEstimator {
public:
    // alpha in (0, 1]: larger = more reactive, smaller = smoother.
    explicit WorkloadEstimator(double alpha = 0.25);

    // util_percent is the observed utilisation for the current window.
    WorkloadEstimate observe(double util_percent);

    WorkloadEstimate current() const { return est_; }
    double alpha() const { return alpha_; }
    void reset();

private:
    double           alpha_;
    WorkloadEstimate est_;
};

// ---------------------------------------------------------------------
// PowerManagementUnit.
// ---------------------------------------------------------------------
struct PmuDecision {
    DVFSLevel  level              = DVFSLevel::P0;
    DVFSLevel  target_level       = DVFSLevel::P0;   // before hysteresis
    uint32_t   freq_mhz           = 0;
    uint32_t   voltage_mv         = 0;
    uint32_t   clock_div          = 1;
    uint32_t   power_mw           = 0;

    bool       thermal_hard_tripped = false;
    bool       thermal_soft_capped  = false;
    bool       thermal_warn         = false;
    bool       hysteresis_held      = false;
    uint32_t   hysteresis_counter   = 0;

    uint32_t   temp_raw           = 0;
    double     activity_rate      = 0.0;
    double     workload_predicted = 0.0;
    uint64_t   cycle              = 0;
};

class PowerManagementUnit {
public:
    explicit PowerManagementUnit(const PowerConfig& cfg = {});

    // Evaluate once per clock / decision window.
    PmuDecision evaluate(ThermalSensor&           thermal,
                         const ActivitySnapshot&  activity,
                         const WorkloadEstimate&  workload);

    void reset();

    const PowerConfig& config() const { return cfg_; }
    DVFSLevel currentLevel() const { return current_; }
    uint64_t cycleCount() const { return cycle_; }

    // Static table lookup.
    static DVFSProfile profileFor(DVFSLevel level);
    static const std::vector<DVFSProfile>& profiles();

    // Pure function: what level would policy pick with no hysteresis.
    DVFSLevel policyTarget(uint32_t temp_raw, double util) const;

    nlohmann::json toJson(const PmuDecision& d) const;

private:
    PowerConfig cfg_;
    DVFSLevel   current_              = DVFSLevel::P0;
    DVFSLevel   pending_              = DVFSLevel::P0;
    uint32_t    hysteresis_counter_   = 0;
    uint64_t    cycle_                = 0;
};

// ---------------------------------------------------------------------
// SystemVerilog emission.
//
// Emits a single module `chronosynth_pmu` that reads temp_raw,
// activity_raw, workload_raw and drives dvfs_level, clock_div,
// thermal_warn, thermal_hard_tripped.
// ---------------------------------------------------------------------
std::string emitPmuSV(const PowerConfig& cfg = {},
                      const std::string& module_prefix = "chronosynth");

} // namespace chronosynth::power

#endif
