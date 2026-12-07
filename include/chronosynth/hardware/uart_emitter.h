#ifndef CHRONOSYNTH_HARDWARE_UART_EMITTER_H
#define CHRONOSYNTH_HARDWARE_UART_EMITTER_H

#include <cstdint>
#include <string>

namespace chronosynth::hardware {

// ---------------------------------------------------------------------
// Task 55 — synthesizable UART TX / RX in SystemVerilog.
//
// 8N1 framing, 16× oversampling on the RX side, standard baud divisor
// on the TX side.  Both modules are self-contained (no submodules, no
// vendor primitives) and Yosys-synthesizable in isolation.
//
// The emitted module names default to "uart_tx" / "uart_rx"; callers
// that emit several copies can pass a prefix to disambiguate.
// ---------------------------------------------------------------------

// clk_hz / baud must be > 0 and clk_hz / baud must fit in 32 bits.
std::string emitUartTxSV(uint64_t clk_hz,
                         uint64_t baud,
                         const std::string& module_name = "uart_tx");

std::string emitUartRxSV(uint64_t clk_hz,
                         uint64_t baud,
                         const std::string& module_name = "uart_rx");

} // namespace chronosynth::hardware

#endif
