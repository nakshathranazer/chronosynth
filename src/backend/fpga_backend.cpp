#include "chronosynth/backend/fpga_backend.h"
#include "chronosynth/arbitration/channel_busy.h"

#include <mockturtle/views/topo_view.hpp>

#include <set>

#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace chronosynth::backend {

// ---------------------------------------------------------------------
// buildProgram
// ---------------------------------------------------------------------
BackendProgram buildProgram(
    const mockturtle::xag_network& xag,
    uint32_t gates_per_state,
    uint32_t budget_cycles_per_state,
    const BackendConfig& cfg,
    const std::string& module_name)
{
    if (gates_per_state == 0)
        throw std::invalid_argument(
            "buildProgram: gates_per_state must be > 0");
    if (budget_cycles_per_state == 0)
        throw std::invalid_argument(
            "buildProgram: budget_cycles_per_state must be > 0");
    if (cfg.clock_period_ns == 0)
        throw std::invalid_argument(
            "buildProgram: BackendConfig::clock_period_ns must be > 0");

    BackendProgram p;
    p.module_name = module_name;
    p.config      = cfg;
    p.xag         = xag;

    std::vector<uint32_t> gate_ids;
    mockturtle::topo_view topo{xag};
    topo.foreach_node([&](auto n) {
        if (xag.is_constant(n) || xag.is_pi(n)) return;
        gate_ids.push_back(xag.node_to_index(n));
    });

    uint32_t next_id = 0;
    for (std::size_t i = 0; i < gate_ids.size(); i += gates_per_state) {
        FsmState s;
        s.id            = next_id++;
        s.budget_cycles = budget_cycles_per_state;
        const std::size_t end = std::min<std::size_t>(
            i + gates_per_state, gate_ids.size());
        s.gate_ids.assign(gate_ids.begin() + i, gate_ids.begin() + end);
        p.states.push_back(std::move(s));
    }

    if (p.states.empty()) {
        FsmState s;
        s.id            = 0;
        s.budget_cycles = budget_cycles_per_state;
        p.states.push_back(std::move(s));
    }

    return p;
}

// ---------------------------------------------------------------------
// buildProgramFromPipeline
//
// One pipeline stage per FSM state.  The ns -> cycles conversion is
// explicit, using the caller-supplied clock period.
// ---------------------------------------------------------------------
BackendProgram buildProgramFromPipeline(
    const mockturtle::xag_network& xag,
    const control::PipelinedDesign& design,
    const std::unordered_map<uint64_t, std::vector<uint32_t>>& op_to_gate_ids,
    const BackendConfig& cfg,
    const std::string& module_name)
{
    if (design.stages.empty())
        throw std::invalid_argument(
            "buildProgramFromPipeline: pipeline design has no stages");
    if (cfg.clock_period_ns == 0)
        throw std::invalid_argument(
            "buildProgramFromPipeline: BackendConfig::clock_period_ns must be > 0");

    BackendProgram p;
    p.module_name = module_name;
    p.config      = cfg;
    p.xag         = xag;

    std::set<uint32_t> assigned;

    const auto ns_to_cycles = [&](uint64_t ns) -> uint32_t {
        if (ns == 0) return 1;
        const uint64_t c = (ns + cfg.clock_period_ns - 1) / cfg.clock_period_ns;
        return static_cast<uint32_t>(std::max<uint64_t>(1, c));
    };

    uint32_t next_id = 0;
    for (const auto& stage : design.stages) {
        FsmState s;
        s.id            = next_id++;
        s.budget_cycles = ns_to_cycles(stage.stage_delay_ns);

        // Stage op_ids are populated only on sub_stage 0 of a split
        // wavefront (see PipelineExtractor), so this loop visits each
        // op exactly once even when its wavefront was split.
        for (uint64_t op_id : stage.op_ids) {
            auto it = op_to_gate_ids.find(op_id);
            if (it == op_to_gate_ids.end()) continue;
            for (uint32_t g : it->second) {
                if (assigned.insert(g).second) {
                    s.gate_ids.push_back(g);
                }
            }
        }
        p.states.push_back(std::move(s));
    }

    // Sweep up gates that were never assigned by any stage.
    std::vector<uint32_t> orphans;
    mockturtle::topo_view topo{xag};
    topo.foreach_node([&](auto n) {
        if (xag.is_constant(n) || xag.is_pi(n)) return;
        const uint32_t idx = xag.node_to_index(n);
        if (assigned.count(idx) == 0) orphans.push_back(idx);
    });

    if (!orphans.empty()) {
        FsmState s;
        s.id            = next_id++;
        s.budget_cycles = 1;
        s.gate_ids      = std::move(orphans);
        p.states.push_back(std::move(s));
    }

    return p;
}

// ---------------------------------------------------------------------
// validateProgram
// ---------------------------------------------------------------------
void validateProgram(const BackendProgram& p) {
    if (p.states.empty())
        throw std::runtime_error(
            "FPGA backend: program has no FSM states");
    if (p.config.clock_period_ns == 0)
        throw std::runtime_error(
            "FPGA backend: BackendConfig::clock_period_ns == 0");

    const uint32_t num_nodes = static_cast<uint32_t>(p.xag.size());
    for (const auto& s : p.states) {
        if (s.budget_cycles == 0)
            throw std::runtime_error(
                "FPGA backend: state " + std::to_string(s.id)
                + " has budget_cycles == 0");

        for (uint32_t g : s.gate_ids) {
            if (g >= num_nodes)
                throw std::runtime_error(
                    "FPGA backend: state " + std::to_string(s.id)
                    + " references gate index " + std::to_string(g)
                    + " but the XAG has only "
                    + std::to_string(num_nodes) + " nodes");

            auto n = p.xag.index_to_node(g);
            if (p.xag.is_constant(n) || p.xag.is_pi(n))
                throw std::runtime_error(
                    "FPGA backend: state " + std::to_string(s.id)
                    + " references non-gate node " + std::to_string(g));
        }
    }
}

// ---------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------
namespace {

std::string faninExpr(const mockturtle::xag_network& xag,
                      mockturtle::xag_network::signal s)
{
    auto n = xag.get_node(s);
    if (xag.is_constant(n)) {
        return xag.is_complemented(s) ? "1'b1" : "1'b0";
    }
    std::string e = "w_" + std::to_string(xag.node_to_index(n));
    if (xag.is_complemented(s)) e = "~" + e;
    return e;
}

} // namespace

// ---------------------------------------------------------------------
// emitFpgaVerilog
// ---------------------------------------------------------------------
std::string emitFpgaVerilog(const BackendProgram& p) {
    validateProgram(p);

    const auto& xag = p.xag;
    const auto& cfg = p.config;

    const uint32_t num_pis  = xag.num_pis();
    const uint32_t num_pos  = xag.num_pos();
    const uint32_t pi_bits  = (num_pis == 0) ? 1u : num_pis;
    const uint32_t po_bits  = (num_pos == 0) ? 1u : num_pos;

    const uint32_t N  = static_cast<uint32_t>(p.states.size());
    const uint32_t SW = (N <= 1)
                      ? 1u
                      : static_cast<uint32_t>(std::ceil(std::log2(double(N))));
    const uint32_t AC = cfg.num_arb_channels;
    const uint32_t AW = (AC <= 1)
                      ? 1u
                      : static_cast<uint32_t>(std::ceil(std::log2(double(AC))));

    // The FSM's state register selects which arbiter channel it wants.
    // If N > AC, distinct states alias onto the same channel, which is
    // a silent correctness bug in the generated RTL.  Refuse instead.
    if (cfg.emit_arbiter && AC > 0 && N > AC) {
        throw std::invalid_argument(
            "emitFpgaVerilog: FSM has more states (" + std::to_string(N)
            + ") than arbiter channels (" + std::to_string(AC)
            + "); states would alias onto the same arbiter channel. "
            "Raise BackendConfig::num_arb_channels or set "
            "BackendConfig::emit_arbiter = false.");
    }

    std::ostringstream os;
    os << "// ---------------------------------------------------------------------\n";
    os << "// Generated by chronosynth FPGA backend (Task 39).\n";
    os << "//   XAG gates : " << xag.num_gates() << "\n";
    os << "//   FSM states: " << N << "\n";
    os << "//   Arbiter   : " << AC << " channels\n";
    os << "//   Cycle budget: 1 cycle = " << cfg.clock_period_ns << " ns\n";
    os << "//\n";
    os << "// The structural `assign` statements below are the netlist; Yosys\n";
    os << "// maps them to LUTs during synthesis (`abc -lut 6`).  This module\n";
    os << "// is synthesizable as-is and has no vendor-specific primitives.\n";
    os << "// ---------------------------------------------------------------------\n";
    os << "module " << p.module_name << " (\n";
    os << "  input  logic         clk,\n";
    os << "  input  logic         rst_n,\n";
    os << "  input  logic         start,\n";
    os << "  input  logic         op_ready,\n";
    os << "  input  logic [" << (pi_bits - 1) << ":0] pi,\n";
    os << "  output logic         done,\n";
    os << "  output logic         hard_fail,\n";
    os << "  output logic [" << (po_bits - 1) << ":0] po\n";
    os << ");\n\n";

    // ---- Wire declarations ----
    os << "  // One wire per non-constant XAG node.\n";
    xag.foreach_node([&](auto n) {
        if (xag.is_constant(n)) return;
        os << "  logic w_" << xag.node_to_index(n) << ";\n";
    });
    os << "\n";

    // ---- PI drivers ----
    os << "  // Primary inputs.\n";
    {
        uint32_t pi_idx = 0;
        xag.foreach_pi([&](auto n) {
            os << "  assign w_" << xag.node_to_index(n)
               << " = pi[" << pi_idx << "];\n";
            ++pi_idx;
        });
    }
    os << "\n";

    // ---- Gate netlist ----
    os << "  // Structural netlist (one assign per XAG gate).\n";
    xag.foreach_gate([&](auto n) {
        std::vector<std::string> fanins;
        xag.foreach_fanin(n, [&](auto s) {
            fanins.push_back(faninExpr(xag, s));
        });
        const char* op = xag.is_and(n) ? " & " : " ^ ";
        os << "  assign w_" << xag.node_to_index(n) << " = ";
        if (fanins.empty()) {
            os << "1'b0";
        } else {
            for (std::size_t i = 0; i < fanins.size(); ++i) {
                if (i > 0) os << op;
                os << fanins[i];
            }
        }
        os << ";\n";
    });
    os << "\n";

    // ---- PO drivers ----
    os << "  // Primary outputs.\n";
    {
        uint32_t po_idx = 0;
        xag.foreach_po([&](auto s) {
            os << "  assign po[" << po_idx << "] = "
               << faninExpr(xag, s) << ";\n";
            ++po_idx;
        });
    }
    os << "\n";

    // ---- FSM constants ----
    os << "  // Control state machine.\n";
    os << "  localparam int NUM_STATES  = " << N  << ";\n";
    os << "  localparam int STATE_WIDTH = " << SW << ";\n";
    for (uint32_t i = 0; i < N; ++i) {
        os << "  localparam logic [" << (SW - 1) << ":0] S" << i
           << " = " << SW << "'d" << i << ";\n";
    }
    os << "\n";

    os << "  // Per-state hard cycle budgets.  One scalar per state so the\n";
    os << "  // design stays Yosys-friendly (no unpacked-array localparams).\n";
    for (uint32_t i = 0; i < N; ++i) {
        os << "  localparam logic [31:0] STATE_BUDGET_CYCLES_" << i
           << " = 32'd" << p.states[i].budget_cycles << ";\n";
    }
    os << "\n";

    // ---- FSM registers ----
    os << "  logic [" << (SW - 1) << ":0] state, state_next;\n";
    os << "  logic [31:0]            cycle_count;\n";
    os << "  logic [31:0]            current_max;\n";
    os << "  logic                   fail_q;\n";
    os << "  logic                   is_last_state;\n";
    os << "  logic                   state_active;\n\n";

    os << "  always_comb begin\n";
    os << "    case (state)\n";
    for (uint32_t i = 0; i < N; ++i) {
        os << "      S" << i << ": current_max = STATE_BUDGET_CYCLES_"
           << i << ";\n";
    }
    os << "      default: current_max = 32'd1;\n";
    os << "    endcase\n";
    os << "  end\n\n";

    os << "  assign is_last_state = (state == S" << (N - 1) << ");\n";
    os << "  assign hard_fail     = fail_q;\n";
    os << "  assign state_active  = start && !fail_q && !done;\n";
    os << "  assign done          = start && is_last_state && op_ready && !fail_q;\n\n";

    // ---- Next-state logic ----
    os << "  always_comb begin\n";
    os << "    state_next = state;\n";
    os << "    if (state_active && op_ready && !is_last_state) begin\n";
    os << "      state_next = state + " << SW << "'d1;\n";
    os << "    end\n";
    os << "  end\n\n";

    // ---- Sequential state ----
    os << "  always_ff @(posedge clk or negedge rst_n) begin\n";
    os << "    if (!rst_n) begin\n";
    os << "      state       <= S0;\n";
    os << "      cycle_count <= 32'd0;\n";
    os << "      fail_q      <= 1'b0;\n";
    os << "    end else if (state_active) begin\n";
    os << "      if (state_next != state) begin\n";
    os << "        state       <= state_next;\n";
    os << "        cycle_count <= 32'd0;\n";
    os << "      end else begin\n";
    os << "        state       <= state;\n";
    os << "        cycle_count <= cycle_count + 32'd1;\n";
    os << "        if (cycle_count + 32'd1 > current_max) begin\n";
    os << "          fail_q <= 1'b1;\n";
    os << "        end\n";
    os << "      end\n";
    os << "    end\n";
    os << "  end\n\n";

    // ---- Arbiter ----
    //
    // The logic is emitted by emitBusyMaskArbiterBodySV, the same
    // function used by emitBusyMaskArbiterSV.  We only declare the
    // signals that body expects and drive req / release here.
    if (cfg.emit_arbiter && AC > 0) {
        os << "  // -----------------------------------------------------------------\n";
        os << "  // Priority-encoder arbiter with busy tracking.\n";
        os << "  // The FSM's current state selects the arbiter channel it wants.\n";
        os << "  // `release` pulses when a grant is consumed (op_ready).\n";
        os << "  // Body emitted by arbitration::emitBusyMaskArbiterBodySV.\n";
        os << "  // -----------------------------------------------------------------\n";
        os << "  logic [" << (AC - 1) << ":0] req;\n";
        os << "  logic [" << (AC - 1) << ":0] release;\n";
        os << "  logic [" << (AC - 1) << ":0] channel_busy;\n";
        os << "  logic [" << (AC - 1) << ":0] grant;\n";
        os << "  logic                        conflict_stall;\n";
        os << "  logic [" << (AC - 1) << ":0] eligible;\n";
        os << "  logic [" << (AW - 1) << ":0] state_channel;\n\n";

        os << "  assign state_channel = state[" << (AW - 1) << ":0];\n";
        os << "  always_comb begin\n";
        os << "    req = '0;\n";
        os << "    req[state_channel] = state_active;\n";
        os << "  end\n\n";

        os << "  assign release = grant & {" << AC << "{op_ready}};\n\n";

        os << arbitration::emitBusyMaskArbiterBodySV(AC);
        os << "\n";
    }

    os << "endmodule\n";
    return os.str();
}

// ---------------------------------------------------------------------
// generateBackend
// ---------------------------------------------------------------------
BackendResult generateBackend(const BackendProgram& p) {
    BackendResult r;
    try {
        r.verilog = emitFpgaVerilog(p);
        r.ok      = true;
    } catch (const std::exception& e) {
        r.ok         = false;
        r.diagnostic = e.what();
    }
    return r;
}

// ---------------------------------------------------------------------
// evaluateProgram
// ---------------------------------------------------------------------
bool evaluateProgram(const BackendProgram& p,
                     const std::vector<bool>& pi_values)
{
    const auto& xag = p.xag;

    std::unordered_map<uint32_t, bool> val;

    val[xag.node_to_index(xag.get_node(xag.get_constant(false)))] = false;

    if (pi_values.size() != xag.num_pis()) {
        throw std::invalid_argument(
            "evaluateProgram: pi_values size must equal num_pis");
    }
    {
        uint32_t pi_idx = 0;
        xag.foreach_pi([&](auto n) {
            val[xag.node_to_index(n)] = pi_values[pi_idx++];
        });
    }

    mockturtle::topo_view topo{xag};
    topo.foreach_node([&](auto n) {
        if (xag.is_constant(n) || xag.is_pi(n)) return;

        std::vector<bool> fanins;
        xag.foreach_fanin(n, [&](auto s) {
            bool v = val.at(xag.node_to_index(xag.get_node(s)));
            if (xag.is_complemented(s)) v = !v;
            fanins.push_back(v);
        });

        bool r = xag.is_and(n) ? true : false;
        if (xag.is_and(n)) {
            for (bool b : fanins) r = r && b;
        } else {
            for (bool b : fanins) r = r ^ b;
        }
        val[xag.node_to_index(n)] = r;
    });

    bool out = false;
    xag.foreach_po([&](auto s) {
        bool v = val.at(xag.node_to_index(xag.get_node(s)));
        if (xag.is_complemented(s)) v = !v;
        out = v;
        return false;
    });
    return out;
}

} // namespace chronosynth::backend
