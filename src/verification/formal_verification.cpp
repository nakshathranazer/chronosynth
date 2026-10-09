#include "chronosynth/verification/formal_verification.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace chronosynth::verification {

const char* propertyStatusName(PropertyStatus s) {
    switch (s) {
        case PropertyStatus::PASS:    return "PASS";
        case PropertyStatus::FAIL:    return "FAIL";
        case PropertyStatus::SKIPPED: return "SKIPPED";
        case PropertyStatus::UNKNOWN: return "UNKNOWN";
    }
    throw std::runtime_error("propertyStatusName: unhandled enum");
}

const PropertyResult* FormalReport::find(const std::string& name) const {
    for (const auto& p : properties)
        if (p.name == name) return &p;
    return nullptr;
}

// ---------------------------------------------------------------------
// Construction.
// ---------------------------------------------------------------------
FormalVerifier::FormalVerifier(FormalConfig cfg) : cfg_(std::move(cfg)) {
    if (cfg_.clock_period_ns == 0)
        throw std::invalid_argument(
            "FormalVerifier: clock_period_ns must be > 0");
    if (cfg_.max_latency_ns == 0)
        throw std::invalid_argument(
            "FormalVerifier: max_latency_ns must be > 0");
    if (cfg_.yosys_binary.empty())
        throw std::invalid_argument(
            "FormalVerifier: yosys_binary must not be empty");
    if (cfg_.work_dir.empty())
        throw std::invalid_argument(
            "FormalVerifier: work_dir must not be empty");

    if (cfg_.require_yosys && !isYosysAvailable(cfg_.yosys_binary)) {
        throw std::runtime_error(
            "FormalVerifier: Yosys is required but '" + cfg_.yosys_binary +
            "' was not found on PATH. Install Yosys or set "
            "FormalConfig::yosys_binary.");
    }
}

bool FormalVerifier::isYosysAvailable(const std::string& binary) {
    std::string cmd = "command -v " + binary + " > /dev/null 2>&1";
    return std::system(cmd.c_str()) == 0;
}

std::string FormalVerifier::yosysVersion(const std::string& binary) {
    if (!isYosysAvailable(binary))
        throw std::runtime_error(
            "yosysVersion: '" + binary + "' not found on PATH");
    const std::string so = "/tmp/chronosynth_yosys_ver.txt";
    const std::string cmd = binary + " --version > " + so + " 2>/dev/null";
    if (std::system(cmd.c_str()) != 0)
        throw std::runtime_error("yosysVersion: yosys --version failed");
    std::ifstream f(so);
    std::stringstream ss;
    ss << f.rdbuf();
    std::remove(so.c_str());
    std::string s = ss.str();
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    return s;
}

// ---------------------------------------------------------------------
// Property checkers.
// ---------------------------------------------------------------------
namespace {

uint32_t stagesOf(uint64_t latency_ns, uint64_t T) {
    if (latency_ns == 0) return 1;
    return static_cast<uint32_t>((latency_ns + T - 1) / T);
}

PropertyResult checkMaxLatency(const std::vector<scheduling::Operation>& ops,
                               uint64_t bound_ns)
{
    PropertyResult r;
    r.name = "max_latency";

    if (ops.empty()) {
        r.status = PropertyStatus::PASS;
        r.diagnostic = "No operations; latency 0 <= bound.";
        return r;
    }

    std::unordered_map<uint64_t, const scheduling::Operation*> by_id;
    by_id.reserve(ops.size());
    for (const auto& op : ops) by_id[op.id] = &op;

    std::unordered_map<uint64_t, uint32_t> indeg;
    std::unordered_map<uint64_t, std::vector<uint64_t>> succ;
    for (const auto& op : ops) indeg.emplace(op.id, 0u);
    for (const auto& op : ops) {
        for (uint64_t p : op.predecessors) {
            if (!by_id.count(p)) continue;
            succ[p].push_back(op.id);
            ++indeg[op.id];
        }
    }

    std::vector<uint64_t> q;
    q.reserve(ops.size());
    for (const auto& [id, d] : indeg) if (d == 0) q.push_back(id);

    std::unordered_map<uint64_t, uint64_t> finish;
    std::size_t processed = 0;
    for (std::size_t i = 0; i < q.size(); ++i) {
        const uint64_t id = q[i];
        const uint64_t f  = finish[id] + by_id.at(id)->latency_ns;
        finish[id] = f;
        ++processed;
        for (uint64_t s : succ[id]) {
            auto it = finish.find(s);
            if (it == finish.end() || it->second < f) finish[s] = f;
            if (--indeg[s] == 0) q.push_back(s);
        }
    }
    if (processed < ops.size()) {
        r.status = PropertyStatus::FAIL;
        r.diagnostic = "Dependency graph has a cycle; latency undefined.";
        return r;
    }

    uint64_t cp = 0;
    for (const auto& [_, v] : finish) cp = std::max(cp, v);

    if (cp <= bound_ns) {
        r.status = PropertyStatus::PASS;
        r.diagnostic = "Critical path " + std::to_string(cp)
                     + " ns <= bound " + std::to_string(bound_ns) + " ns.";
    } else {
        r.status = PropertyStatus::FAIL;
        r.diagnostic = "Critical path " + std::to_string(cp)
                     + " ns > bound " + std::to_string(bound_ns) + " ns.";
    }
    return r;
}

PropertyResult checkDeadlockFreedom(
    const std::vector<scheduling::Operation>& ops)
{
    PropertyResult r;
    r.name = "deadlock_freedom";

    if (ops.empty()) {
        r.status = PropertyStatus::PASS;
        r.diagnostic = "No operations; trivially deadlock-free.";
        return r;
    }

    std::unordered_map<uint64_t, std::size_t> by_id;
    for (std::size_t i = 0; i < ops.size(); ++i) by_id[ops[i].id] = i;

    for (const auto& op : ops) {
        for (uint64_t p : op.predecessors) {
            if (!by_id.count(p)) {
                r.status = PropertyStatus::FAIL;
                r.diagnostic = "Op " + std::to_string(op.id)
                             + " references non-existent predecessor "
                             + std::to_string(p) + ".";
                return r;
            }
        }
    }

    std::unordered_map<uint64_t, uint32_t> indeg;
    std::unordered_map<uint64_t, std::vector<uint64_t>> succ;
    for (const auto& op : ops) indeg.emplace(op.id, 0u);
    for (const auto& op : ops) {
        for (uint64_t p : op.predecessors) {
            succ[p].push_back(op.id);
            ++indeg[op.id];
        }
    }
    std::vector<uint64_t> q;
    for (const auto& [id, d] : indeg) if (d == 0) q.push_back(id);

    std::size_t processed = 0;
    for (std::size_t i = 0; i < q.size(); ++i) {
        ++processed;
        for (uint64_t s : succ[q[i]])
            if (--indeg[s] == 0) q.push_back(s);
    }

    if (processed < ops.size()) {
        r.status = PropertyStatus::FAIL;
        r.diagnostic = "Cyclic dependency detected ("
                     + std::to_string(ops.size() - processed)
                     + " ops unreachable).";
    } else {
        r.status = PropertyStatus::PASS;
        r.diagnostic = "Dependency graph acyclic; no unsatisfiable predecessors.";
    }
    return r;
}

PropertyResult checkHazardFreedom(const control::HazardReport* report) {
    PropertyResult r;
    r.name = "hazard_freedom";

    if (!report) {
        r.status = PropertyStatus::SKIPPED;
        r.diagnostic = "No HazardReport provided.";
        return r;
    }

    if (report->hazards.empty()) {
        r.status = PropertyStatus::PASS;
        r.diagnostic = "No hazards to resolve.";
        return r;
    }

    if (report->resolutions.size() < report->hazards.size()) {
        r.status = PropertyStatus::FAIL;
        r.diagnostic = "Unresolved hazards: " +
                       std::to_string(report->hazards.size() -
                                      report->resolutions.size()) + ".";
        return r;
    }

    uint32_t unresolved = 0;
    for (const auto& res : report->resolutions)
        if (res.kind == control::ResolutionKind::None) ++unresolved;

    if (unresolved > 0) {
        r.status = PropertyStatus::FAIL;
        r.diagnostic = std::to_string(unresolved)
                     + " resolutions of kind None.";
        return r;
    }

    r.status = PropertyStatus::PASS;
    r.diagnostic = "All " + std::to_string(report->hazards.size())
                 + " hazards have concrete resolutions.";
    return r;
}

PropertyResult checkForwardingCorrectness(
    const control::HazardReport* report)
{
    PropertyResult r;
    r.name = "forwarding_correctness";

    if (!report) {
        r.status = PropertyStatus::SKIPPED;
        r.diagnostic = "No HazardReport provided.";
        return r;
    }

    uint32_t forwards = 0;
    for (const auto& res : report->resolutions) {
        if (res.kind != control::ResolutionKind::Forward) continue;
        ++forwards;
        if (res.forward_from_stage > res.forward_to_stage) {
            r.status = PropertyStatus::FAIL;
            r.diagnostic = "Forward on '" + res.register_name
                         + "': from stage " +
                           std::to_string(res.forward_from_stage)
                         + " > to stage " +
                           std::to_string(res.forward_to_stage) + ".";
            return r;
        }
    }

    r.status = PropertyStatus::PASS;
    r.diagnostic = forwards == 0
        ? "No forwarding paths to check."
        : std::to_string(forwards) + " forwarding path(s) valid.";
    return r;
}

PropertyResult checkInOrderCompletion(
    const std::vector<scheduling::Operation>& ops,
    const scheduling::Schedule& sched,
    uint64_t T)
{
    PropertyResult r;
    r.name = "in_order_completion";

    if (ops.empty()) {
        r.status = PropertyStatus::PASS;
        r.diagnostic = "No operations.";
        return r;
    }

    for (const auto& op : ops) {
        if (!sched.start_times.count(op.id)) {
            r.status = PropertyStatus::FAIL;
            r.diagnostic = "Op " + std::to_string(op.id)
                         + " has no start time in schedule.";
            return r;
        }
    }

    auto wb_stage = [&](const scheduling::Operation& op) -> uint32_t {
        const uint64_t s = sched.start_times.at(op.id);
        const uint32_t issue = static_cast<uint32_t>(s / T);
        return issue + stagesOf(op.latency_ns, T) - 1;
    };

    for (std::size_t i = 0; i < ops.size(); ++i) {
        for (std::size_t j = i + 1; j < ops.size(); ++j) {
            const auto& a = ops[i];
            const auto& b = ops[j];
            if (a.id == b.id) continue;
            for (const std::string& ra : a.writes) {
                if (std::find(b.writes.begin(), b.writes.end(), ra)
                        == b.writes.end()) continue;
                const auto& earlier = (a.id < b.id) ? a : b;
                const auto& later   = (a.id < b.id) ? b : a;
                if (wb_stage(earlier) > wb_stage(later)) {
                    r.status = PropertyStatus::FAIL;
                    r.diagnostic = "WAW on '" + ra + "': op " +
                                   std::to_string(earlier.id) +
                                   " (wb " + std::to_string(wb_stage(earlier)) +
                                   ") finishes after op " +
                                   std::to_string(later.id) +
                                   " (wb " + std::to_string(wb_stage(later)) + ").";
                    return r;
                }
            }
        }
    }

    r.status = PropertyStatus::PASS;
    r.diagnostic = "All ops scheduled; WAW order preserved.";
    return r;
}

} // namespace

FormalReport FormalVerifier::checkProperties(
    const std::vector<scheduling::Operation>& ops,
    const scheduling::Schedule& sched,
    const control::HazardReport* hazards) const
{
    FormalReport rep;

    rep.properties.push_back(checkMaxLatency(ops, cfg_.max_latency_ns));
    rep.properties.push_back(checkDeadlockFreedom(ops));
    rep.properties.push_back(checkHazardFreedom(hazards));
    rep.properties.push_back(checkForwardingCorrectness(hazards));
    rep.properties.push_back(checkInOrderCompletion(ops, sched,
                                                    cfg_.clock_period_ns));

    for (const auto& p : rep.properties) {
        switch (p.status) {
            case PropertyStatus::PASS:    ++rep.passed;  break;
            case PropertyStatus::FAIL:    ++rep.failed;  break;
            case PropertyStatus::SKIPPED: ++rep.skipped; break;
            case PropertyStatus::UNKNOWN: ++rep.skipped; break;
        }
    }

    {
        std::ostringstream os;
        os << "Properties: " << rep.passed << " pass, "
           << rep.failed << " fail, "
           << rep.skipped << " skipped.";
        rep.diagnostic = os.str();
    }
    return rep;
}

// ---------------------------------------------------------------------
// Yosys equivalence.
// ---------------------------------------------------------------------
namespace {

struct ProcOutput {
    int         exit_code = -1;
    std::string stdout_text;
    std::string stderr_text;
};

ProcOutput runProcess(const std::string& cmd) {
    ProcOutput out;
    const std::string so = "/tmp/chronosynth_formal_stdout.txt";
    const std::string se = "/tmp/chronosynth_formal_stderr.txt";
    std::string full = cmd + " > " + so + " 2> " + se;
    out.exit_code = std::system(full.c_str());
    auto slurp = [](const std::string& p) {
        std::ifstream f(p);
        std::ostringstream ss;
        ss << f.rdbuf();
        return ss.str();
    };
    out.stdout_text = slurp(so);
    out.stderr_text = slurp(se);
    std::remove(so.c_str());
    std::remove(se.c_str());
    return out;
}

} // namespace

EquivResult FormalVerifier::runEquivSimple(
    const std::string& dut_sv_path,
    const std::string& golden_sv_path,
    const std::string& top_dut,
    const std::string& top_golden) const
{
    EquivResult result;

    if (cfg_.require_yosys && !isYosysAvailable(cfg_.yosys_binary)) {
        throw std::runtime_error(
            "runEquivSimple: Yosys '" + cfg_.yosys_binary +
            "' not found but require_yosys == true");
    }

    if (dut_sv_path.empty() || golden_sv_path.empty() ||
        top_dut.empty() || top_golden.empty())
    {
        result.status = PropertyStatus::FAIL;
        result.diagnostic = "Equiv check requires non-empty file/top names.";
        return result;
    }

    std::ostringstream script;
    script << "read_verilog -sv " << golden_sv_path << "\n";
    script << "read_verilog -sv " << dut_sv_path << "\n";
    script << "proc\n";
    script << "opt\n";
    script << "memory\n";
    script << "opt\n";
    script << "techmap\n";
    script << "opt\n";
    script << "equiv_make " << top_golden << " " << top_dut << " equiv\n";
    script << "equiv_simple\n";
    script << "equiv_status -assert\n";

    const std::string script_path = cfg_.work_dir + "/chronosynth_equiv.ys";
    {
        std::ofstream f(script_path);
        if (!f.is_open()) {
            result.status = PropertyStatus::FAIL;
            result.diagnostic = "Cannot write Yosys script to " + script_path;
            return result;
        }
        f << script.str();
    }

    const std::string cmd = cfg_.yosys_binary + " -q -s " + script_path;
    ProcOutput out = runProcess(cmd);

    result.exit_code   = out.exit_code;
    result.stdout_text = out.stdout_text;
    result.stderr_text = out.stderr_text;

    // Yosys has emitted several different phrasings for a failed
    // equivalence across versions.  Match any of them, on either stream.
    auto says = [&](const char* needle) {
        return out.stdout_text.find(needle) != std::string::npos ||
               out.stderr_text.find(needle) != std::string::npos;
    };
    const bool equivalent_failure =
        says("Equivalence check failed") ||
        says("unproven $equiv cells")    ||
        says("unproven $equiv cell")     ||
        says("Found unproven");

    if (out.exit_code == 0) {
        result.status     = PropertyStatus::PASS;
        result.diagnostic = "Yosys equiv_status -assert succeeded.";
    } else if (equivalent_failure) {
        result.status     = PropertyStatus::FAIL;
        result.diagnostic = "Yosys equivalence check failed (designs differ).";
    } else {
        result.status     = PropertyStatus::UNKNOWN;
        result.diagnostic = "Yosys exited " + std::to_string(out.exit_code)
                          + " without a clear equivalence verdict.";
    }
    return result;
}

// ---------------------------------------------------------------------
// JSON export.
// ---------------------------------------------------------------------
nlohmann::json FormalVerifier::toJson(const FormalReport& r) const {
    auto status = [](PropertyStatus s) { return propertyStatusName(s); };

    nlohmann::json j;
    j["passed"]     = r.passed;
    j["failed"]     = r.failed;
    j["skipped"]    = r.skipped;
    j["diagnostic"] = r.diagnostic;

    j["properties"] = nlohmann::json::array();
    for (const auto& p : r.properties) {
        j["properties"].push_back({
            {"name",       p.name},
            {"status",     status(p.status)},
            {"diagnostic", p.diagnostic}
        });
    }

    j["equiv"] = {
        {"status",     status(r.equiv.status)},
        {"exit_code",  r.equiv.exit_code},
        {"diagnostic", r.equiv.diagnostic}
    };
    return j;
}

} // namespace chronosynth::verification
