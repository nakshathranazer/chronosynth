#ifndef CHRONOSYNTH_TOOLCHAIN_FPGA_TOOLCHAIN_H
#define CHRONOSYNTH_TOOLCHAIN_FPGA_TOOLCHAIN_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace chronosynth::toolchain {

// ---------------------------------------------------------------------
// Task 40 – automated FPGA toolchain integration.
//
// Drives the standard open-source iCE40 flow:
//
//   Yosys:     synth_ice40 -top <top> -json design.json
//   nextpnr:   nextpnr-ice40 --<device> --package <pkg>
//                            --json design.json --asc design.asc
//                            --timing-driven --seed <seed>
//   icetime:   icetime -t -m -d <device> -p <pkg> design.asc
//
// Yosys is REQUIRED (the build already requires it).  nextpnr and
// icetime are OPTIONAL: their absence produces a status of MISSING on
// the corresponding ToolRun and a note in `diagnostics`, but does not
// make `ok == false`.  A tool that RAN and exited non-zero does make
// `ok == false`.
//
// The `fully_verified` flag is true only when all three tools ran and
// succeeded.  Only then is `max_freq_mhz` a real measurement rather
// than a default-initialised 0.0.
// ---------------------------------------------------------------------

enum class ToolStatus : uint8_t {
    OK,        // ran and exited 0
    MISSING,   // binary not on PATH
    FAILED,    // ran and exited non-zero
    SKIPPED    // deliberately not run (prerequisite failed)
};

const char* toolStatusName(ToolStatus s);

struct ToolchainConfig {
    // Binaries.
    std::string yosys_binary   = "yosys";
    std::string nextpnr_binary = "nextpnr-ice40";
    std::string icetime_binary = "icetime";

    // Required inputs.
    std::string source_sv_path;      // SystemVerilog file to synthesize
    std::string top_module;          // top-level module name

    // iCE40 device selection.  Defaults match the UP5K / SG48 flow
    // used by the rest of the project's Yosys regression tests.
    std::string device  = "up5k";
    std::string package = "sg48";

    // nextpnr knobs.  seed=42 makes P&R reproducible; --timing-driven
    // makes nextpnr optimise the critical path rather than area.
    bool     timing_driven = true;
    uint32_t seed          = 42;

    // Optional PCF with pin constraints.  When empty, the generated
    // nextpnr command passes --pcf-allow-unconstrained so a design
    // with unassigned IOs still routes (required for the smoke test).
    std::string pcf_path;

    // Where intermediate files (design.json, design.asc) and tool
    // logs are written.  Created if missing.
    std::string work_dir = "/tmp/chronosynth_toolchain";

    // Thresholds.  If set, the report's `ok` reflects them.
    std::optional<double>   min_freq_mhz;
    std::optional<uint32_t> max_lut_count;
};

struct ToolRun {
    std::string tool;         // "yosys" / "nextpnr-ice40" / "icetime"
    ToolStatus  status = ToolStatus::SKIPPED;
    int         exit_code = -1;
    std::string command;      // exact shell command invoked
    std::string log_path;     // stdout+stderr capture
    std::string diagnostic;   // human-readable reason for status
};

struct SynthesisMetrics {
    // From Yosys's `stat` after synth_ice40.
    uint32_t yosys_lut_count  = 0;   // SB_LUT4 cells
    uint32_t yosys_ff_count   = 0;   // all SB_DFF* variants, summed
    uint32_t yosys_bram_count = 0;   // SB_RAM40_4K cells
    uint32_t yosys_io_count   = 0;   // SB_IO cells

    // From nextpnr's "Device utilisation" block, if nextpnr ran.
    uint32_t pnr_lut_count  = 0;     // ICESTORM_LC
    uint32_t pnr_bram_count = 0;     // ICESTORM_RAM
    uint32_t pnr_io_count   = 0;     // SB_IO

    // From icetime, if it ran.
    double   max_freq_mhz     = 0.0;
    double   critical_path_ns = 0.0;
};

struct ToolchainReport {
    ToolchainConfig      config;
    std::vector<ToolRun> runs;
    SynthesisMetrics     metrics;

    // ok: no tool that ran exited non-zero, AND all configured
    // thresholds were met.  Missing optional tools do not clear this.
    bool ok = false;

    // fully_verified: Yosys + nextpnr + icetime all ran and exited 0.
    // Only then is max_freq_mhz a real measurement.
    bool fully_verified = false;

    std::vector<std::string> diagnostics;
};

class FPGAToolchain {
public:
    explicit FPGAToolchain(ToolchainConfig cfg);

    // `command -v` probe.
    static bool isToolAvailable(const std::string& binary);

    // True iff the binary can actually be exec'd, not just found
    // on PATH.  A binary whose shared libraries or interpreter
    // are missing causes the shell to return exit status 127;
    // that binary is unusable in this environment and is
    // reported as MISSING, not FAILED: the design was never even
    // attempted.  If non-null, `diagnostic` is set to the first
    // line of the loader's error message when this returns false.
    static bool toolLoads(const std::string& binary,
                          std::string* diagnostic = nullptr);

    // `<binary> --version`, first line, trimmed.  Empty on error.
    static std::string toolVersion(const std::string& binary);

    // Run the flow.  Never throws.  All failures are reported through
    // the returned ToolchainReport.
    ToolchainReport run() const;

    // ---- Script generation (pure, exposed for tests) ----
    static std::string generateYosysScript(const ToolchainConfig& cfg);
    static std::string generateNextpnrCommand(const ToolchainConfig& cfg);
    static std::string generateIcetimeCommand(const ToolchainConfig& cfg);

    // ---- Log parsers (pure, exposed for tests) ----
    // Each accepts a full stdout+stderr blob and returns zero / empty
    // on unparseable input rather than throwing, so tests can feed
    // synthetic fixtures directly.
    static SynthesisMetrics parseYosysStat(const std::string& log);
    // Structured fallback: read the design.json that Yosys writes
    // via `synth_ice40 -json`.  This is a real file format, not
    // human-readable text, so it cannot drift between Yosys
    // versions the way the `stat` block can.
    static SynthesisMetrics parseYosysJson(const std::string& json_path);
    static SynthesisMetrics parseNextpnrUtilisation(const std::string& log);
    static double           parseIcetimeMaxFreqMHz(const std::string& log);
    static double           parseIcetimeCriticalPathNs(const std::string& log);

    // ---- Threshold check (pure, exposed for tests) ----
    // Returns true iff all configured thresholds are met.  Appends
    // one human-readable note per threshold to `diags` regardless of
    // pass/fail, so the caller can see what was checked.
    static bool checkThresholds(const ToolchainConfig& cfg,
                                const SynthesisMetrics& m,
                                std::vector<std::string>& diags);

    nlohmann::json toJson(const ToolchainReport& r) const;

    const ToolchainConfig& config() const { return cfg_; }

private:
    ToolchainConfig cfg_;
};

} // namespace chronosynth::toolchain

#endif
