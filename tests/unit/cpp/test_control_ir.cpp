#include <iostream>
#include <cassert>
#include <fstream>
#include <nlohmann/json.hpp>
#include <mockturtle/networks/xag.hpp>
#include <chronosynth/xag/control_ir.h>
#include <chronosynth/xag/rtl_optimizer.h>

int main() {
    // Build a simple XAG: y = (x0 & x1) ^ x2
    mockturtle::xag_network xag;
    auto a = xag.create_pi();
    auto b = xag.create_pi();
    auto c = xag.create_pi();
    auto and1 = xag.create_and(a, b);
    auto xor1 = xag.create_xor(and1, c);
    xag.create_po(xor1);

    // Export to JSON with custom clock period and deadline
    const std::string json_file = "/tmp/control_ir_test.json";
    chronosynth::xag::export_control_ir(xag, json_file, "test_block", 2, 500);

    // Read and validate the JSON
    std::ifstream ifs(json_file);
    assert(ifs.is_open());
    nlohmann::json j;
    ifs >> j;

    // Check all expected fields
    assert(j["block_name"] == "test_block");
    assert(j["estimated_latency_ns"] >= 0);
    assert(j["lut_estimate"] > 0);
    assert(j["ancilla_qubits"] >= 0);
    assert(j["deadline_ns"] == 500);
    assert(j.contains("num_gates"));
    assert(j.contains("num_ands"));
    assert(j.contains("depth"));
    assert(j.contains("feedforward_nodes"));
    assert(j.contains("rtl_cost"));
    assert(j["verilog_file"] == "");

    std::cout << "Control IR test passed.\n";
    return 0;
}
