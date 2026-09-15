#ifndef CHRONOSYNTH_VERIFICATION_FORMAL_VERIFICATION_H
#define CHRONOSYNTH_VERIFICATION_FORMAL_VERIFICATION_H

#include "chronosynth/control/hazard_detector.h"
#include "chronosynth/scheduling/scheduler.h"

#include <cstdint>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace chronosynth::verification {

// ---------------------------------------------------------------------
// Task 34 – Formal verification.
//
// Yosys is REQUIRED.  Constructing a FormalVerifier throws std::runtime_error
// if the configured Yosys binary is not available and require_yosys == true.
// The test target also bakes YOSYS_BINARY_PATH in at configure time and
// fails cmake if Yosys is not found.
//
// Layers:
//   * Property checkers (pure C++):
//       max_latency, deadlock_freedom, hazard_freedom,
//       forwarding_correctness, in_order_completion
//   * Yosys equivalence: equiv_make + equiv_simple + equiv_status -assert
// ---------------------------------------------------------------------

enum class PropertyStatus : uint8_t {
    PASS,
    FAIL,
    SKIPPED,   // reserved; Yosys is mandatory so only reachable for property
               // checkers when a prerequisite report is not supplied
    UNKNOWN
};

const char* propertyStatusName(PropertyStatus s);

struct PropertyResult {
    std::string    name;
    PropertyStatus status = PropertyStatus::UNKNOWN;
    std::string    diagnostic;
};

struct FormalConfig {
    uint64_t    clock_period_ns  = 100;
    uint64_t    max_latency_ns   = 1000;

    // Yosys is required by default.  If you want to disable it for a
    // specific test (e.g. to prove the runtime guard fires), set
    // require_yosys = false and provide a bogus yosys_binary.
    std::string yosys_binary     = "yosys";
    bool        require_yosys    = true;

    std::string work_dir         = "/tmp";
};

struct EquivResult {
    PropertyStatus status = PropertyStatus::UNKNOWN;
    std::string    stdout_text;
    std::string    stderr_text;
    std::string    diagnostic;
    int            exit_code = -1;
};

struct FormalReport {
    std::vector<PropertyResult> properties;
    EquivResult                 equiv;

    uint32_t passed  = 0;
    uint32_t failed  = 0;
    uint32_t skipped = 0;
    std::string diagnostic;

    bool allPass() const { return failed == 0 && equiv.status == PropertyStatus::PASS; }
    const PropertyResult* find(const std::string& name) const;
};

class FormalVerifier {
public:
    // Throws std::runtime_error if require_yosys && !isYosysAvailable.
    explicit FormalVerifier(FormalConfig cfg = {});

    // Pure-C++ property checks.
    FormalReport checkProperties(
        const std::vector<scheduling::Operation>& ops,
        const scheduling::Schedule& sched,
        const control::HazardReport* hazards = nullptr) const;

    // Yosys presence probe.
    static bool isYosysAvailable(const std::string& binary);

    // Yosys version string; throws std::runtime_error if unavailable.
    static std::string yosysVersion(const std::string& binary);

    // Standard equivalence flow.  Returns PASS/FAIL; throws on Yosys error.
    EquivResult runEquivSimple(const std::string& dut_sv_path,
                               const std::string& golden_sv_path,
                               const std::string& top_dut,
                               const std::string& top_golden) const;

    nlohmann::json toJson(const FormalReport& r) const;

    const FormalConfig& config() const { return cfg_; }

private:
    FormalConfig cfg_;
};

} // namespace chronosynth::verification

#endif
