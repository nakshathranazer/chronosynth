#include <iostream>
#include <cassert>
#include <mlir/IR/Builders.h>
#include <mlir/IR/MLIRContext.h>
#include <mlir/Pass/PassManager.h>
#include <chronosynth/Dialect/ResourceValidation.h>
#include <chronosynth/Dialect/ChronoDialect.h>

using namespace mlir;
using namespace chronosynth;

int main() {
    MLIRContext context;
    context.loadDialect<ChronoDialect>();
    ModuleOp module = ModuleOp::create(UnknownLoc::get(&context));
    OpBuilder builder(&context);
    builder.setInsertionPointToStart(module.getBody());

    // Valid resource
    auto op = builder.create<Chrono::PrepareXOp>(UnknownLoc::get(&context), TypeRange{}, ValueRange{});
    op->setAttr("resource", builder.getStringAttr("lut0"));

    PassManager pm(&context);
    pm.addPass(std::make_unique<ResourceValidationPass>());
    if (failed(pm.run(module))) {
        std::cerr << "ResourceValidationPass failed on valid resource\n";
        return 1;
    }

    // Invalid resource
    ModuleOp module2 = ModuleOp::create(UnknownLoc::get(&context));
    OpBuilder builder2(&context);
    builder2.setInsertionPointToStart(module2.getBody());
    auto op2 = builder2.create<Chrono::PrepareXOp>(UnknownLoc::get(&context), TypeRange{}, ValueRange{});
    op2->setAttr("resource", builder2.getStringAttr("invalid_resource"));
    PassManager pm2(&context);
    pm2.addPass(std::make_unique<ResourceValidationPass>());
    if (succeeded(pm2.run(module2))) {
        std::cerr << "ResourceValidationPass should have failed on invalid resource\n";
        return 1;
    }

    std::cout << "All resource validation tests passed (real MLIR pass).\n";
    return 0;
}
