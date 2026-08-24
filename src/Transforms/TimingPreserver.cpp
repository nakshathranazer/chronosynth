#include "chronosynth/Transforms/TimingPreserver.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Operation.h"
#include "mlir/Pass/Pass.h"
#include "mlir/Support/LogicalResult.h"
#include <iostream>

using namespace mlir;

namespace chrono {
namespace {

class TimingPreserverPass
    : public PassWrapper<TimingPreserverPass, OperationPass<ModuleOp>> {
public:
    MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(TimingPreserverPass)

    void runOnOperation() override {
        auto module = getOperation();
        bool hasError = false;
        module->walk([&](Operation* op) {
            // Extract latency (if present)
            if (auto latencyAttr = op->getAttrOfType<IntegerAttr>("latency")) {
                auto latency = latencyAttr.getValue().getZExtValue();
                // Extract resource (if present)
                std::string resource = "unknown";
                if (auto resAttr = op->getAttrOfType<StringAttr>("resource")) {
                    resource = resAttr.getValue().str();
                }
                // Extract deadline (optional)
                uint64_t deadline = 0;
                if (auto dlAttr = op->getAttrOfType<IntegerAttr>("deadline")) {
                    deadline = dlAttr.getValue().getZExtValue();
                }
                // Here we would store this timing info in a side table
                // or attach it to a corresponding XAG node.
                // For demonstration, we print it.
                llvm::outs() << "TimingPreserver: op = " << op->getName()
                             << ", latency = " << latency << " ns"
                             << ", resource = " << resource;
                if (deadline > 0) {
                    llvm::outs() << ", deadline = " << deadline << " ns";
                }
                llvm::outs() << "\n";
            }
        });
        if (hasError) signalPassFailure();
    }
};

} // namespace

std::unique_ptr<mlir::Pass> createTimingPreserverPass() {
    return std::make_unique<TimingPreserverPass>();
}

} // namespace chrono
