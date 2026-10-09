#include "chronosynth/phase0/chronolr_stabilizer.h"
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
    r.round_deadline_ns  = 1000;

    // Local budgets from the pointer-2 spec.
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

    // Measure + send.
    const uint64_t measure_start = prep_ns + 2 * cx_ns;   // 450 ns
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

    r.total_latency_ns = measure_start + measure_ns + send_ns;   // 510 ns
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
            + "ns, exceeds round deadline " + std::to_string(r.round_deadline_ns) + "ns");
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
