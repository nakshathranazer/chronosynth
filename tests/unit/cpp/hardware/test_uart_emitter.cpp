#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "chronosynth/hardware/uart_emitter.h"

#ifndef YOSYS_BINARY_PATH
#error "YOSYS_BINARY_PATH must be defined by CMake"
#endif

using namespace chronosynth::hardware;

static bool runYosys(const std::string& sv_path, const std::string& top,
                     const std::string& tag)
{
    const std::string ys  = "/tmp/uart_" + tag + ".ys";
    const std::string log = "/tmp/uart_" + tag + ".log";
    { std::ofstream f(ys);
      f << "read_verilog -sv " << sv_path << "\n"
        << "hierarchy -top " << top << "\n"
        << "proc\nopt\ncheck\n"; }
    const std::string cmd = std::string(YOSYS_BINARY_PATH) + " -s " + ys
                          + " > " + log + " 2>&1";
    if (std::system(cmd.c_str()) != 0) {
        std::ifstream lf(log);
        std::fprintf(stderr, "[%s] Yosys failed:\n%s\n", tag.c_str(),
                     std::string((std::istreambuf_iterator<char>(lf)),
                                 std::istreambuf_iterator<char>()).c_str());
        return false;
    }
    return true;
}

int main() {
    std::puts("=== Task 55: UART TX/RX SystemVerilog emitter ===");

    // 1. TX at 100 MHz / 115200 baud → divisor 868.
    auto tx = emitUartTxSV(100'000'000ULL, 115200ULL);
    assert(tx.find("module uart_tx") != std::string::npos);
    assert(tx.find("DIVISOR  = 868") != std::string::npos);
    assert(tx.find("TX_IDLE") != std::string::npos);
    assert(tx.find("tx_pin = (state == TX_IDLE)") != std::string::npos);
    { std::ofstream f("/tmp/uart_tx.sv"); f << tx; }
    assert(runYosys("/tmp/uart_tx.sv", "uart_tx", "tx"));
    std::puts("[OK] TX emits and Yosys-synthesizes");

    // 2. RX at 100 MHz / 115200 baud → sample divisor 868/16 = 54.
    auto rx = emitUartRxSV(100'000'000ULL, 115200ULL);
    assert(rx.find("module uart_rx") != std::string::npos);
    assert(rx.find("SAMPLE_DIV   = 54") != std::string::npos);
    assert(rx.find("rx_sync1") != std::string::npos);
    assert(rx.find("RX_START") != std::string::npos);
    { std::ofstream f("/tmp/uart_rx.sv"); f << rx; }
    assert(runYosys("/tmp/uart_rx.sv", "uart_rx", "rx"));
    std::puts("[OK] RX emits and Yosys-synthesizes");

    // 3. Custom module name is honoured (avoids clashes in multi-instance).
    auto tx2 = emitUartTxSV(100'000'000ULL, 115200ULL, "my_uart_tx");
    assert(tx2.find("module my_uart_tx") != std::string::npos);
    assert(tx2.find("module uart_tx ") == std::string::npos);
    std::puts("[OK] custom module name honoured");

    // 4. Bad arguments rejected.
    for (auto [c, b] : {std::pair<uint64_t,uint64_t>{0, 115200},
                        {100'000'000ULL, 0},
                        {10, 115200}}) {
        bool threw = false;
        try { (void)emitUartTxSV(c, b); }
        catch (const std::invalid_argument&) { threw = true; }
        assert(threw);
    }
    std::puts("[OK] invalid clock/baud rejected");

    std::puts("test_uart_emitter: PASS");
    return 0;
}
