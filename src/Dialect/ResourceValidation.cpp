#include "chronosynth/Dialect/ResourceValidation.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/Pass/Pass.h"
#include "chronosynth/hardware/fpga_model.h"
#include "chronosynth/hardware/resource.h"

#include <string>
#include <unordered_map>

namespace chrono {
namespace {

// Map an op's resource attribute to one of the FPGA resource pools.
// Returns empty string if the name is not recognised.
std::string poolOf(const std::string& resName) {
    if (resName.rfind("lut",  0) == 0) return "lut";
    if (resName.rfind("dsp",  0) == 0) return "dsp";
    if (resName.rfind("bram", 0) == 0) return "bram";
    return {};
}

class ResourceValidationPass
    : public mlir::PassWrapper<ResourceValidationPass,
                               mlir::OperationPass<mlir::ModuleOp>> {
public:
    MLIR_DEFINE_EXPLICIT_INTERNAL_INLINE_TYPE_ID(ResourceValidationPass)

    void runOnOperation() override {
        auto module = getOperation();
        auto fpga = chronosynth::hardware::getDefaultFPGAModel();
        auto rm   = fpga.getResourceManager();

        // 1. Aggregate demand per pool.
        std::unordered_map<std::string, uint64_t> demand;
        bool bad_name = false;

        module->walk([&](mlir::Operation* op) {
            auto attr = op->getAttrOfType<mlir::StringAttr>("resource");
            if (!attr) return;

            const std::string resName = attr.getValue().str();
            const std::string pool    = poolOf(resName);
            if (pool.empty()) {
                op->emitError("unknown resource type: " + resName
                              + " (expected lut*/dsp*/bram*)");
                bad_name = true;
                return;
            }

            uint64_t amount = 1;
            if (auto amt = op->getAttrOfType<mlir::IntegerAttr>("resource_amount")) {
                if (amt.getInt() <= 0) {
                    op->emitError("resource_amount must be positive for " + resName);
                    bad_name = true;
                    return;
                }
                amount = static_cast<uint64_t>(amt.getInt());
            }
            demand[pool] += amount;
        });

        if (bad_name) { signalPassFailure(); return; }

        // 2. One capacity check per pool, against the fresh manager.
        for (const auto& [pool, need] : demand) {
            const uint64_t avail = rm.available(pool);
            if (need > avail) {
                module.emitError(
                    "resource pool '" + pool + "' over-committed: need "
                    + std::to_string(need) + ", available "
                    + std::to_string(avail) + " on this FPGA");
                signalPassFailure();
                return;
            }
            // Reserve the pool so a downstream pass sees a consistent view.
            (void)rm.allocate(pool, need);
        }
    }
};

} // namespace

std::unique_ptr<mlir::Pass> createResourceValidationPass() {
    return std::make_unique<ResourceValidationPass>();
}

} // namespace chrono
