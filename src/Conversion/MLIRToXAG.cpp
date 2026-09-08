#include "chronosynth/Conversion/MLIRToXAG.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Operation.h"
#include "mlir/IR/Value.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "chronosynth/Transforms/TimingPreserver.h"
#include "chronosynth/Dialect/ChronoDialect.h"
#include <nlohmann/json.hpp>
#include <mockturtle/algorithms/simulation.hpp>
#include <kitty/constructors.hpp>

using namespace mlir;

namespace chronosynth::conversion {

XAGLoweringResult MLIRToXAGPass::lastResult_;

void MLIRToXAGPass::runOnOperation() {
    ModuleOp module = getOperation();
    auto &xag = result_.xag;
    auto &value_to_signal = result_.value_to_signal;
    auto &timing_map = result_.timing_map;

    // Reset result
    result_ = XAGLoweringResult();

    // Load timing metadata if present
    if (auto attr = module->getAttrOfType<StringAttr>("chrono.timing_info")) {
        auto j = nlohmann::json::parse(attr.getValue().str());
        for (auto& [opName, info] : j.items()) {
            chrono::TimingInfo ti;
            ti.latency_ns = info["latency_ns"];
            ti.deadline_ns = info["deadline_ns"];
            ti.resource = info["resource"];
            timing_map[opName] = ti;
        }
    }

    // Walk and build XAG
    module->walk([&](Operation* op) {
        auto opName = op->getName().getStringRef();
        bool isXor = (opName == "chrono.xag_xor" || opName == "arith.xori");
        bool isAnd = (opName == "chrono.xag_and" || opName == "arith.andi");

        if (isXor || isAnd) {
            SmallVector<mockturtle::xag_network::signal> fanins;
            for (auto operand : op->getOperands()) {
                auto it = value_to_signal.find(operand);
                if (it != value_to_signal.end()) {
                    fanins.push_back(it->second);
                } else if (auto blockArg = mlir::dyn_cast<BlockArgument>(operand)) {
                    auto pi = xag.create_pi();
                    value_to_signal[operand] = pi;
                    fanins.push_back(pi);
                } else {
                    op->emitError("Unhandled operand in XAG lowering");
                    signalPassFailure();
                    return;
                }
            }
            if (fanins.size() < 2) {
                op->emitError("XAG op requires at least 2 operands");
                signalPassFailure();
                return;
            }
            mockturtle::xag_network::signal result;
            if (isXor) {
                result = xag.create_xor(fanins[0], fanins[1]);
                for (size_t i = 2; i < fanins.size(); ++i)
                    result = xag.create_xor(result, fanins[i]);
            } else {
                result = xag.create_and(fanins[0], fanins[1]);
                for (size_t i = 2; i < fanins.size(); ++i)
                    result = xag.create_and(result, fanins[i]);
            }
            for (auto res : op->getResults()) {
                value_to_signal[res] = result;
            }
        }
    });

    // Collect primary outputs from function returns
    SmallVector<mlir::Value> outputs;
    module->walk([&](mlir::func::ReturnOp retOp) {
        for (auto operand : retOp.getOperands()) {
            outputs.push_back(operand);
        }
    });

    // Also add any other values that have no uses (for completeness)
    module->walk([&](Operation* op) {
        for (auto res : op->getResults()) {
            if (res.use_empty() && std::find(outputs.begin(), outputs.end(), res) == outputs.end())
                outputs.push_back(res);
        }
    });

    for (auto val : outputs) {
        auto it = value_to_signal.find(val);
        if (it != value_to_signal.end()) {
            xag.create_po(it->second);
        }
    }

    // Store result in static variable for later retrieval
    lastResult_ = result_;
}

std::unique_ptr<mlir::Pass> createMLIRToXAGPass() {
    return std::make_unique<MLIRToXAGPass>();
}

bool checkXAGEquivalence(const mockturtle::xag_network& a,
                         const mockturtle::xag_network& b) {
    if (a.num_pis() != b.num_pis() || a.num_pos() != b.num_pos())
        return false;

    uint32_t num_inputs = a.num_pis();
    mockturtle::default_simulator<kitty::dynamic_truth_table> sim(num_inputs);
    auto sim_a = mockturtle::simulate<kitty::dynamic_truth_table>(a, sim);
    auto sim_b = mockturtle::simulate<kitty::dynamic_truth_table>(b, sim);
    if (sim_a.size() != sim_b.size()) return false;
    for (size_t i = 0; i < sim_a.size(); ++i) {
        if (sim_a[i] != sim_b[i]) return false;
    }
    return true;
}

} // namespace chronosynth::conversion
