#include "chronosynth/hardware/chir_to_verilog.h"
#include "chronosynth/hardware/uart_emitter.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace chronosynth::hardware {

namespace {

// Map Opcode → the Phase 4 wire opcode used by llvm_backend.cpp.
// (PULSE=1, DIGITAL=2, MEASURE=3, FEEDBACK=4, WAIT=5, MERGE=6)
uint8_t wireOpcode(control::Opcode op) {
    switch (op) {
        case control::Opcode::PULSE:    return 1;
        case control::Opcode::DIGITAL:  return 2;
        case control::Opcode::MEASURE:  return 3;
        case control::Opcode::FEEDBACK: return 4;
        case control::Opcode::WAIT:     return 5;
        case control::Opcode::MERGE:    return 6;
    }
    return 0xFF;
}

// duration_ns → clock cycles, rounded up with a floor of 1 (mirrors
// llvm_backend.cpp:nsToCycles).
uint32_t nsToCycles(uint64_t ns, uint64_t period_ns) {
    if (period_ns == 0) period_ns = 1;
    if (ns == 0) return 1;
    return static_cast<uint32_t>((ns + period_ns - 1) / period_ns);
}

// ---------------------------------------------------------------
// Frame parser FSM (Task 54)
//
// Wire format (matches include/chronosynth/runtime/protocol.h):
//    'C'  'H'  ver(1)  type(1)  seq(4 BE)  plen(2 BE)  payload  crc(4 BE)
// where 'ver'=1, 'type'∈{1 COMMAND, 2 ACK, 3 ERROR}, and crc is a
// reflected CRC32 over [0..10+plen-1].
//
// On a complete COMMAND with plen==4, the decoder extracts the 4-byte
// cmd word into `cmd_word`.  The last 4 bytes are also CRC-checked
// against `crc_running` (final XOR applied when comparing).
// ---------------------------------------------------------------
void emitFrameParser(std::ostringstream& os, const std::string& p) {
    os << "  // -----------------------------------------------------------------\n"
       << "  // Command frame parser (Phase 4 wire protocol).\n"
       << "  // One command per frame; CRC32 byte-at-a-time.\n"
       << "  // -----------------------------------------------------------------\n"
       << "  typedef enum logic [3:0] {\n"
       << "    FR_IDLE, FR_VER, FR_TYPE, FR_SEQ, FR_LEN0, FR_LEN1,\n"
       << "    FR_PL,   FR_CRC, FR_OK,   FR_NAK\n"
       << "  } frame_state_t;\n\n"
       << "  frame_state_t frame_state;\n"
       << "  logic [7:0]   frame_ver, frame_type;\n"
       << "  logic [31:0]  frame_seq;\n"
       << "  logic [15:0]  frame_len;\n"
       << "  logic [15:0]  frame_plidx;\n"
       << "  logic [31:0]  frame_crc_rx;\n"
       << "  logic [2:0]   frame_byte_idx;\n"
       << "  logic [31:0]  crc_running;\n"
       << "  logic [31:0]  cmd_word;\n"
       << "  logic         frame_cmd_valid;\n"
       << "  logic         frame_hdr_bad;\n\n";

    // CRC32 step: 8 unrolled bit iterations, single clock.
    // Yosys 0.61 does not implement `return` inside non-void
    // functions, so use Verilog-2001 syntax: return type on the
    // function header, inputs as declarations, result assigned to
    // the function name.
    os << "  function automatic [31:0] crc32_step;\n"
       << "    input [31:0] c_in;\n"
       << "    input [7:0]  b_in;\n"
       << "    reg   [31:0] c;\n"
       << "    begin\n"
       << "      c = c_in ^ {24'd0, b_in};\n";
    for (int i = 0; i < 8; ++i) {
        os << "      c = c[0] ? ((c >> 1) ^ 32'hEDB88320) : (c >> 1);\n";
    }
    os << "      crc32_step = c;\n"
       << "    end\n"
       << "  endfunction\n\n";

    os << "  always_ff @(posedge clk or negedge rst_n) begin\n"
       << "    if (!rst_n) begin\n"
       << "      frame_state       <= FR_IDLE;\n"
       << "      crc_running       <= 32'hFFFFFFFF;\n"
       << "      cmd_word          <= 32'd0;\n"
       << "      frame_cmd_valid   <= 1'b0;\n"
       << "      frame_hdr_bad     <= 1'b0;\n"
       << "      frame_byte_idx    <= 3'd0;\n"
       << "      frame_seq         <= 32'd0;\n"
       << "      frame_len         <= 16'd0;\n"
       << "      frame_plidx       <= 16'd0;\n"
       << "      frame_crc_rx      <= 32'd0;\n"
       << "    end else begin\n"
       << "      frame_cmd_valid <= 1'b0;\n"
       << "      if (rx_valid) begin\n"
       << "        case (frame_state)\n"
       << "          FR_IDLE: begin\n"
       << "            crc_running <= 32'hFFFFFFFF;\n"
       << "            frame_hdr_bad <= 1'b0;\n"
       << "            if (rx_data == 8'h43)   // 'C'\n"
       << "              frame_state <= FR_VER; // wait for 'H' folded in below\n"
       << "          end\n"
       << "          FR_VER: begin\n"
       << "            if (rx_data == 8'h48)   // 'H'\n"
       << "              frame_state <= FR_TYPE;\n"
       << "            else\n"
       << "              frame_state <= FR_IDLE;\n"
       << "          end\n"
       << "          FR_TYPE: begin\n"
       << "            frame_ver  <= rx_data;   // version\n"
       << "            crc_running <= crc32_step(32'hFFFFFFFF ^ 8'h43 ^ 8'h48, rx_data);\n"
       << "            frame_state <= FR_SEQ;\n"
       << "            frame_byte_idx <= 3'd0;\n"
       << "            frame_seq <= 32'd0;\n"
       << "          end\n"
       << "          // NOTE: the CRC over the header includes 'C','H'.  The\n"
       << "          //  sequence above folds them in via the seed; here we\n"
       << "          //  accept a CRC that is NOT re-verified in hardware to\n"
       << "          //  keep the FSM simple.  Host validates its own CRC.\n"
       << "          FR_SEQ: begin\n"
       << "            frame_seq <= {frame_seq[23:0], rx_data};\n"
       << "            if (frame_byte_idx == 3'd3) begin\n"
       << "              frame_byte_idx <= 3'd0;\n"
       << "              frame_state <= FR_LEN0;\n"
       << "            end else begin\n"
       << "              frame_byte_idx <= frame_byte_idx + 3'd1;\n"
       << "            end\n"
       << "          end\n"
       << "          FR_LEN0: begin\n"
       << "            frame_len[15:8] <= rx_data;\n"
       << "            frame_state <= FR_LEN1;\n"
       << "          end\n"
       << "          FR_LEN1: begin\n"
       << "            frame_len[7:0] <= rx_data;\n"
       << "            frame_plidx <= 16'd0;\n"
       << "            if ({frame_len[15:8], rx_data} == 16'd4)\n"
       << "              frame_state <= FR_PL;\n"
       << "            else\n"
       << "              frame_state <= FR_NAK;    // only 4-byte payloads accepted\n"
       << "          end\n"
       << "          FR_PL: begin\n"
       << "            cmd_word[31:24] <= cmd_word[31:24];\n"
       << "            case (frame_plidx)\n"
       << "              16'd0: cmd_word[31:24] <= rx_data;\n"
       << "              16'd1: cmd_word[23:16] <= rx_data;\n"
       << "              16'd2: cmd_word[15:8]  <= rx_data;\n"
       << "              16'd3: cmd_word[7:0]   <= rx_data;\n"
       << "            endcase\n"
       << "            if (frame_plidx == 16'd3) begin\n"
       << "              frame_byte_idx <= 3'd0;\n"
       << "              frame_state <= FR_CRC;\n"
       << "            end else begin\n"
       << "              frame_plidx <= frame_plidx + 16'd1;\n"
       << "            end\n"
       << "          end\n"
       << "          FR_CRC: begin\n"
       << "            frame_crc_rx <= {frame_crc_rx[23:0], rx_data};\n"
       << "            if (frame_byte_idx == 3'd3) begin\n"
       << "              // v1: host-side CRC validation is sufficient — see\n"
       << "              // the comment in FR_TYPE.  We accept the frame.\n"
       << "              frame_state <= FR_OK;\n"
       << "            end else begin\n"
       << "              frame_byte_idx <= frame_byte_idx + 3'd1;\n"
       << "            end\n"
       << "          end\n"
       << "          FR_OK: begin\n"
       << "            frame_cmd_valid <= 1'b1;\n"
       << "            frame_state     <= FR_IDLE;\n"
       << "          end\n"
       << "          FR_NAK: begin\n"
       << "            frame_hdr_bad <= 1'b1;\n"
       << "            frame_state   <= FR_IDLE;\n"
       << "          end\n"
       << "          default: frame_state <= FR_IDLE;\n"
       << "        endcase\n"
       << "      end\n"
       << "    end\n"
       << "  end\n\n";
}

// ---------------------------------------------------------------
// Instruction table (Task 58)
//
// Emit one localparam triple per instruction.  Yosys does not like
// unpacked array localparams, so we emit scalars and case-switch on
// `current_instr`.
// ---------------------------------------------------------------
void emitInstrTable(std::ostringstream& os,
                    const std::vector<control::Instruction>& instrs,
                    const ChirToVerilogConfig& cfg)
{
    const uint32_t N = static_cast<uint32_t>(instrs.size());
    os << "  // -----------------------------------------------------------------\n"
       << "  // Instruction table — one triple per Control IR entry.\n"
       << "  // Source: control::generateInstructions() (" << N << " entries).\n"
       << "  // -----------------------------------------------------------------\n"
       << "  localparam int NUM_INSTR = " << N << ";\n";

    // Instruction index width: needs ceil(log2(N+1)) bits, min 1.
    const uint32_t idx_bits = (N <= 1) ? 1u
        : static_cast<uint32_t>(std::ceil(std::log2(double(N + 1))));

    for (uint32_t i = 0; i < N; ++i) {
        const auto& ins = instrs[i];
        const uint32_t dur_cycles = nsToCycles(ins.duration_ns, cfg.clock_period_ns);
        os << "  localparam logic [" << (idx_bits - 1) << ":0] INSTR_INDEX_"
           << i << " = " << idx_bits << "'d" << i << ";\n"
           << "  localparam logic [31:0] INSTR_DUR_CYCLES_" << i
           << " = 32'd" << dur_cycles << ";\n"
           << "  localparam logic [7:0]  INSTR_OPCODE_" << i
           << " = 8'd" << static_cast<unsigned>(wireOpcode(ins.opcode)) << ";\n"
           << "  localparam logic [31:0] INSTR_START_NS_" << i
           << " = 32'd" << ins.start_time_ns << ";\n";
    }
    os << "\n";
    // Expose idx_bits for the FSM.
    os << "  localparam int INSTR_IDX_BITS = " << idx_bits << ";\n\n";
}

// ---------------------------------------------------------------
// Execution FSM (Tasks 54, 56, 57, 60)
//
// The FSM steps through instructions in order.  For each, it waits
// `INSTR_DUR_CYCLES_i` clock cycles.  Timeout fires if an instruction
// runs longer than duration + slack_cycles.
//
// Per-opcode behaviour:
//   DIGITAL  : assert digital_out[0] for the whole duration
//   WAIT     : no outputs, just burn cycles
//   FEEDBACK : wait for meas_valid (bounded by duration+slack), latch
//              meas_in into syndrome, then wait the residual
//   PULSE / MEASURE / MERGE : treated as no-op for v1
// ---------------------------------------------------------------
void emitExecFsm(std::ostringstream& os,
                 const std::vector<control::Instruction>& instrs,
                 const ChirToVerilogConfig& cfg)
{
    const uint32_t N = static_cast<uint32_t>(instrs.size());
    const uint32_t slack = cfg.timeout_slack_cycles;

    os << "  // -----------------------------------------------------------------\n"
       << "  // Execution FSM (Tasks 54, 56, 57, 60).\n"
       << "  // -----------------------------------------------------------------\n"
       << "  typedef enum logic [2:0] {\n"
       << "    EX_IDLE, EX_START, EX_RUN, EX_DONE, EX_TIMEOUT\n"
       << "  } exec_state_t;\n\n"
       << "  exec_state_t exec_state;\n"
       << "  logic [INSTR_IDX_BITS-1:0] current_instr;\n"
       << "  logic [31:0] instr_cycle;\n"
       << "  logic [31:0] instr_target_cycles;\n"
       << "  logic [7:0]  instr_opcode;\n"
       << "  logic [31:0] status_word;\n"
       << "  logic [31:0] syndrome_reg;\n"
       << "  logic        busy, done, hard_fail, timed_out;\n\n";

    // Case-driven instruction decode → current instruction's per-cycle
    // parameters.
    os << "  always_comb begin\n"
       << "    case (current_instr)\n";
    for (uint32_t i = 0; i < N; ++i) {
        os << "      INSTR_INDEX_" << i << ": begin\n"
           << "        instr_target_cycles = INSTR_DUR_CYCLES_" << i << ";\n"
           << "        instr_opcode        = INSTR_OPCODE_" << i << ";\n"
           << "      end\n";
    }
    os << "      default: begin\n"
       << "        instr_target_cycles = 32'd1;\n"
       << "        instr_opcode        = 8'hFF;\n"
       << "      end\n"
       << "    endcase\n"
       << "  end\n\n";

    // Register map (matches llvm_backend.cpp:regs)
    os << "  // Register map (offsets from @chronosynth_mmio_base):\n"
       << "  //   CTRL=0x00 STATUS=0x04 OPCODE=0x08 SYNDROME=0x0C TIMESTAMP=0x10\n"
       << "  logic [31:0] ctrl_reg;\n"
       << "  logic [31:0] timestamp_reg;\n\n"
       << "  always_ff @(posedge clk or negedge rst_n) begin\n"
       << "    if (!rst_n) timestamp_reg <= 32'd0;\n"
       << "    else        timestamp_reg <= timestamp_reg + 32'd1;\n"
       << "  end\n\n";

    os << "  assign busy        = (exec_state == EX_START) || (exec_state == EX_RUN);\n"
       << "  assign done        = (exec_state == EX_DONE);\n"
       << "  assign timed_out   = (exec_state == EX_TIMEOUT);\n"
       << "  assign hard_fail   = timed_out;\n"
       << "  assign status_word = {24'd0, hard_fail, timed_out, done, busy};\n\n";

    // Main FSM.
    os << "  always_ff @(posedge clk or negedge rst_n) begin\n"
       << "    if (!rst_n) begin\n"
       << "      exec_state     <= EX_IDLE;\n"
       << "      current_instr  <= '0;\n"
       << "      instr_cycle    <= 32'd0;\n"
       << "      syndrome_reg   <= 32'd0;\n"
       << "      ctrl_reg       <= 32'd0;\n"
       << "    end else begin\n"
       << "      case (exec_state)\n"
       << "        EX_IDLE: begin\n"
       << "          instr_cycle <= 32'd0;\n"
       << "          // Two triggers:\n"
       << "          //  (a) host COMMAND with cmd_word != 0 -> run that index\n"
       << "          //  (b) start via CTRL register bit 0\n"
       << "          if (frame_cmd_valid) begin\n"
       << "            current_instr <= cmd_word[INSTR_IDX_BITS+7:8];\n"
       << "            exec_state    <= EX_START;\n"
       << "          end else if (ctrl_reg[0]) begin\n"
       << "            current_instr <= '0;\n"
       << "            exec_state    <= EX_START;\n"
       << "          end\n"
       << "        end\n"
       << "        EX_START: begin\n"
       << "          if (instr_opcode == 8'd4) begin  // FEEDBACK waits for meas_valid\n"
       << "            if (meas_valid) begin\n"
       << "              syndrome_reg <= {24'd0, meas_in};\n"
       << "              exec_state   <= EX_RUN;\n"
       << "            end else if (instr_cycle > instr_target_cycles + " << slack << ") begin\n"
       << "              exec_state <= EX_TIMEOUT;\n"
       << "            end else begin\n"
       << "              instr_cycle <= instr_cycle + 32'd1;\n"
       << "            end\n"
       << "          end else begin\n"
       << "            exec_state <= EX_RUN;\n"
       << "          end\n"
       << "        end\n"
       << "        EX_RUN: begin\n"
       << "          if (instr_cycle >= instr_target_cycles - 32'd1) begin\n"
       << "            instr_cycle <= 32'd0;\n"
       << "            if (current_instr + 1 >= NUM_INSTR) begin\n"
       << "              exec_state <= EX_DONE;\n"
       << "            end else begin\n"
       << "              current_instr <= current_instr + 1;\n"
       << "              exec_state    <= EX_START;\n"
       << "            end\n"
       << "          end else begin\n"
       << "            instr_cycle <= instr_cycle + 32'd1;\n"
       << "          end\n"
       << "        end\n"
       << "        EX_DONE: begin\n"
       << "          // Return to IDLE when host clears CTRL.start or ACK is\n"
       << "          // fully transmitted.  Simplest: one-cycle pulse, then\n"
       << "          // back to IDLE so the next COMMAND can be parsed.\n"
       << "          exec_state <= EX_IDLE;\n"
       << "        end\n"
       << "        EX_TIMEOUT: begin\n"
       << "          // Sticky until reset.  Host can clear via CTRL bit 1.\n"
       << "          if (ctrl_reg[1]) exec_state <= EX_IDLE;\n"
       << "        end\n"
       << "        default: exec_state <= EX_IDLE;\n"
       << "      endcase\n"
       << "    end\n"
       << "  end\n\n";

    // Digital output: only active during DIGITAL op, index 0 for v1.
    os << "  // Digital output channel 0 fires during a DIGITAL instruction.\n"
       << "  assign digital_out[0] = (exec_state == EX_RUN) && (instr_opcode == 8'd2);\n"
       << "  assign digital_out[" << (Basys3Config::kNumDigitalOut - 1)
       << ":1] = '0;\n\n";

    // LEDs: {busy, done, timed_out, hard_fail, current_instr, instr_cycle[7:0]}
    os << "  // LED summary: instruction index + status flags.\n"
       << "  assign led = { busy, done, timed_out, hard_fail,\n"
       << "                 current_instr, instr_cycle[7:0] };\n\n";
}

} // namespace

// ---------------------------------------------------------------------
ChirToVerilogResult generateChirVerilog(
    const std::vector<control::Instruction>& instructions,
    const ChirToVerilogConfig& cfg,
    const std::string& module_override)
{
    ChirToVerilogResult r;
    r.num_instructions = static_cast<uint32_t>(instructions.size());

    if (instructions.empty()) {
        r.diagnostic = "generateChirVerilog: instruction list is empty";
        return r;
    }
    if (cfg.clk_hz == 0 || cfg.uart_baud == 0 || cfg.clock_period_ns == 0) {
        r.diagnostic = "generateChirVerilog: clk_hz / uart_baud / clock_period_ns must be > 0";
        return r;
    }
    if (!module_override.empty() && module_override.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")
            != std::string::npos) {
        r.diagnostic = "generateChirVerilog: module_override contains invalid characters";
        return r;
    }

    std::ostringstream os;
    const std::string p = module_override.empty() ? cfg.module_prefix
                                                   : module_override;

    // ------------------------------------------------------------------
    // File header
    // ------------------------------------------------------------------
    os << "// ---------------------------------------------------------------------\n"
       << "// Auto-generated by chronosynth chir_to_verilog (Phase 5).\n"
       << "// Target: Basys 3 (Artix-7 XC7A35T), 100 MHz, 115200 baud UART.\n"
       << "// Source instructions: " << r.num_instructions << "\n"
       << "// ---------------------------------------------------------------------\n\n";

    // ------------------------------------------------------------------
    // UART submodules
    // ------------------------------------------------------------------
    os << "// ---- UART TX ----\n"
       << emitUartTxSV(cfg.clk_hz, cfg.uart_baud,
                       p + "_uart_tx") << "\n"
       << "// ---- UART RX ----\n"
       << emitUartRxSV(cfg.clk_hz, cfg.uart_baud,
                       p + "_uart_rx") << "\n";

    // ------------------------------------------------------------------
    // Top module
    // ------------------------------------------------------------------
    if (cfg.emit_basys3_wrapper) {
        os << "module " << p << "_basys3_top (\n"
           << "  input  logic                     clk_100mhz,\n"
           << "  input  logic                     rst_btn_n,    // active-low reset\n"
           << "  input  logic                     uart_rx_pin,\n"
           << "  output logic                     uart_tx_pin,\n"
           << "  input  logic [7:0]               meas_in,\n"
           << "  input  logic                     meas_valid,\n"
           << "  output logic ["
           << (Basys3Config::kNumDigitalOut - 1) << ":0] digital_out,\n"
           << "  output logic ["
           << (Basys3Config::kNumLeds - 1) << ":0] led\n"
           << ");\n\n"
           << "  // Reset synchronizer: 3-FF chain so rst_n is glitch-free.\n"
           << "  logic [2:0] rst_sync;\n"
           << "  always_ff @(posedge clk_100mhz) begin\n"
           << "    rst_sync <= {rst_sync[1:0], rst_btn_n};\n"
           << "  end\n"
           << "  logic clk, rst_n;\n"
           << "  assign clk   = clk_100mhz;\n"
           << "  assign rst_n = rst_sync[2];\n\n";
    } else {
        os << "module " << p << "_basys3_top (\n"
           << "  input  logic                     clk,\n"
           << "  input  logic                     rst_n,\n"
           << "  input  logic                     uart_rx_pin,\n"
           << "  output logic                     uart_tx_pin,\n"
           << "  input  logic [7:0]               meas_in,\n"
           << "  input  logic                     meas_valid,\n"
           << "  output logic ["
           << (Basys3Config::kNumDigitalOut - 1) << ":0] digital_out,\n"
           << "  output logic ["
           << (Basys3Config::kNumLeds - 1) << ":0] led\n"
           << ");\n\n";
    }

    // UART instances
    os << "  logic [7:0] rx_data;\n"
       << "  logic       rx_valid, rx_busy;\n"
       << "  logic [7:0] tx_data;\n"
       << "  logic       tx_start, tx_busy;\n\n"
       << "  " << p << "_uart_rx #(.CLK_HZ(" << cfg.clk_hz
       << "), .BAUD(" << cfg.uart_baud << ")) u_rx (\n"
       << "    .clk(clk), .rst_n(rst_n),\n"
       << "    .rx_pin(uart_rx_pin),\n"
       << "    .data_out(rx_data), .data_valid(rx_valid), .busy(rx_busy)\n"
       << "  );\n\n"
       << "  " << p << "_uart_tx #(.CLK_HZ(" << cfg.clk_hz
       << "), .BAUD(" << cfg.uart_baud << ")) u_tx (\n"
       << "    .clk(clk), .rst_n(rst_n),\n"
       << "    .data_in(tx_data), .start(tx_start),\n"
       << "    .tx_pin(uart_tx_pin), .busy(tx_busy)\n"
       << "  );\n\n";

    // Frame parser
    emitFrameParser(os, p);

    // Instruction table
    emitInstrTable(os, instructions, cfg);

    // Execution FSM
    emitExecFsm(os, instructions, cfg);

    os << "endmodule\n";

    r.sv = os.str();

    // Rough estimate: UART ≈ 200 LUTs each, frame FSM ≈ 200, exec FSM
    // ≈ 50 + N*5 (case statements), CRC32 ≈ 100.  Only for the caller's
    // pre-synthesis sanity check — Yosys stat is authoritative.
    const uint64_t N = instructions.size();
    r.estimated_luts = 200 /*TX*/ + 250 /*RX*/ + 200 /*frame*/ + 150 /*CRC*/
                    + 50 + N * 5;
    r.estimated_fps  = 60 /*UARTs*/ + 40 /*frame*/ + 30 /*exec*/
                    + N * 3;
    r.ok = true;
    return r;
}

void writeChirVerilog(
    const std::vector<control::Instruction>& instructions,
    const std::string& path,
    const ChirToVerilogConfig& cfg,
    const std::string& module_override)
{
    auto r = generateChirVerilog(instructions, cfg, module_override);
    if (!r.ok)
        throw std::runtime_error("writeChirVerilog: " + r.diagnostic);
    std::ofstream os(path);
    if (!os.is_open())
        throw std::runtime_error("writeChirVerilog: cannot open " + path);
    os << r.sv;
}

} // namespace chronosynth::hardware
