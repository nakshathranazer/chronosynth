#include "chronosynth/toolchain/fpga_toolchain.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <sstream>
#include <stdexcept>

namespace chronosynth::toolchain {

// ---------------------------------------------------------------------
// Names
// ---------------------------------------------------------------------
const char* toolStatusName(ToolStatus s) {
    switch (s) {
        case ToolStatus::OK:      return "OK";
        case ToolStatus::MISSING: return "MISSING";
        case ToolStatus::FAILED:  return "FAILED";
        case ToolStatus::SKIPPED: return "SKIPPED";
    }
    throw std::runtime_error("toolStatusName: unhandled enum");
}

// ---------------------------------------------------------------------
// Local helpers
// ---------------------------------------------------------------------
namespace {

std::string slurp(const std::string& path) {
    std::ifstream f(path);
    if (!f.is_open()) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// Run `cmd`, redirect stdout+stderr to `log_path`, return exit status.
int runToLog(const std::string& cmd, const std::string& log_path) {
    const std::string full = cmd + " > " + log_path + " 2>&1";
    return std::system(full.c_str());
}

// First capture group of `pattern` in `s`, or nullopt.
std::optional<std::string> regexFirst(const std::string& s,
                                       const std::string& pattern)
{
    try {
        std::regex re(pattern);
        std::smatch m;
        if (std::regex_search(s, m, re) && m.size() > 1)
            return m[1].str();
    } catch (const std::regex_error&) {
        // Malformed pattern is a programmer error, but returning
        // nullopt keeps the parsers non-throwing for test fixtures.
    }
    return std::nullopt;
}

} // namespace

// ---------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------
FPGAToolchain::FPGAToolchain(ToolchainConfig cfg) : cfg_(std::move(cfg)) {
    if (cfg_.source_sv_path.empty())
        throw std::invalid_argument(
            "FPGAToolchain: source_sv_path must not be empty");
    if (cfg_.top_module.empty())
        throw std::invalid_argument(
            "FPGAToolchain: top_module must not be empty");
    if (cfg_.yosys_binary.empty())
        throw std::invalid_argument(
            "FPGAToolchain: yosys_binary must not be empty");
    if (cfg_.device.empty())
        throw std::invalid_argument(
            "FPGAToolchain: device must not be empty");
    if (cfg_.package.empty())
        throw std::invalid_argument(
            "FPGAToolchain: package must not be empty");
    if (cfg_.work_dir.empty())
        throw std::invalid_argument(
            "FPGAToolchain: work_dir must not be empty");
}

// ---------------------------------------------------------------------
// Tool detection
// ---------------------------------------------------------------------
bool FPGAToolchain::isToolAvailable(const std::string& binary) {
    if (binary.empty()) return false;
    const std::string cmd = "command -v " + binary + " > /dev/null 2>&1";
    return std::system(cmd.c_str()) == 0;
}

bool FPGAToolchain::toolLoads(const std::string& binary,
                              std::string* diagnostic) {
    if (binary.empty()) {
        if (diagnostic) *diagnostic = "empty binary name";
        return false;
    }
    if (!isToolAvailable(binary)) {
        if (diagnostic) *diagnostic = "not on PATH";
        return false;
    }
    // Probe with --version.  The shell returns exit status 127
    // when it cannot exec the binary at all (missing shared
    // library, bad interpreter), which is an environment problem,
    // not a design failure.  Anything else — including a non-zero
    // exit for "unknown flag" — means the binary loaded and ran.
    const std::string tmp = "/tmp/chronosynth_probe_" +
        std::to_string(static_cast<long>(std::rand())) + ".txt";
    const std::string cmd = binary + " --version > " + tmp + " 2>&1";
    const int rc = std::system(cmd.c_str());
    const int status = (rc >> 8) & 0xFF;
    const bool loads = (status != 127);
    if (!loads && diagnostic) {
        std::ifstream f(tmp);
        std::string line;
        if (std::getline(f, line)) *diagnostic = line;
        else *diagnostic = "shell returned exit 127 (cannot exec)";
    }
    std::remove(tmp.c_str());
    return loads;
}

std::string FPGAToolchain::toolVersion(const std::string& binary) {
    if (!isToolAvailable(binary)) return {};
    const std::string tmp = "/tmp/chronosynth_toolver_" +
                            std::to_string(static_cast<long>(std::rand())) +
                            ".txt";
    const std::string cmd = binary + " --version > " + tmp + " 2>&1";
    (void)std::system(cmd.c_str());
    std::string v = slurp(tmp);
    std::remove(tmp.c_str());
    while (!v.empty() && (v.back() == '\n' || v.back() == '\r'))
        v.pop_back();
    // Yosys prints several lines; keep the first.
    const auto nl = v.find('\n');
    if (nl != std::string::npos) v.resize(nl);
    return v;
}

// ---------------------------------------------------------------------
// Script generation
// ---------------------------------------------------------------------
std::string FPGAToolchain::generateYosysScript(const ToolchainConfig& cfg) {
    std::ostringstream os;
    os << "# chronosynth Task 40 – iCE40 synthesis\n";
    os << "read_verilog -sv " << cfg.source_sv_path << "\n";
    os << "hierarchy -top " << cfg.top_module << "\n";
    os << "synth_ice40 -top " << cfg.top_module
       << " -json " << cfg.work_dir << "/design.json\n";
    os << "stat\n";
    return os.str();
}

std::string FPGAToolchain::generateNextpnrCommand(const ToolchainConfig& cfg) {
    std::ostringstream os;
    os << cfg.nextpnr_binary
       << " --" << cfg.device
       << " --package " << cfg.package
       << " --json " << cfg.work_dir << "/design.json"
       << " --asc "  << cfg.work_dir << "/design.asc";
    if (!cfg.pcf_path.empty())
        os << " --pcf " << cfg.pcf_path;
    else
        os << " --pcf-allow-unconstrained";
    // nextpnr 0.7+ removed the --timing-driven flag.  Timing-driven
    // placement is now the default; the only way to disable it is
    // --no-tmdriv.  So the boolean is inverted in the emitted command.
    // (Verified against nextpnr-0.9-59-g8c627817.)
    if (!cfg.timing_driven)
        os << " --no-tmdriv";
    os << " --seed " << cfg.seed;
    return os.str();
}

std::string FPGAToolchain::generateIcetimeCommand(const ToolchainConfig& cfg) {
    std::ostringstream os;
    os << cfg.icetime_binary
       << " -t -m"
       << " -d " << cfg.device
       << " " << cfg.work_dir << "/design.asc";
    // NOTE: icetime's `-p` flag means "--pcf <file>", NOT "--package".
    // Passing `-p sg48` makes icetime try to open a PCF file named "sg48"
    // and fail with exit 1.  The package is already baked into design.asc
    // by nextpnr's --package arg, so icetime needs only -d <device>.
    return os.str();
}

// ---------------------------------------------------------------------
// Parsers
// ---------------------------------------------------------------------

// Yosys `stat` block, e.g.:
//      SB_LUT4       78
//      SB_DFFESR      1
//      SB_RAM40_4K    0
//      SB_IO          4
SynthesisMetrics FPGAToolchain::parseYosysStat(const std::string& log) {
    SynthesisMetrics m;
    // std::regex has no `multiline` flag in C++17 (that flag is a
    // PCRE/.NET extension), and default ECMAScript `^`/`$` anchors
    // match the whole input rather than each line.  Parse the log
    // line-by-line instead: for each line, look for "SB_<NAME> <N>"
    // after optional leading whitespace.
    std::istringstream is(log);
    std::string line;
    while (std::getline(is, line)) {
        std::size_t i = 0;
        while (i < line.size() && (line[i] == ' ' || line[i] == '	')) ++i;
        if (i + 3 > line.size()) continue;
        if (line.compare(i, 3, "SB_") != 0) continue;

        // Read the cell name: SB_ followed by [A-Za-z0-9_].
        std::size_t j = i + 3;
        while (j < line.size() &&
               (std::isalnum(static_cast<unsigned char>(line[j])) ||
                line[j] == '_')) {
            ++j;
        }
        const std::string cell = line.substr(i, j - i);

        // Skip whitespace between the cell name and the count.
        while (j < line.size() && (line[j] == ' ' || line[j] == '	')) ++j;
        if (j >= line.size()) continue;

        // Read the count.
        std::size_t k = j;
        while (k < line.size() &&
               std::isdigit(static_cast<unsigned char>(line[k]))) {
            ++k;
        }
        if (k == j) continue;

        uint32_t n = 0;
        try { n = static_cast<uint32_t>(std::stoul(line.substr(j, k - j))); }
        catch (...) { continue; }

        if      (cell == "SB_LUT4")            m.yosys_lut_count  += n;
        else if (cell.rfind("SB_DFF", 0) == 0) m.yosys_ff_count   += n;
        else if (cell == "SB_RAM40_4K")        m.yosys_bram_count += n;
        else if (cell == "SB_IO")              m.yosys_io_count   += n;
    }
    return m;
}

// nextpnr-ice40 "Device utilisation" block, e.g.:
//   Info:            ICESTORM_LC:   124/ 5280    2%
//   Info:           ICESTORM_RAM:     0/   30    0%
//   Info:                  SB_IO:     6/   96    6%
SynthesisMetrics FPGAToolchain::parseYosysJson(const std::string& json_path) {
    SynthesisMetrics m;
    std::ifstream f(json_path);
    if (!f.is_open()) return m;
    try {
        nlohmann::json j;
        f >> j;
        if (!j.contains("modules") || !j["modules"].is_object()) return m;
        for (auto& mod_kv : j["modules"].items()) {
            const auto& mod = mod_kv.value();
            if (!mod.contains("cells") || !mod["cells"].is_object()) continue;
            for (auto& cell_kv : mod["cells"].items()) {
                const auto& cell = cell_kv.value();
                if (!cell.contains("type")) continue;
                const std::string type = cell["type"].get<std::string>();
                if      (type == "SB_LUT4")                m.yosys_lut_count++;
                else if (type.rfind("SB_DFF", 0) == 0)     m.yosys_ff_count++;
                else if (type == "SB_RAM40_4K")            m.yosys_bram_count++;
                else if (type == "SB_IO")                  m.yosys_io_count++;
            }
        }
    } catch (const std::exception&) {
        // Leave zeros on any parse error.
    }
    return m;
}

SynthesisMetrics FPGAToolchain::parseNextpnrUtilisation(const std::string& log) {
    SynthesisMetrics m;
    auto grab = [&](const std::string& name) -> uint32_t {
        auto v = regexFirst(log, name + R"(:\s*(\d+)\s*/\s*\d+)");
        if (!v) return 0;
        try { return static_cast<uint32_t>(std::stoul(*v)); }
        catch (...) { return 0; }
    };
    m.pnr_lut_count  = grab("ICESTORM_LC");
    m.pnr_bram_count = grab("ICESTORM_RAM");
    m.pnr_io_count   = grab("SB_IO");
    return m;
}

// icetime prints, among other lines:
//   Total delay: 33.51 ns.
//   Max frequency: 29.84 MHz
double FPGAToolchain::parseIcetimeMaxFreqMHz(const std::string& log) {
    // Two output formats in the wild:
    //   Old: "Max frequency: 29.84 MHz"
    //   New: "Total path delay: 11.27 ns (88.76 MHz)"   (icetime 0.9-era)
    // Try both; the new one embeds the frequency in parentheses.
    if (auto v = regexFirst(log, R"(Max frequency:\s+([\d.]+)\s*MHz)"))
        try { return std::stod(*v); } catch (...) {}
    if (auto v = regexFirst(log, R"(\(([\d.]+)\s*MHz\))"))
        try { return std::stod(*v); } catch (...) {}
    return 0.0;
}

double FPGAToolchain::parseIcetimeCriticalPathNs(const std::string& log) {
    //   Old: "Total delay: 33.51 ns."
    //   New: "Total path delay: 11.27 ns (88.76 MHz)"   (icetime 0.9-era)
    if (auto v = regexFirst(log, R"(Total delay:\s+([\d.]+)\s*ns)"))
        try { return std::stod(*v); } catch (...) {}
    if (auto v = regexFirst(log, R"(Total path delay:\s+([\d.]+)\s*ns)"))
        try { return std::stod(*v); } catch (...) {}
    return 0.0;
}

// ---------------------------------------------------------------------
// Thresholds
// ---------------------------------------------------------------------
bool FPGAToolchain::checkThresholds(const ToolchainConfig& cfg,
                                    const SynthesisMetrics& m,
                                    std::vector<std::string>& diags)
{
    bool ok = true;

    if (cfg.max_lut_count.has_value()) {
        const uint32_t limit = cfg.max_lut_count.value();
        // Prefer nextpnr's count (post-P&R, includes packing effects);
        // fall back to Yosys's count.
        const uint32_t actual = (m.pnr_lut_count > 0) ? m.pnr_lut_count
                                                      : m.yosys_lut_count;
        if (actual == 0) {
            diags.push_back(
                "LUT budget: no LUT count available from Yosys or nextpnr");
            ok = false;
        } else if (actual > limit) {
            diags.push_back(
                "LUT budget exceeded: " + std::to_string(actual) +
                " > " + std::to_string(limit));
            ok = false;
        } else {
            diags.push_back(
                "LUT budget OK: " + std::to_string(actual) +
                " <= " + std::to_string(limit));
        }
    }

    if (cfg.min_freq_mhz.has_value()) {
        const double limit = cfg.min_freq_mhz.value();
        if (m.max_freq_mhz <= 0.0) {
            diags.push_back(
                "Frequency target: icetime produced no max frequency");
            ok = false;
        } else if (m.max_freq_mhz < limit) {
            diags.push_back(
                "Frequency below target: " +
                std::to_string(m.max_freq_mhz) + " MHz < " +
                std::to_string(limit) + " MHz");
            ok = false;
        } else {
            diags.push_back(
                "Frequency OK: " + std::to_string(m.max_freq_mhz) +
                " MHz >= " + std::to_string(limit) + " MHz");
        }
    }

    return ok;
}

// ---------------------------------------------------------------------
// run()
// ---------------------------------------------------------------------
ToolchainReport FPGAToolchain::run() const {
    ToolchainReport rep;
    rep.config = cfg_;

    // ---- workspace ----
    const std::string mkdir_cmd = "mkdir -p " + cfg_.work_dir;
    if (std::system(mkdir_cmd.c_str()) != 0) {
        rep.diagnostics.push_back(
            "could not create work_dir: " + cfg_.work_dir);
        return rep;   // ok stays false
    }

    // ---- 1. Yosys (required) ----
    {
        ToolRun r;
        r.tool = cfg_.yosys_binary;

        if (!isToolAvailable(cfg_.yosys_binary)) {
            r.status = ToolStatus::MISSING;
            r.diagnostic = "yosys not found on PATH";
        } else {
            const std::string ys_path = cfg_.work_dir + "/synth.ys";
            { std::ofstream f(ys_path); f << generateYosysScript(cfg_); }
            r.command  = cfg_.yosys_binary + " -s " + ys_path;
            r.log_path = cfg_.work_dir + "/yosys.log";
            r.exit_code = runToLog(r.command, r.log_path);
            if (r.exit_code == 0) {
                r.status = ToolStatus::OK;
                // Primary: read the structured design.json Yosys
                // wrote via `synth_ice40 -json`.  This is a real
                // format contract and does not drift between
                // Yosys versions.  Fallback: scrape the log.
                SynthesisMetrics parsed =
                    parseYosysJson(cfg_.work_dir + "/design.json");
                if (parsed.yosys_lut_count == 0 &&
                    parsed.yosys_ff_count  == 0 &&
                    parsed.yosys_io_count  == 0) {
                    parsed = parseYosysStat(slurp(r.log_path));
                }
                rep.metrics.yosys_lut_count  = parsed.yosys_lut_count;
                rep.metrics.yosys_ff_count   = parsed.yosys_ff_count;
                rep.metrics.yosys_bram_count = parsed.yosys_bram_count;
                rep.metrics.yosys_io_count   = parsed.yosys_io_count;
            } else {
                r.status = ToolStatus::FAILED;
                r.diagnostic =
                    "yosys exited " + std::to_string(r.exit_code);
            }
        }
        rep.runs.push_back(std::move(r));
    }

    // Yosys is required; if it did not succeed, stop and report.
    if (rep.runs[0].status != ToolStatus::OK) {
        rep.diagnostics.push_back(
            "Yosys did not succeed; nextpnr and icetime not attempted.");
        rep.ok = false;
        rep.fully_verified = false;
        return rep;
    }

    // ---- 2. nextpnr (optional) ----
    {
        ToolRun r;
        r.tool = cfg_.nextpnr_binary;

        if (!isToolAvailable(cfg_.nextpnr_binary)) {
            r.status = ToolStatus::MISSING;
            r.diagnostic =
                "nextpnr-ice40 not on PATH; place & route not attempted";
        } else if (std::string probe_note;
                   !toolLoads(cfg_.nextpnr_binary, &probe_note)) {
            r.status = ToolStatus::MISSING;
            r.diagnostic = "nextpnr-ice40 not usable (" + probe_note +
                           "); place & route not attempted";
        } else {
            r.command  = generateNextpnrCommand(cfg_);
            r.log_path = cfg_.work_dir + "/nextpnr.log";
            r.exit_code = runToLog(r.command, r.log_path);
            if (r.exit_code == 0) {
                r.status = ToolStatus::OK;
                const std::string log = slurp(r.log_path);
                const auto parsed = parseNextpnrUtilisation(log);
                rep.metrics.pnr_lut_count  = parsed.pnr_lut_count;
                rep.metrics.pnr_bram_count = parsed.pnr_bram_count;
                rep.metrics.pnr_io_count   = parsed.pnr_io_count;
            } else {
                r.status = ToolStatus::FAILED;
                r.diagnostic =
                    "nextpnr exited " + std::to_string(r.exit_code);
            }
        }
        rep.runs.push_back(std::move(r));
    }

    const bool nextpnr_ok = (rep.runs[1].status == ToolStatus::OK);

    // ---- 3. icetime (optional; needs nextpnr's .asc) ----
    {
        ToolRun r;
        r.tool = cfg_.icetime_binary;

        if (!nextpnr_ok) {
            r.status = ToolStatus::SKIPPED;
            r.diagnostic =
                "nextpnr did not produce design.asc; icetime not attempted";
        } else if (std::string probe_note;
                   !toolLoads(cfg_.icetime_binary, &probe_note)) {
            r.status = ToolStatus::MISSING;
            r.diagnostic = "icetime not usable (" + probe_note +
                           "); max frequency not measured";
        } else {
            r.command  = generateIcetimeCommand(cfg_);
            r.log_path = cfg_.work_dir + "/icetime.log";
            r.exit_code = runToLog(r.command, r.log_path);
            if (r.exit_code == 0) {
                r.status = ToolStatus::OK;
                const std::string log = slurp(r.log_path);
                rep.metrics.max_freq_mhz     = parseIcetimeMaxFreqMHz(log);
                rep.metrics.critical_path_ns = parseIcetimeCriticalPathNs(log);
            } else {
                r.status = ToolStatus::FAILED;
                r.diagnostic =
                    "icetime exited " + std::to_string(r.exit_code);
            }
        }
        rep.runs.push_back(std::move(r));
    }

    // ---- aggregate ----
    bool any_failed = false;
    bool all_ok     = true;
    for (const auto& r : rep.runs) {
        if (r.status == ToolStatus::FAILED) any_failed = true;
        if (r.status != ToolStatus::OK)     all_ok     = false;
    }
    rep.ok             = !any_failed;
    rep.fully_verified = all_ok;

    // ---- thresholds ----
    if (!checkThresholds(cfg_, rep.metrics, rep.diagnostics))
        rep.ok = false;

    // ---- summary diagnostic ----
    if (rep.fully_verified) {
        rep.diagnostics.push_back(
            "toolchain complete: Yosys + nextpnr + icetime all ran");
    } else if (rep.ok) {
        rep.diagnostics.push_back(
            "toolchain partial: at least one optional tool missing; "
            "see the runs[] entries for which step was skipped");
    }

    return rep;
}

// ---------------------------------------------------------------------
// JSON
// ---------------------------------------------------------------------
nlohmann::json FPGAToolchain::toJson(const ToolchainReport& r) const {
    auto statusName = [](ToolStatus s) { return toolStatusName(s); };

    nlohmann::json j;
    j["ok"]             = r.ok;
    j["fully_verified"] = r.fully_verified;

    j["config"] = {
        {"yosys_binary",   r.config.yosys_binary},
        {"nextpnr_binary", r.config.nextpnr_binary},
        {"icetime_binary", r.config.icetime_binary},
        {"source_sv_path", r.config.source_sv_path},
        {"top_module",     r.config.top_module},
        {"device",         r.config.device},
        {"package",        r.config.package},
        {"timing_driven",  r.config.timing_driven},
        {"seed",           r.config.seed},
        {"work_dir",       r.config.work_dir}
    };
    if (r.config.min_freq_mhz.has_value())
        j["config"]["min_freq_mhz"] = r.config.min_freq_mhz.value();
    if (r.config.max_lut_count.has_value())
        j["config"]["max_lut_count"] = r.config.max_lut_count.value();

    j["runs"] = nlohmann::json::array();
    for (const auto& run : r.runs) {
        j["runs"].push_back({
            {"tool",       run.tool},
            {"status",     statusName(run.status)},
            {"exit_code",  run.exit_code},
            {"command",    run.command},
            {"log_path",   run.log_path},
            {"diagnostic", run.diagnostic}
        });
    }

    j["metrics"] = {
        {"yosys_lut_count",  r.metrics.yosys_lut_count},
        {"yosys_ff_count",   r.metrics.yosys_ff_count},
        {"yosys_bram_count", r.metrics.yosys_bram_count},
        {"yosys_io_count",   r.metrics.yosys_io_count},
        {"pnr_lut_count",    r.metrics.pnr_lut_count},
        {"pnr_bram_count",   r.metrics.pnr_bram_count},
        {"pnr_io_count",     r.metrics.pnr_io_count},
        {"max_freq_mhz",     r.metrics.max_freq_mhz},
        {"critical_path_ns", r.metrics.critical_path_ns}
    };

    j["diagnostics"] = r.diagnostics;
    return j;
}

} // namespace chronosynth::toolchain
