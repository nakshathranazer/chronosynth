#include "chronosynth/measurement/meas_fifo.h"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>

namespace chronosynth::measurement {

// ---------------------------------------------------------------------
// MeasFifoState name table.
// ---------------------------------------------------------------------
const char* measFsmStateName(MeasFsmState s) {
    switch (s) {
        case MeasFsmState::MAIN_LOOP:   return "MAIN_LOOP";
        case MeasFsmState::ISR_ENTER:   return "ISR_ENTER";
        case MeasFsmState::ISR_FETCH:   return "ISR_FETCH";
        case MeasFsmState::ISR_EXECUTE: return "ISR_EXECUTE";
        case MeasFsmState::ISR_EXIT:    return "ISR_EXIT";
    }
    throw std::runtime_error("measFsmStateName: unknown state");
}

// ---------------------------------------------------------------------
// MeasurementFifo.
// ---------------------------------------------------------------------
MeasurementFifo::MeasurementFifo(const MeasFifoConfig& cfg) : cfg_(cfg) {
    if (cfg_.entry_bytes == 0)
        throw std::invalid_argument("MeasurementFifo: entry_bytes must be > 0");
    if (cfg_.depth == 0)
        throw std::invalid_argument("MeasurementFifo: depth must be > 0");
    buffer_.resize(cfg_.depth);
}

bool MeasurementFifo::push(const MeasFifoEntry& e) {
    if (full()) {
        ++stats_.drops;
        return false;
    }
    buffer_[wr_ptr_] = e;
    wr_ptr_ = (wr_ptr_ + 1u) % cfg_.depth;
    ++count_;
    ++stats_.pushes;
    stats_.high_watermark = std::max<uint64_t>(stats_.high_watermark, count_);
    return true;
}

bool MeasurementFifo::pop(MeasFifoEntry& out) {
    if (empty()) return false;
    out = buffer_[rd_ptr_];
    rd_ptr_ = (rd_ptr_ + 1u) % cfg_.depth;
    --count_;
    ++stats_.pops;
    return true;
}

void MeasurementFifo::reset() {
    wr_ptr_ = 0;
    rd_ptr_ = 0;
    count_  = 0;
    // Keep statistics as lifetime counters (not reset), so tests can
    // still inspect totals after reset.
}

nlohmann::json MeasurementFifo::toJson() const {
    nlohmann::json j;
    j["entry_bytes"]     = cfg_.entry_bytes;
    j["depth"]           = cfg_.depth;
    j["total_bytes"]     = totalBytes();
    j["occupancy"]       = count_;
    j["empty"]           = empty();
    j["full"]            = full();
    j["pushes"]          = stats_.pushes;
    j["pops"]            = stats_.pops;
    j["drops"]           = stats_.drops;
    j["high_watermark"]  = stats_.high_watermark;
    return j;
}

// ---------------------------------------------------------------------
// MeasurementInterruptController.
// ---------------------------------------------------------------------
MeasurementInterruptController::MeasurementInterruptController(
    MeasInterruptConfig cfg) : cfg_(cfg)
{
    if (cfg_.isr_enter_cycles == 0)
        throw std::invalid_argument(
            "MeasurementInterruptController: isr_enter_cycles must be > 0");
    if (cfg_.isr_exit_cycles == 0)
        throw std::invalid_argument(
            "MeasurementInterruptController: isr_exit_cycles must be > 0");
}

void MeasurementInterruptController::reset() {
    state_           = MeasFsmState::MAIN_LOOP;
    cycle_           = 0;
    entries_handled_ = 0;
    ctx_saves_       = 0;
    ctx_restores_    = 0;
}

MeasFsmSnapshot MeasurementInterruptController::step(
    bool measurement_pending,
    bool adc_valid,
    const MeasFifoEntry& adc_data,
    MeasurementFifo& fifo)
{
    MeasFsmSnapshot snap;
    snap.cycle = cycle_;
    snap.state = state_;
    snap.isr_active = (state_ != MeasFsmState::MAIN_LOOP);

    const MeasFsmState prev = state_;

    // --- FSM transition (combinational) ---
    MeasFsmState next = state_;
    switch (state_) {
        case MeasFsmState::MAIN_LOOP:
            next = measurement_pending ? MeasFsmState::ISR_ENTER
                                       : MeasFsmState::MAIN_LOOP;
            break;
        case MeasFsmState::ISR_ENTER:
            next = MeasFsmState::ISR_FETCH;
            break;
        case MeasFsmState::ISR_FETCH:
            next = fifo.empty() ? MeasFsmState::ISR_EXIT
                                : MeasFsmState::ISR_EXECUTE;
            break;
        case MeasFsmState::ISR_EXECUTE:
            next = MeasFsmState::ISR_FETCH;
            break;
        case MeasFsmState::ISR_EXIT:
            next = MeasFsmState::MAIN_LOOP;
            break;
    }

    // --- Actions for the current state ---
    if (state_ == MeasFsmState::ISR_ENTER) {
        ++ctx_saves_;
    } else if (state_ == MeasFsmState::ISR_FETCH) {
        MeasFifoEntry discarded;
        if (fifo.pop(discarded)) {
            snap.popped_this_cycle = true;
            ++entries_handled_;
        }
    } else if (state_ == MeasFsmState::ISR_EXIT) {
        ++ctx_restores_;
    }

    // --- ADC push after the FSM action, so the ISR sees a stable view. ---
    if (adc_valid) {
        if (fifo.push(adc_data)) {
            snap.pushed_this_cycle = true;
        } else {
            snap.dropped_this_cycle = true;
        }
    }

    // --- Edge flags ---
    snap.entered_isr_this_cycle =
        (prev == MeasFsmState::MAIN_LOOP && next == MeasFsmState::ISR_ENTER);
    snap.exited_isr_this_cycle  =
        (prev == MeasFsmState::ISR_EXIT && next == MeasFsmState::MAIN_LOOP);

    // --- Trace ---
    if (prev != next) {
        snap.transition = std::string(measFsmStateName(prev))
                        + " -> " + measFsmStateName(next);
    } else {
        snap.transition = std::string(measFsmStateName(prev));
    }

    // --- Commit ---
    state_ = next;
    ++cycle_;

    snap.ctx_saves           = ctx_saves_;
    snap.ctx_restores        = ctx_restores_;
    snap.isr_entries_handled = entries_handled_;
    snap.fifo_occupancy      = fifo.occupancy();
    snap.fifo_drops          = fifo.stats().drops;

    return snap;
}

// ---------------------------------------------------------------------
// SV emission: measurement FIFO.
// ---------------------------------------------------------------------
std::string emitMeasFifoSV(const MeasFifoConfig& cfg,
                           const std::string& module_prefix)
{
    if (cfg.depth == 0)
        throw std::invalid_argument("emitMeasFifoSV: depth must be > 0");
    if (cfg.entry_bytes == 0)
        throw std::invalid_argument("emitMeasFifoSV: entry_bytes must be > 0");
    if (module_prefix.empty())
        throw std::invalid_argument("emitMeasFifoSV: module_prefix must not be empty");

    const uint32_t DEPTH      = cfg.depth;
    const uint32_t EBITS      = cfg.entry_bytes * 8;
    const uint32_t PTR_BITS   = static_cast<uint32_t>(
        std::ceil(std::log2(static_cast<double>(DEPTH))));
    const uint32_t COUNT_BITS = PTR_BITS + 1;

    std::ostringstream os;
    os << "// ---------------------------------------------------------------------\n";
    os << "// " << module_prefix << "_meas_fifo\n";
    os << "//   " << DEPTH << " entries x " << cfg.entry_bytes
       << " bytes = " << DEPTH * cfg.entry_bytes << " bytes.\n";
    os << "//   Single-clock synchronous read port (registered read data).\n";
    os << "// ---------------------------------------------------------------------\n";
    os << "module " << module_prefix << "_meas_fifo #(\n";
    os << "  parameter int ENTRY_BITS = " << EBITS << "\n";
    os << ") (\n";
    os << "  input  logic                  clk,\n";
    os << "  input  logic                  rst_n,\n";
    os << "  input  logic                  push,\n";
    os << "  input  logic [ENTRY_BITS-1:0] push_data,\n";
    os << "  input  logic                  pop,\n";
    os << "  output logic [ENTRY_BITS-1:0] pop_data,\n";
    os << "  output logic                  empty,\n";
    os << "  output logic                  full,\n";
    os << "  output logic                  overflow,\n";
    os << "  output logic [COUNT_BITS_PLACEHOLDER-1:0] occupancy\n";
    os << ");\n";

    // Replace the placeholder now that we know COUNT_BITS.
    std::string s = os.str();
    const std::string ph = "COUNT_BITS_PLACEHOLDER";
    const std::string val = std::to_string(COUNT_BITS);
    for (std::size_t p = s.find(ph); p != std::string::npos; p = s.find(ph)) {
        s.replace(p, ph.size(), val);
    }
    os.str("");
    os.clear();
    os << s;

    os << "  localparam int DEPTH      = " << DEPTH << ";\n";
    os << "  localparam int PTR_BITS   = " << PTR_BITS << ";\n";
    os << "  localparam int COUNT_BITS = " << COUNT_BITS << ";\n\n";

    os << "  logic [ENTRY_BITS-1:0] mem [0:DEPTH-1];\n";
    os << "  logic [PTR_BITS-1:0]   wr_ptr, rd_ptr;\n";
    os << "  logic [COUNT_BITS-1:0] count;\n\n";

    os << "  logic do_push, do_pop;\n";
    os << "  assign do_push  = push && !full;\n";
    os << "  assign do_pop   = pop  && !empty;\n";
    os << "  assign overflow = push && full;\n\n";

    os << "  always_ff @(posedge clk or negedge rst_n) begin\n";
    os << "    if (!rst_n) begin\n";
    os << "      wr_ptr <= '0;\n";
    os << "      rd_ptr <= '0;\n";
    os << "      count  <= '0;\n";
    os << "    end else begin\n";
    os << "      if (do_push) begin\n";
    os << "        mem[wr_ptr] <= push_data;\n";
    os << "        wr_ptr <= wr_ptr + 1'b1;\n";
    os << "      end\n";
    os << "      if (do_pop) begin\n";
    os << "        rd_ptr <= rd_ptr + 1'b1;\n";
    os << "      end\n";
    os << "      if (do_push && !do_pop)       count <= count + 1'b1;\n";
    os << "      else if (!do_push && do_pop)  count <= count - 1'b1;\n";
    os << "    end\n";
    os << "  end\n\n";

    os << "  assign pop_data  = mem[rd_ptr];\n";
    os << "  assign empty     = (count == '0);\n";
    os << "  assign full      = (count == COUNT_BITS'(DEPTH));\n";
    os << "  assign occupancy = count;\n";
    os << "endmodule\n\n";

    return os.str();
}

// ---------------------------------------------------------------------
// SV emission: ISR FSM.
// ---------------------------------------------------------------------
std::string emitMeasIsrSV(const std::string& module_prefix)
{
    if (module_prefix.empty())
        throw std::invalid_argument("emitMeasIsrSV: module_prefix must not be empty");

    const std::string p = module_prefix;
    std::ostringstream os;

    os << "// ---------------------------------------------------------------------\n";
    os << "// " << p << "_meas_isr\n";
    os << "//   Handles measurement_pending as an asynchronous interrupt request.\n";
    os << "//   Saves context, drains meas_fifo one entry per fetch, restores\n";
    os << "//   context, returns to the main loop.\n";
    os << "// ---------------------------------------------------------------------\n";
    os << "module " << p << "_meas_isr (\n";
    os << "  input  logic       clk,\n";
    os << "  input  logic       rst_n,\n";
    os << "  input  logic       measurement_pending,\n";
    os << "  input  logic       fifo_empty,\n";
    os << "  output logic       fifo_pop,\n";
    os << "  output logic       ctx_save,\n";
    os << "  output logic       ctx_restore,\n";
    os << "  output logic       isr_active,\n";
    os << "  output logic [2:0] state_out\n";
    os << ");\n";

    os << "  localparam logic [2:0] S_MAIN_LOOP   = 3'd0;\n";
    os << "  localparam logic [2:0] S_ISR_ENTER   = 3'd1;\n";
    os << "  localparam logic [2:0] S_ISR_FETCH   = 3'd2;\n";
    os << "  localparam logic [2:0] S_ISR_EXECUTE = 3'd3;\n";
    os << "  localparam logic [2:0] S_ISR_EXIT    = 3'd4;\n\n";

    os << "  logic [2:0] state, next_state;\n\n";

    os << "  always_comb begin\n";
    os << "    next_state = state;\n";
    os << "    case (state)\n";
    os << "      S_MAIN_LOOP:   next_state = measurement_pending ? S_ISR_ENTER : S_MAIN_LOOP;\n";
    os << "      S_ISR_ENTER:   next_state = S_ISR_FETCH;\n";
    os << "      S_ISR_FETCH:   next_state = fifo_empty ? S_ISR_EXIT : S_ISR_EXECUTE;\n";
    os << "      S_ISR_EXECUTE: next_state = S_ISR_FETCH;\n";
    os << "      S_ISR_EXIT:    next_state = S_MAIN_LOOP;\n";
    os << "      default:       next_state = S_MAIN_LOOP;\n";
    os << "    endcase\n";
    os << "  end\n\n";

    os << "  always_ff @(posedge clk or negedge rst_n) begin\n";
    os << "    if (!rst_n) state <= S_MAIN_LOOP;\n";
    os << "    else        state <= next_state;\n";
    os << "  end\n\n";

    os << "  assign fifo_pop    = (state == S_ISR_FETCH) && !fifo_empty;\n";
    os << "  assign ctx_save    = (state == S_ISR_ENTER);\n";
    os << "  assign ctx_restore = (state == S_ISR_EXIT);\n";
    os << "  assign isr_active  = (state != S_MAIN_LOOP);\n";
    os << "  assign state_out   = state;\n";
    os << "endmodule\n\n";

    return os.str();
}

} // namespace chronosynth::measurement
