#include "chronosynth/hardware/uart_emitter.h"

#include <cmath>
#include <sstream>
#include <stdexcept>

namespace chronosynth::hardware {

namespace {

uint64_t tx_divisor(uint64_t clk_hz, uint64_t baud) {
    if (clk_hz == 0) throw std::invalid_argument("uart: clk_hz must be > 0");
    if (baud   == 0) throw std::invalid_argument("uart: baud must be > 0");
    const uint64_t d = clk_hz / baud;
    if (d == 0)
        throw std::invalid_argument("uart: clk_hz / baud must be >= 1");
    return d;
}

// RX oversampling factor is fixed at 16 — standard for 8N1 receivers.
// The bit-period counter therefore counts 16 ticks per bit.
uint64_t rx_sample_divisor(uint64_t clk_hz, uint64_t baud) {
    return tx_divisor(clk_hz, baud) / 16;
}

} // namespace

std::string emitUartTxSV(uint64_t clk_hz, uint64_t baud,
                         const std::string& module_name)
{
    const uint64_t div = tx_divisor(clk_hz, baud);

    std::ostringstream os;
    os << "// Auto-generated uart_tx.  " << clk_hz << " Hz clock, "
       << baud << " baud -> divisor " << div << "\n";
    os << "module " << module_name << " #(\n";
    os << "  parameter int unsigned CLK_HZ   = " << clk_hz << ",\n";
    os << "  parameter int unsigned BAUD     = " << baud   << ",\n";
    os << "  parameter int unsigned DIVISOR  = " << div    << "\n";
    os << ") (\n";
    os << "  input  logic       clk,\n";
    os << "  input  logic       rst_n,\n";
    os << "  input  logic [7:0] data_in,\n";
    os << "  input  logic       start,       // pulse high for 1 cycle\n";
    os << "  output logic       tx_pin,      // idle high\n";
    os << "  output logic       busy\n";
    os << ");\n\n";
    os << "  typedef enum logic [1:0] {\n";
    os << "    TX_IDLE, TX_START, TX_DATA, TX_STOP\n";
    os << "  } tx_state_t;\n\n";
    os << "  tx_state_t   state;\n";
    os << "  logic [7:0]  shift;\n";
    os << "  logic [3:0]  bit_idx;\n";
    os << "  logic [31:0] cycle_cnt;\n\n";
    os << "  assign busy   = (state != TX_IDLE);\n";
    os << "  assign tx_pin = (state == TX_IDLE)     ? 1'b1\n";
    os << "                : (state == TX_START)    ? 1'b0\n";
    os << "                : (state == TX_DATA)     ? shift[0]\n";
    os << "                :                          1'b1;   // TX_STOP\n\n";
    os << "  always_ff @(posedge clk or negedge rst_n) begin\n";
    os << "    if (!rst_n) begin\n";
    os << "      state     <= TX_IDLE;\n";
    os << "      shift     <= 8'd0;\n";
    os << "      bit_idx   <= 4'd0;\n";
    os << "      cycle_cnt <= 32'd0;\n";
    os << "    end else begin\n";
    os << "      case (state)\n";
    os << "        TX_IDLE: begin\n";
    os << "          cycle_cnt <= 32'd0;\n";
    os << "          if (start) begin\n";
    os << "            shift   <= data_in;\n";
    os << "            bit_idx <= 4'd0;\n";
    os << "            state   <= TX_START;\n";
    os << "          end\n";
    os << "        end\n";
    os << "        TX_START, TX_DATA, TX_STOP: begin\n";
    os << "          if (cycle_cnt == DIVISOR - 1) begin\n";
    os << "            cycle_cnt <= 32'd0;\n";
    os << "            if (state == TX_START) begin\n";
    os << "              state <= TX_DATA;\n";
    os << "            end else if (state == TX_DATA) begin\n";
    os << "              if (bit_idx == 4'd7) begin\n";
    os << "                state <= TX_STOP;\n";
    os << "              end else begin\n";
    os << "                bit_idx <= bit_idx + 4'd1;\n";
    os << "                shift   <= {1'b0, shift[7:1]};\n";
    os << "              end\n";
    os << "            end else begin\n";
    os << "              state <= TX_IDLE;   // TX_STOP done\n";
    os << "            end\n";
    os << "          end else begin\n";
    os << "            cycle_cnt <= cycle_cnt + 32'd1;\n";
    os << "          end\n";
    os << "        end\n";
    os << "        default: state <= TX_IDLE;\n";
    os << "      endcase\n";
    os << "    end\n";
    os << "  end\n";
    os << "endmodule\n";
    return os.str();
}

std::string emitUartRxSV(uint64_t clk_hz, uint64_t baud,
                         const std::string& module_name)
{
    const uint64_t div16 = rx_sample_divisor(clk_hz, baud);
    // If clk_hz/baud is small, div16 can round down to 0 → guard.
    const uint64_t safe_div16 = (div16 == 0 ? 1 : div16);

    std::ostringstream os;
    os << "// Auto-generated uart_rx.  " << clk_hz << " Hz clock, "
       << baud << " baud -> sample divisor " << safe_div16
       << " (16x oversampling)\n";
    os << "module " << module_name << " #(\n";
    os << "  parameter int unsigned CLK_HZ       = " << clk_hz << ",\n";
    os << "  parameter int unsigned BAUD         = " << baud   << ",\n";
    os << "  parameter int unsigned SAMPLE_DIV   = " << safe_div16 << "\n";
    os << ") (\n";
    os << "  input  logic       clk,\n";
    os << "  input  logic       rst_n,\n";
    os << "  input  logic       rx_pin,\n";
    os << "  output logic [7:0] data_out,\n";
    os << "  output logic       data_valid,  // 1-cycle pulse\n";
    os << "  output logic       busy         // 1 while a frame is in flight\n";
    os << ");\n\n";
    os << "  typedef enum logic [2:0] {\n";
    os << "    RX_IDLE, RX_START, RX_SAMPLE, RX_STOP\n";
    os << "  } rx_state_t;\n\n";
    os << "  rx_state_t    state;\n";
    os << "  logic [7:0]   shift;\n";
    os << "  logic [3:0]   bit_idx;\n";
    os << "  logic [3:0]   sample_cnt;    // 0..15 within a bit period\n";
    os << "  logic [31:0]  cycle_cnt;\n";
    os << "  logic         rx_sync1, rx_sync2;   // 2-FF synchronizer\n\n";
    os << "  always_ff @(posedge clk) begin\n";
    os << "    rx_sync1 <= rx_pin;\n";
    os << "    rx_sync2 <= rx_sync1;\n";
    os << "  end\n\n";
    os << "  assign busy = (state != RX_IDLE);\n\n";
    os << "  always_ff @(posedge clk or negedge rst_n) begin\n";
    os << "    if (!rst_n) begin\n";
    os << "      state      <= RX_IDLE;\n";
    os << "      shift      <= 8'd0;\n";
    os << "      bit_idx    <= 4'd0;\n";
    os << "      sample_cnt <= 4'd0;\n";
    os << "      cycle_cnt  <= 32'd0;\n";
    os << "      data_out   <= 8'd0;\n";
    os << "      data_valid <= 1'b0;\n";
    os << "    end else begin\n";
    os << "      data_valid <= 1'b0;\n";
    os << "      case (state)\n";
    os << "        RX_IDLE: begin\n";
    os << "          cycle_cnt  <= 32'd0;\n";
    os << "          sample_cnt <= 4'd0;\n";
    os << "          bit_idx    <= 4'd0;\n";
    os << "          if (!rx_sync2) state <= RX_START;   // falling edge\n";
    os << "        end\n";
    os << "        RX_START: begin\n";
    os << "          // Wait half a bit period from the observed start edge,\n";
    os << "          // then check that we are still low (real start bit).\n";
    os << "          if (cycle_cnt == (SAMPLE_DIV * 8) - 1) begin\n";
    os << "            cycle_cnt <= 32'd0;\n";
    os << "            if (!rx_sync2) state <= RX_SAMPLE;\n";
    os << "            else           state <= RX_IDLE;   // glitch\n";
    os << "          end else begin\n";
    os << "            cycle_cnt <= cycle_cnt + 32'd1;\n";
    os << "          end\n";
    os << "        end\n";
    os << "        RX_SAMPLE: begin\n";
    os << "          // Sample at the centre of each bit.\n";
    os << "          if (cycle_cnt == SAMPLE_DIV - 1) begin\n";
    os << "            cycle_cnt  <= 32'd0;\n";
    os << "            shift      <= {rx_sync2, shift[7:1]};\n";
    os << "            if (bit_idx == 4'd7) begin\n";
    os << "              state   <= RX_STOP;\n";
    os << "              bit_idx <= 4'd0;\n";
    os << "            end else begin\n";
    os << "              bit_idx <= bit_idx + 4'd1;\n";
    os << "            end\n";
    os << "          end else begin\n";
    os << "            cycle_cnt <= cycle_cnt + 32'd1;\n";
    os << "          end\n";
    os << "        end\n";
    os << "        RX_STOP: begin\n";
    os << "          if (cycle_cnt == SAMPLE_DIV - 1) begin\n";
    os << "            cycle_cnt  <= 32'd0;\n";
    os << "            data_out   <= shift;\n";
    os << "            data_valid <= 1'b1;\n";
    os << "            state      <= RX_IDLE;\n";
    os << "          end else begin\n";
    os << "            cycle_cnt <= cycle_cnt + 32'd1;\n";
    os << "          end\n";
    os << "        end\n";
    os << "        default: state <= RX_IDLE;\n";
    os << "      endcase\n";
    os << "    end\n";
    os << "  end\n";
    os << "endmodule\n";
    return os.str();
}

} // namespace chronosynth::hardware
