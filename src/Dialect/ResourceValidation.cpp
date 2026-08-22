#include "chronosynth/Dialect/ResourceValidation.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/Pass/Pass.h"

namespace chrono {
namespace {

class ResourceValidationPass
    : public mlir::PassWrapper<ResourceValidationPass, mlir::OperationPass<mlir::ModuleOp>> {
public:
    MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(ResourceValidationPass)

    void runOnOperation() override {
        auto module = getOperation();
        bool hasError = false;
        module->walk([&](mlir::Operation* op) {
            if (auto attr = op->getAttrOfType<mlir::StringAttr>("resource")) {
                auto name = attr.getValue();
                if (name.empty()) {
                    op->emitError("empty resource name");
                    hasError = true;
                }
                // Additional checks can be added here
            }
        });
        if (hasError) signalPassFailure();
    }
};

} // namespace

std::unique_ptr<mlir::Pass> createResourceValidationPass() {
    return std::make_unique<ResourceValidationPass>();
}

} // namespace chrono
