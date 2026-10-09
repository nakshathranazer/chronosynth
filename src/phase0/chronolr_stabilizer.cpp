#include "chronosynth/phase0/chronolr_stabilizer.h"
#include "chronosynth/phase0/round_budget.h"
#include <algorithm>
#include <sstream>
#include <stdexcept>

namespace chronosynth::phase0 {

StabilizerRound buildStabilizerRound(uint32_t distance) {
    if (distance != 5) {
        throw std::invalid_argument(
            "buildStabilizerRound: only distance 5 is currently specified");
    }

    StabilizerRound r;
    r.distance           = 5;
    r.num_x_stabilizers  = 12;
    r.num_z_stabilizers  = 12;
    r.syndrome_bits      = 24;
    r.round_deadline_ns  = defaultRoundBudget().round_deadline_ns;

    // Concrete phase timings for THIS extraction schedule.  These are
    // the physical durations of the compiled CX sweeps and readouts,
    // not the round's phase allocation.  They are allowed to differ
    // from the allocation as long as the round deadline is respected.
    const uint64_t prep_ns    = 50;
    const uint64_t cx_ns      = 200;
    const uint64_t measure_ns = 50;
    const uint64_t send_ns    = 10;

    // Parallel X/Z ancilla preparation.
    {
        StabilizerOp x;
        x.kind           = "prepare_x";
        x.start_ns       = 0;
        x.duration_ns    = prep_ns;
        x.deadline_ns    = prep_ns;
        x.qubit_range    = {0, 11};
        x.parallel_group = 0;
        r.ops.push_back(x);

        StabilizerOp z;
        z.kind           = "prepare_z";
        z.start_ns       = 0;
        z.duration_ns    = prep_ns;
        z.deadline_ns    = prep_ns;
        z.qubit_range    = {12, 23};
        z.parallel_group = 0;
        r.ops.push_back(z);
    }

    // Sequential CNOT sweeps.
    {
        StabilizerOp cx_x;
        cx_x.kind        = "cx_sweep";
        cx_x.basis       = "X";
        cx_x.start_ns    = prep_ns;
        cx_x.duration_ns = cx_ns;
        cx_x.deadline_ns = cx_ns;
        r.ops.push_back(cx_x);

        StabilizerOp cx_z;
        cx_z.kind        = "cx_sweep";
        cx_z.basis       = "Z";
        cx_z.start_ns    = prep_ns + cx_ns;
        cx_z.duration_ns = cx_ns;
        cx_z.deadline_ns = cx_ns;
        r.ops.push_back(cx_z);
    }

    const uint64_t measure_start = prep_ns + 2 * cx_ns;
    {
        StabilizerOp m;
        m.kind        = "measure";
        m.start_ns    = measure_start;
        m.duration_ns = measure_ns;
        m.deadline_ns = measure_ns;
        r.ops.push_back(m);

        StabilizerOp s;
        s.kind        = "send";
        s.target      = "decoder_fpga";
        s.start_ns    = measure_start + measure_ns;
        s.duration_ns = send_ns;
        s.deadline_ns = send_ns;
        r.ops.push_back(s);
    }

    r.total_latency_ns = measure_start + measure_ns + send_ns;
    return r;
}

void validateStabilizerRound(const StabilizerRound& r) {
    if (r.ops.empty())
        throw std::runtime_error("StabilizerRound: no operations");

    if (r.syndrome_bits != r.num_x_stabilizers + r.num_z_stabilizers) {
        throw std::runtime_error(
            "StabilizerRound: syndrome_bits (" + std::to_string(r.syndrome_bits)
            + ") != x_stabilizers + z_stabilizers ("
            + std::to_string(r.num_x_stabilizers + r.num_z_stabilizers) + ")");
    }

    uint64_t round_end = 0;
    for (const auto& op : r.ops) {
        if (op.duration_ns == 0)
            throw std::runtime_error(
                "StabilizerRound: op '" + op.kind + "' has zero duration");
        if (op.duration_ns > op.deadline_ns)
            throw std::runtime_error(
                "StabilizerRound: op '" + op.kind + "' duration "
                + std::to_string(op.duration_ns) + "ns exceeds its own deadline "
                + std::to_string(op.deadline_ns) + "ns");
        round_end = std::max(round_end, op.start_ns + op.duration_ns);
    }
    if (round_end > r.round_deadline_ns) {
        throw std::runtime_error(
            "StabilizerRound: last op finishes at " + std::to_string(round_end)
            + "ns, exceeds round deadline "
            + std::to_string(r.round_deadline_ns) + "ns");
    }

    // The round's quantum-phase work (measure_capture + syndrome_extraction)
    // has its own allocation inside RoundBudget.  That allocation must be
    // at least as large as this concrete implementation; the compile-time
    // static_assert in round_budget.h enforces the same invariant against
    // the default budget.  This runtime check catches the case where a
    // caller installs a *different* budget and hands us a round that does
    // not fit.
    const uint64_t quantum_budget = defaultRoundBudget().quantumPhaseNs();
    if (round_end > quantum_budget) {
        throw std::runtime_error(
            "StabilizerRound: total quantum-phase latency "
            + std::to_string(round_end) + "ns exceeds RoundBudget's "
            "quantum-phase allocation of "
            + std::to_string(quantum_budget) + "ns");
    }
}

namespace {

void emit_one(std::ostringstream& os, const StabilizerOp& op, bool with_result) {
    if (op.kind == "prepare_x" || op.kind == "prepare_z") {
        if (with_result)
            os << (op.kind == "prepare_x" ? "%x_anc = " : "%z_anc = ");
        os << "chrono." << op.kind << " %ancilla["
           << op.qubit_range[0] << ":" << op.qubit_range[1] << "]";
    } else if (op.kind == "cx_sweep") {
        const char* anc = (op.basis == "Z") ? "%z_anc" : "%x_anc";
        os << "chrono.cx_sweep(" << anc << ", %data_qubits, \""
           << op.basis << "\")";
    } else if (op.kind == "measure") {
        os << "chrono.measure(%ancilla)";
    } else if (op.kind == "send") {
        os << "chrono.send %syndrome to @" << op.target;
    } else {
        os << "chrono." << op.kind;
    }
}

} // namespace

std::string emitChronolR(const StabilizerRound& r) {
    validateStabilizerRound(r);

    std::ostringstream os;
    os << "// ChronolR stabilizer extraction round, distance=" << r.distance << "\n";
    os << "// x_stabilizers=" << r.num_x_stabilizers
       << "  z_stabilizers=" << r.num_z_stabilizers
       << "  syndrome_bits=" << r.syndrome_bits
       << "  round_deadline=" << r.round_deadline_ns << "ns\n\n";
    os << "func stabilizer_extraction_round() -> () {\n";

    std::size_t i = 0;
    while (i < r.ops.size()) {
        const auto& first = r.ops[i];

        if (first.parallel_group < 0) {
            os << "  ";
            emit_one(os, first, /*with_result=*/false);
            os << " deadline = " << first.deadline_ns << "ns;\n";
            ++i;
            continue;
        }

        const int32_t gid = first.parallel_group;
        std::size_t j = i;
        while (j < r.ops.size() && r.ops[j].parallel_group == gid) ++j;

        os << "  chrono.parallel {\n";
        for (std::size_t k = i; k < j; ++k) {
            os << "    ";
            emit_one(os, r.ops[k], /*with_result=*/true);
            os << ";\n";
        }
        os << "  } deadline = " << first.deadline_ns << "ns;\n";
        i = j;
    }

    os << "  return;\n";
    os << "}\n";
    return os.str();
}

std::string getChronolRStabilizerFunction() {
    return emitChronolR(buildStabilizerRound(5));
}

} // namespace chronosynth::phase0
