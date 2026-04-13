#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <mockturtle/networks/xag.hpp>
#include <mockturtle/io/verilog_reader.hpp>
#include <lorina/verilog.hpp>
#include "chronosynth/xag/feedforward_detector.h"
#include "chronosynth/xag/rtl_optimizer.h"

namespace py = pybind11;

// Helper to load an XAG from a Verilog file (not needed for direct Qiskit, but useful)
mockturtle::xag_network load_verilog(const std::string& filename) {
    mockturtle::xag_network xag;
    lorina::read_verilog(filename, mockturtle::verilog_reader(xag));
    return xag;
}

// Function that takes an XAG (from Python) and returns metrics as a Python dict
py::dict analyze_xag(const mockturtle::xag_network& xag) {
    uint32_t num_pis = xag.num_pis();
    std::vector<uint32_t> meas_inputs = (num_pis > 0) ? std::vector<uint32_t>{num_pis - 1} : std::vector<uint32_t>();
    auto ff_nodes = chronosynth::xag::find_feedforward_regions(xag, meas_inputs);
    chronosynth::xag::XAGOptimizer optimizer;
    double cost = optimizer.computeCost(xag);
    uint32_t ands = optimizer.computeAndCount(xag);
    uint32_t depth = optimizer.computeDepth(xag);
    py::dict result;
    result["num_gates"] = xag.num_gates();
    result["num_ands"] = ands;
    result["depth"] = depth;
    result["feedforward_nodes"] = ff_nodes.size();
    result["rtl_cost"] = cost;
    return result;
}

PYBIND11_MODULE(chronosynth_xag, m) {
    m.def("analyze_xag", &analyze_xag, "Analyze an XAG network (feedforward + RTL cost)");
    m.def("load_verilog", &load_verilog, "Load XAG from Verilog file");
    // Expose XAG network type (optional, but may be heavy)
    py::class_<mockturtle::xag_network>(m, "XAGNetwork")
        .def(py::init<>())
        .def("num_gates", &mockturtle::xag_network::num_gates)
        .def("num_pis", &mockturtle::xag_network::num_pis);
}
