#pragma once
#include "mlir/Pass/Pass.h"
#include "mlir/IR/BuiltinOps.h"
#include <llvm/ADT/DenseMap.h>
#include <mockturtle/networks/xag.hpp>
#include <unordered_map>
#include <string>
#include <vector>
#include <memory>
#include "chronosynth/Transforms/TimingPreserver.h"

namespace chronosynth::conversion {

struct XAGLoweringResult {
    mockturtle::xag_network xag;
    llvm::DenseMap<mlir::Value, mockturtle::xag_network::signal> value_to_signal;
    std::unordered_map<std::string, chrono::TimingInfo> timing_map;
};

class MLIRToXAGPass : public mlir::PassWrapper<MLIRToXAGPass, mlir::OperationPass<mlir::ModuleOp>> {
public:
    MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(MLIRToXAGPass)

    void runOnOperation() override;

    XAGLoweringResult& getResult() { return result_; }
    const XAGLoweringResult& getResult() const { return result_; }

    // Static accessor for the most recent result (used after PassManager runs)
    static const XAGLoweringResult& getLastResult() { return lastResult_; }

private:
    XAGLoweringResult result_;
    static XAGLoweringResult lastResult_;
};

std::unique_ptr<mlir::Pass> createMLIRToXAGPass();
bool checkXAGEquivalence(const mockturtle::xag_network& a,
                         const mockturtle::xag_network& b);

} // namespace chronosynth::conversion
