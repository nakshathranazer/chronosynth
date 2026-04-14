#include <iostream>
#include <string>
#include <cstdlib>
#include <mockturtle/networks/xag.hpp>
#include <mockturtle/io/verilog_reader.hpp>
#include <lorina/verilog.hpp>
#include "chronosynth/xag/control_ir.h"

int main(int argc, char* argv[]) {
    if (argc < 3) {
        std::cerr << "Usage: control_ir_export <verilog_file.v> <output.json> [clock_period_ns] [deadline_ns]\n";
        return 1;
    }
    std::string verilog_file = argv[1];
    std::string json_output = argv[2];
    uint64_t clock_period_ns = (argc > 3) ? std::stoull(argv[3]) : 1;
    uint64_t deadline_ns = (argc > 4) ? std::stoull(argv[4]) : 1000;

    mockturtle::xag_network xag;
    if (lorina::read_verilog(verilog_file, mockturtle::verilog_reader(xag)) != lorina::return_code::success) {
        std::cerr << "Failed to read Verilog file: " << verilog_file << "\n";
        return 1;
    }

    try {
        chronosynth::xag::export_control_ir(xag, json_output, "optimized_oracle", clock_period_ns, deadline_ns);
        std::cout << "Control IR exported to " << json_output << std::endl;
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << std::endl;
        return 1;
    }
    return 0;
}
