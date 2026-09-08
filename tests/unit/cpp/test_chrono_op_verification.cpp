#include "chronosynth/Dialect/ChronoDialect.h"
#include "mlir/IR/MLIRContext.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Verifier.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include <iostream>
#include <cassert>

using namespace mlir;

// Build a module containing a single freestanding chrono op inside a function
// with a proper terminator.
static ModuleOp buildModuleWithOp(MLIRContext &context, OpBuilder &builder,
                                   StringRef opName,
                                   int64_t numOperands,
                                   int64_t numResults,
                                   llvm::function_ref<void(OperationState &)> configure = nullptr) {
    auto module = ModuleOp::create(UnknownLoc::get(&context));
    builder.setInsertionPointToStart(module.getBody());
    auto i1Type = builder.getI1Type();

    // Create a function with no arguments and no results.
    auto funcType = FunctionType::get(&context, {}, {});
    auto func = builder.create<mlir::func::FuncOp>(UnknownLoc::get(&context), "harness", funcType);
    func.setVisibility(SymbolTable::Visibility::Private);
    auto *entry = func.addEntryBlock();
    builder.setInsertionPointToStart(entry);

    // Create dummy constant operands.
    SmallVector<Value> operands;
    for (int64_t i = 0; i < numOperands; ++i) {
        OperationState constState(UnknownLoc::get(&context), "arith.constant");
        constState.addTypes(i1Type);
        constState.addAttribute("value", builder.getBoolAttr(true));
        operands.push_back(builder.create(constState)->getResult(0));
    }

    // Create the target op.
    OperationState state(UnknownLoc::get(&context), opName);
    state.addOperands(operands);
    for (int64_t i = 0; i < numResults; ++i) state.addTypes(i1Type);
    if (configure) configure(state);
    builder.create(state);

    // Add a terminator to the function block.
    builder.create<mlir::func::ReturnOp>(UnknownLoc::get(&context));

    return module;
}

int main() {
    MLIRContext context;
    context.getOrLoadDialect<mlir::func::FuncDialect>();
    context.getOrLoadDialect<mlir::arith::ArithDialect>();
    context.loadDialect<chronosynth::ChronoDialect>();

    // Malformed: chrono.measure with 0 operands must be rejected.
    {
        OpBuilder builder(&context);
        auto module = buildModuleWithOp(context, builder, "chrono.measure", 0, 1);
        if (succeeded(verify(module))) {
            std::cerr << "FAIL: chrono.measure with 0 operands should not verify\n";
            return 1;
        }
        std::cout << "OK: malformed chrono.measure (0 operands) correctly rejected.\n";
    }

    // Malformed: chrono.measure with mismatched operand/result count.
    {
        OpBuilder builder(&context);
        auto module = buildModuleWithOp(context, builder, "chrono.measure", 2, 1);
        if (succeeded(verify(module))) {
            std::cerr << "FAIL: chrono.measure with mismatched counts should not verify\n";
            return 1;
        }
        std::cout << "OK: malformed chrono.measure (operand/result mismatch) correctly rejected.\n";
    }

    // Well-formed: chrono.measure with matching counts.
    {
        OpBuilder builder(&context);
        auto module = buildModuleWithOp(context, builder, "chrono.measure", 2, 2);
        if (failed(verify(module))) {
            std::cerr << "FAIL: well-formed chrono.measure should verify\n";
            return 1;
        }
        std::cout << "OK: well-formed chrono.measure passes verification.\n";
    }

    // Malformed: chrono.cx_sweep with bad basis attribute.
    {
        OpBuilder builder(&context);
        auto module = buildModuleWithOp(context, builder, "chrono.cx_sweep", 2, 0,
            [&](OperationState &state) {
                state.addAttribute("basis", builder.getStringAttr("Y")); // invalid
            });
        if (succeeded(verify(module))) {
            std::cerr << "FAIL: chrono.cx_sweep with basis='Y' should not verify\n";
            return 1;
        }
        std::cout << "OK: malformed chrono.cx_sweep (bad basis) correctly rejected.\n";
    }

    // Well-formed: chrono.cx_sweep with valid basis.
    {
        OpBuilder builder(&context);
        auto module = buildModuleWithOp(context, builder, "chrono.cx_sweep", 2, 0,
            [&](OperationState &state) {
                state.addAttribute("basis", builder.getStringAttr("X"));
            });
        if (failed(verify(module))) {
            std::cerr << "FAIL: well-formed chrono.cx_sweep should verify\n";
            return 1;
        }
        std::cout << "OK: well-formed chrono.cx_sweep passes verification.\n";
    }

    // Malformed: chrono.xag_and with only 1 operand.
    {
        OpBuilder builder(&context);
        auto module = buildModuleWithOp(context, builder, "chrono.xag_and", 1, 1);
        if (succeeded(verify(module))) {
            std::cerr << "FAIL: chrono.xag_and with 1 operand should not verify\n";
            return 1;
        }
        std::cout << "OK: malformed chrono.xag_and (1 operand) correctly rejected.\n";
    }

    std::cout << "All Chrono op verification tests passed.\n";
    return 0;
}
