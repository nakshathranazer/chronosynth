#include "chronosynth/Transforms/TimingPreserver.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Operation.h"
#include "mlir/Pass/Pass.h"
#include "llvm/ADT/StringMap.h"
#include <nlohmann/json.hpp>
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
        llvm::StringMap<TimingInfo> timingMap;

        module->walk([&](Operation* op) {
            if (auto latencyAttr = op->getAttrOfType<IntegerAttr>("latency")) {
                TimingInfo info;
                info.latency_ns = latencyAttr.getValue().getZExtValue();
                if (auto resAttr = op->getAttrOfType<StringAttr>("resource")) {
                    info.resource = resAttr.getValue().str();
                } else {
                    info.resource = "unknown";
                }
                if (auto dlAttr = op->getAttrOfType<IntegerAttr>("deadline")) {
                    info.deadline_ns = dlAttr.getValue().getZExtValue();
                } else {
                    info.deadline_ns = 0;
                }
                std::string opName = op->getName().getStringRef().str();
                timingMap[opName] = info;
            }
        });

        // Convert StringMap to JSON with proper std::string keys
        nlohmann::json j;
        for (const auto& entry : timingMap) {
            std::string key = entry.getKey().str();   // convert StringRef to std::string
            j[key] = {
                {"latency_ns", entry.getValue().latency_ns},
                {"deadline_ns", entry.getValue().deadline_ns},
                {"resource", entry.getValue().resource}
            };
        }

        // Attach JSON string as module attribute
        std::string json_str = j.dump();
        module->setAttr("chrono.timing_info",
                        StringAttr::get(module.getContext(), json_str));

        // Optional debug output
        llvm::outs() << "TimingPreserver: extracted timing for "
                     << timingMap.size() << " operations:\n";
        for (const auto& entry : timingMap) {
            llvm::outs() << "  " << entry.getKey() << ": "
                         << entry.getValue().latency_ns << " ns, resource='"
                         << entry.getValue().resource << "', deadline="
                         << entry.getValue().deadline_ns << " ns\n";
        }
    }
};

} // namespace

std::unique_ptr<mlir::Pass> createTimingPreserverPass() {
    return std::make_unique<TimingPreserverPass>();
}

} // namespace chrono
