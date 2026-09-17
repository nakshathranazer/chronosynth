#include "chronosynth/power/pmu.h"

#include <algorithm>
#include <sstream>
#include <stdexcept>

namespace chronosynth::power {

// ---------------------------------------------------------------------
// Level table.
// ---------------------------------------------------------------------
const char* dvfsLevelName(DVFSLevel l) {
    switch (l) {
        case DVFSLevel::P0: return "P0";
        case DVFSLevel::P1: return "P1";
        case DVFSLevel::P2: return "P2";
        case DVFSLevel::P3: return "P3";
    }
    throw std::runtime_error("dvfsLevelName: unknown level");
}

const std::vector<DVFSProfile>& PowerManagementUnit::profiles() {
    static const std::vector<DVFSProfile> p = {
        { DVFSLevel::P0, 1000, 1000, 1, 1000 },   // 1.0 GHz @ 1.00 V, 1000 mW
        { DVFSLevel::P1,  750,  950, 2,  550 },   // 0.75 GHz @ 0.95 V, 550 mW
        { DVFSLevel::P2,  500,  850, 4,  250 },   // 0.50 GHz @ 0.85 V, 250 mW
        { DVFSLevel::P3,  250,  750, 8,   90 }    // 0.25 GHz @ 0.75 V, 90 mW
    };
    return p;
}

DVFSProfile PowerManagementUnit::profileFor(DVFSLevel level) {
    for (const auto& p : profiles())
        if (p.level == level) return p;
    throw std::runtime_error("profileFor: no entry for level");
}

// ---------------------------------------------------------------------
// ThermalSensor.
// ---------------------------------------------------------------------
ThermalSensor::ThermalSensor(uint32_t sample_lag_cycles,
                             uint32_t default_temp_raw)
    : lag_(sample_lag_cycles)
{
    if (lag_ == 0)
        throw std::invalid_argument("ThermalSensor: sample_lag_cycles must be > 0");
    latest_.temp_raw = default_temp_raw;
    latest_.valid    = false;
}

void ThermalSensor::sample(uint64_t now_ns, uint32_t temp_raw) {
    latest_.timestamp_ns = now_ns;
    latest_.temp_raw     = temp_raw;
    if (warm_count_ < lag_) ++warm_count_;
    latest_.valid = (warm_count_ >= lag_);
}

// ---------------------------------------------------------------------
// ActivityCounter.
// ---------------------------------------------------------------------
ActivityCounter::ActivityCounter(uint32_t window_cycles)
    : window_cycles_(window_cycles)
{
    if (window_cycles_ == 0)
        throw std::invalid_argument("ActivityCounter: window_cycles must be > 0");
    ring_.assign(window_cycles_, 0);
}

void ActivityCounter::observe(uint32_t toggles_this_cycle) {
    // Evict the oldest sample from the running total.
    total_toggles_ -= ring_[ring_idx_];
    ring_[ring_idx_] = toggles_this_cycle;
    total_toggles_ += toggles_this_cycle;

    ring_idx_ = (ring_idx_ + 1) % window_cycles_;
    if (cycle_count_ < window_cycles_) ++cycle_count_;
}

ActivitySnapshot ActivityCounter::snapshot() const {
    ActivitySnapshot s;
    s.window_cycles = cycle_count_;
    s.toggles       = total_toggles_;
    s.toggle_rate   = (cycle_count_ == 0)
                    ? 0.0
                    : static_cast<double>(total_toggles_)
                    / static_cast<double>(cycle_count_);
    return s;
}

void ActivityCounter::reset() {
    std::fill(ring_.begin(), ring_.end(), 0u);
    ring_idx_ = 0;
    total_toggles_ = 0;
    cycle_count_   = 0;
}

// ---------------------------------------------------------------------
// WorkloadEstimator.
// ---------------------------------------------------------------------
WorkloadEstimator::WorkloadEstimator(double alpha) : alpha_(alpha) {
    if (!(alpha_ > 0.0 && alpha_ <= 1.0))
        throw std::invalid_argument("WorkloadEstimator: alpha must be in (0, 1]");
}

WorkloadEstimate WorkloadEstimator::observe(double util_percent) {
    if (util_percent < 0.0)   util_percent = 0.0;
    if (util_percent > 100.0) util_percent = 100.0;

    est_.raw_last = util_percent;
    if (est_.samples == 0) {
        est_.predicted_utilization = util_percent;
    } else {
        est_.predicted_utilization =
            alpha_ * util_percent +
            (1.0 - alpha_) * est_.predicted_utilization;
    }
    ++est_.samples;
    return est_;
}

void WorkloadEstimator::reset() { est_ = WorkloadEstimate{}; }

// ---------------------------------------------------------------------
// PowerManagementUnit.
// ---------------------------------------------------------------------
PowerManagementUnit::PowerManagementUnit(const PowerConfig& cfg) : cfg_(cfg) {
    if (cfg_.temp_hard_limit <= cfg_.temp_soft_limit)
        throw std::invalid_argument(
            "PowerManagementUnit: temp_hard_limit must be > temp_soft_limit");
    if (cfg_.temp_soft_limit <= cfg_.temp_warn_limit)
        throw std::invalid_argument(
            "PowerManagementUnit: temp_soft_limit must be > temp_warn_limit");
    if (cfg_.workload_p0 <= cfg_.workload_p1 ||
        cfg_.workload_p1 <= cfg_.workload_p2)
        throw std::invalid_argument(
            "PowerManagementUnit: workload thresholds must be strictly descending");
    if (cfg_.hysteresis_samples == 0)
        throw std::invalid_argument(
            "PowerManagementUnit: hysteresis_samples must be > 0");
    if (cfg_.activity_window_cycles == 0)
        throw std::invalid_argument(
            "PowerManagementUnit: activity_window_cycles must be > 0");
}

DVFSLevel PowerManagementUnit::policyTarget(uint32_t temp_raw,
                                            double   util) const
{
    // 1. Hard thermal -> force P3.
    if (temp_raw >= cfg_.temp_hard_limit) return DVFSLevel::P3;

    // 2. Soft thermal -> cap at P2.  Still allow lower levels.
    DVFSLevel cap = DVFSLevel::P0;
    if (temp_raw >= cfg_.temp_soft_limit) cap = DVFSLevel::P2;

    // 3. Workload-based target.
    DVFSLevel target = DVFSLevel::P3;
    if      (util >= static_cast<double>(cfg_.workload_p0)) target = DVFSLevel::P0;
    else if (util >= static_cast<double>(cfg_.workload_p1)) target = DVFSLevel::P1;
    else if (util >= static_cast<double>(cfg_.workload_p2)) target = DVFSLevel::P2;

    // 4. Apply cap (larger enum == lower performance).
    if (static_cast<uint8_t>(target) < static_cast<uint8_t>(cap))
        target = cap;
    return target;
}

PmuDecision PowerManagementUnit::evaluate(ThermalSensor&           thermal,
                                          const ActivitySnapshot&  activity,
                                          const WorkloadEstimate&  workload)
{
    const uint32_t temp_raw = thermal.latest().temp_raw;

    PmuDecision d;
    d.cycle              = cycle_;
    d.temp_raw           = temp_raw;
    d.activity_rate      = activity.toggle_rate;
    d.workload_predicted = workload.predicted_utilization;

    // Compute policy target with no hysteresis.
    const DVFSLevel target = policyTarget(temp_raw, workload.predicted_utilization);
    d.target_level = target;

    d.thermal_hard_tripped = (temp_raw >= cfg_.temp_hard_limit);
    d.thermal_soft_capped  = (temp_raw >= cfg_.temp_soft_limit &&
                              temp_raw <  cfg_.temp_hard_limit);
    d.thermal_warn         = (temp_raw >= cfg_.temp_warn_limit);

    // Hysteresis: if the target differs from the current level, count
    // consecutive samples.  Commit only after `hysteresis_samples`.
    if (target == current_) {
        hysteresis_counter_ = 0;
        pending_            = current_;
    } else if (target == pending_) {
        if (hysteresis_counter_ < cfg_.hysteresis_samples)
            ++hysteresis_counter_;
        if (hysteresis_counter_ >= cfg_.hysteresis_samples) {
            current_            = target;
            hysteresis_counter_ = 0;
            pending_            = current_;
        }
    } else {
        // Target changed before the pending level could commit -> restart.
        pending_            = target;
        hysteresis_counter_ = 1;
    }

    d.hysteresis_held = (current_ != target);
    d.hysteresis_counter = hysteresis_counter_;
    d.level = current_;

    const DVFSProfile p = profileFor(current_);
    d.freq_mhz   = p.freq_mhz;
    d.voltage_mv = p.voltage_mv;
    d.clock_div  = p.clock_div;
    d.power_mw   = p.power_mw;

    ++cycle_;
    return d;
}

void PowerManagementUnit::reset() {
    current_            = DVFSLevel::P0;
    pending_            = DVFSLevel::P0;
    hysteresis_counter_ = 0;
    cycle_              = 0;
}

nlohmann::json PowerManagementUnit::toJson(const PmuDecision& d) const {
    nlohmann::json j;
    j["cycle"]                = d.cycle;
    j["level"]                = dvfsLevelName(d.level);
    j["target_level"]         = dvfsLevelName(d.target_level);
    j["freq_mhz"]             = d.freq_mhz;
    j["voltage_mv"]           = d.voltage_mv;
    j["clock_div"]            = d.clock_div;
    j["power_mw"]             = d.power_mw;
    j["temp_raw"]             = d.temp_raw;
    j["activity_rate"]        = d.activity_rate;
    j["workload_predicted"]   = d.workload_predicted;
    j["thermal_warn"]         = d.thermal_warn;
    j["thermal_soft_capped"]  = d.thermal_soft_capped;
    j["thermal_hard_tripped"] = d.thermal_hard_tripped;
    j["hysteresis_held"]      = d.hysteresis_held;
    j["hysteresis_counter"]   = d.hysteresis_counter;
    return j;
}

// ---------------------------------------------------------------------
// SystemVerilog emission.
//
// One module.  No unpacked-array parameters, no $clog2 in ranges,
// concrete bit widths everywhere.  Yosys 0.61 compatible.
// ---------------------------------------------------------------------
std::string emitPmuSV(const PowerConfig& cfg, const std::string& module_prefix)
{
    if (module_prefix.empty())
        throw std::invalid_argument("emitPmuSV: module_prefix must not be empty");

    const std::string p = module_prefix;
    std::ostringstream os;

    os << "// ---------------------------------------------------------------------\n";
    os << "// " << p << "_pmu\n";
    os << "//   Reads:   temp_raw       (16-bit, 0.1C units, 850 == 85.0C)\n";
    os << "//            activity_raw   (16-bit, toggles per window, clamped)\n";
    os << "//            workload_raw   (16-bit, predicted utilisation %)\n";
    os << "//   Drives:  dvfs_level     (2-bit, 0=P0 .. 3=P3)\n";
    os << "//            clock_div      (4-bit, 1 / 2 / 4 / 8)\n";
    os << "//            thermal_warn / thermal_soft_capped / thermal_hard_tripped\n";
    os << "// ---------------------------------------------------------------------\n";
    os << "module " << p << "_pmu (\n";
    os << "  input  logic        clk,\n";
    os << "  input  logic        rst_n,\n";
    os << "  input  logic [15:0] temp_raw,\n";
    os << "  input  logic [15:0] activity_raw,\n";
    os << "  input  logic [15:0] workload_raw,\n";
    os << "  output logic [1:0]  dvfs_level,\n";
    os << "  output logic [3:0]  clock_div,\n";
    os << "  output logic        thermal_warn,\n";
    os << "  output logic        thermal_soft_capped,\n";
    os << "  output logic        thermal_hard_tripped\n";
    os << ");\n\n";

    os << "  // Compile-time policy constants (from PowerConfig).\n";
    os << "  localparam logic [15:0] TEMP_HARD    = 16'd"
       << cfg.temp_hard_limit << ";\n";
    os << "  localparam logic [15:0] TEMP_SOFT    = 16'd"
       << cfg.temp_soft_limit << ";\n";
    os << "  localparam logic [15:0] TEMP_WARN    = 16'd"
       << cfg.temp_warn_limit << ";\n";
    os << "  localparam logic [15:0] WORKLOAD_P0  = 16'd"
       << cfg.workload_p0 << ";\n";
    os << "  localparam logic [15:0] WORKLOAD_P1  = 16'd"
       << cfg.workload_p1 << ";\n";
    os << "  localparam logic [15:0] WORKLOAD_P2  = 16'd"
       << cfg.workload_p2 << ";\n";
    os << "  localparam logic [4:0]  HYST_SAMPLES = 5'd"
       << cfg.hysteresis_samples << ";\n\n";

    os << "  logic [1:0]  current_level, target_level, pending_level;\n";
    os << "  logic [4:0]  hyst_counter;\n\n";

    os << "  // Thermal flags (combinational).\n";
    os << "  assign thermal_hard_tripped = (temp_raw >= TEMP_HARD);\n";
    os << "  assign thermal_soft_capped  = (temp_raw >= TEMP_SOFT) &&\n";
    os << "                                (temp_raw <  TEMP_HARD);\n";
    os << "  assign thermal_warn         = (temp_raw >= TEMP_WARN);\n\n";

    os << "  // Workload -> uncapped target (ignores temperature).\n";
    os << "  logic [1:0] workload_target;\n";
    os << "  always_comb begin\n";
    os << "    if      (workload_raw >= WORKLOAD_P0) workload_target = 2'd0;\n";
    os << "    else if (workload_raw >= WORKLOAD_P1) workload_target = 2'd1;\n";
    os << "    else if (workload_raw >= WORKLOAD_P2) workload_target = 2'd2;\n";
    os << "    else                                  workload_target = 2'd3;\n";
    os << "  end\n\n";

    os << "  // Cap by thermal state.\n";
    os << "  always_comb begin\n";
    os << "    if (thermal_hard_tripped) begin\n";
    os << "      target_level = 2'd3;   // force P3\n";
    os << "    end else if (thermal_soft_capped) begin\n";
    os << "      target_level = (workload_target < 2'd2) ? 2'd2 : workload_target;\n";
    os << "    end else begin\n";
    os << "      target_level = workload_target;\n";
    os << "    end\n";
    os << "  end\n\n";

    os << "  // Hysteresis: only commit a level change after the target has\n";
    os << "  // been stable for HYST_SAMPLES consecutive cycles.\n";
    os << "  always_ff @(posedge clk or negedge rst_n) begin\n";
    os << "    if (!rst_n) begin\n";
    os << "      current_level <= 2'd0;\n";
    os << "      pending_level <= 2'd0;\n";
    os << "      hyst_counter  <= 5'd0;\n";
    os << "    end else if (target_level == current_level) begin\n";
    os << "      hyst_counter  <= 5'd0;\n";
    os << "      pending_level <= current_level;\n";
    os << "    end else if (target_level == pending_level) begin\n";
    os << "      if (hyst_counter < HYST_SAMPLES) hyst_counter <= hyst_counter + 5'd1;\n";
    os << "      if (hyst_counter + 5'd1 >= HYST_SAMPLES) begin\n";
    os << "        current_level <= target_level;\n";
    os << "        hyst_counter  <= 5'd0;\n";
    os << "        pending_level <= target_level;\n";
    os << "      end\n";
    os << "    end else begin\n";
    os << "      pending_level <= target_level;\n";
    os << "      hyst_counter  <= 5'd1;\n";
    os << "    end\n";
    os << "  end\n\n";

    os << "  assign dvfs_level = current_level;\n\n";

    os << "  // Level -> clock divider lookup.\n";
    os << "  always_comb begin\n";
    os << "    case (current_level)\n";
    os << "      2'd0:    clock_div = 4'd1;\n";
    os << "      2'd1:    clock_div = 4'd2;\n";
    os << "      2'd2:    clock_div = 4'd4;\n";
    os << "      default: clock_div = 4'd8;\n";
    os << "    endcase\n";
    os << "  end\n";
    os << "endmodule\n\n";

    return os.str();
}

} // namespace chronosynth::power
