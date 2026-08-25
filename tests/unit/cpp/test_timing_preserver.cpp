#include <iostream>
#include <cassert>
#include <mlir/IR/Builders.h>
#include <mlir/IR/MLIRContext.h>
#include <mlir/Pass/PassManager.h>
#include <chronosynth/Transforms/TimingPreserver.h>
#include <chronosynth/Dialect/ChronoDialect.h>

using namespace mlir;
using namespace chronosynth;

int main() {
    MLIRContext context;
    context.loadDialect<ChronoDialect>();
    ModuleOp module = ModuleOp::create(UnknownLoc::get(&context));
    OpBuilder builder(&context);
    builder.setInsertionPointToStart(module.getBody());

    auto op = builder.create<Chrono::PrepareXOp>(UnknownLoc::get(&context), TypeRange{}, ValueRange{});
    op->setAttr("latency", builder.getI64IntegerAttr(100));
    op->setAttr("resource", builder.getStringAttr("dsp0"));
    op->setAttr("deadline", builder.getI64IntegerAttr(500));

    PassManager pm(&context);
    pm.addPass(std::make_unique<TimingPreserverPass>());
    if (failed(pm.run(module))) {
        std::cerr << "TimingPreserverPass failed\n";
        return 1;
    }
    std::cout << "TimingPreserver test passed (real pass).\n";
    return 0;
}
