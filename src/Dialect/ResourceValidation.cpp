#include "chronosynth/Dialect/ResourceValidation.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/Pass/Pass.h"
#include "chronosynth/hardware/fpga_model.h"
#include "chronosynth/hardware/resource.h"
#include <string>

namespace chrono {
namespace {

class ResourceValidationPass
    : public mlir::PassWrapper<ResourceValidationPass, mlir::OperationPass<mlir::ModuleOp>> {
public:
    MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(ResourceValidationPass)

    void runOnOperation() override {
        auto module = getOperation();
        // Get default FPGA model and its resource manager
        auto fpga = chronosynth::hardware::getDefaultFPGAModel();
        auto rm = fpga.getResourceManager();

        bool hasError = false;
        module->walk([&](mlir::Operation* op) {
            if (auto attr = op->getAttrOfType<mlir::StringAttr>("resource")) {
                std::string resName = attr.getValue().str();
                // Map resource prefix to pool
                std::string pool;
                if (resName.rfind("lut", 0) == 0) {
                    pool = "lut";
                } else if (resName.rfind("dsp", 0) == 0) {
                    pool = "dsp";
                } else if (resName.rfind("bram", 0) == 0) {
                    pool = "bram";
                } else {
                    op->emitError("unknown resource type: " + resName);
                    hasError = true;
                    return;
                }
                if (!rm.allocate(pool, 1)) {
                    op->emitError("resource capacity exceeded for: " + resName);
                    hasError = true;
                }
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
