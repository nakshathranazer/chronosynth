// test_chrono_send_e2e.cpp
// Focused end-to-end trace of chrono.send:
//   op definition -> operands/attrs -> verifier -> MLIR passes
//   -> scheduling::Operation (FEEDBACK) -> Schedule
//   -> Control IR Instruction -> LLVM IR (x86-64)
//
// One assertion per stage. Every stage is checked at the boundary.
// Fails loudly at the first broken connection -- that's the point.

#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/MLIRContext.h"
#include "mlir/IR/Operation.h"
#include "mlir/IR/Verifier.h"
#include "mlir/IR/DialectRegistry.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Pass/PassManager.h"

#include "chronosynth/Dialect/ChronoDialect.h"
#include "chronosynth/Transforms/TimingPreserver.h"
#include "chronosynth/Dialect/ResourceValidation.h"
#include "chronosynth/scheduling/scheduler.h"
#include "chronosynth/control/control_ir_generator.h"
#include "chronosynth/backend/llvm_backend.h"

#include <cassert>
#include <chrono>
#include <iomanip>
#include <fstream>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

#include "llvm/AsmParser/Parser.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/PassManager.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/raw_ostream.h"

using namespace chronosynth;

// ---- Stage 5: the bridge, copied from test_end_to_end_pipeline.cpp ----
// Builds scheduling::Operation list from an MLIR module that carries
// latency/resource/deadline attributes. chrono.send -> "FEEDBACK".
static std::vector<scheduling::Operation>
extractScheduleOpsFromModule(mlir::ModuleOp module)
{
    std::unordered_map<mlir::Operation*, uint64_t> opId;
    std::vector<scheduling::Operation> ops;
    uint64_t nextId = 0;

    module.walk([&](mlir::Operation *op) {
        if (op->hasAttr("latency")) opId[op] = nextId++;
    });

    module.walk([&](mlir::Operation *op) {
        if (!op->hasAttr("latency")) return;

        uint64_t id       = opId[op];
        uint64_t latency  = op->getAttrOfType<mlir::IntegerAttr>("latency").getInt();
        std::string resource =
            op->getAttrOfType<mlir::StringAttr>("resource").str();
        uint64_t deadline =
            op->getAttrOfType<mlir::IntegerAttr>("deadline").getInt();

        std::string opcode;
        llvm::StringRef name = op->getName().getStringRef();
        if (name == "chrono.prepare_x" || name == "chrono.prepare_z")  opcode = "PULSE";
        else if (name == "chrono.cx_sweep")                             opcode = "DIGITAL";
        else if (name == "chrono.measure")                              opcode = "MEASURE";
        else if (name == "chrono.send")                                 opcode = "FEEDBACK";
        else if (name == "chrono.xag_xor" || name == "chrono.xag_and")  opcode = "DIGITAL";
        else throw std::runtime_error(
            "extractScheduleOpsFromModule: unsupported Chrono op '" +
            name.str() + "'");

        std::vector<uint64_t> deps;
        for (mlir::Value operand : op->getOperands())
            if (auto *defOp = operand.getDefiningOp())
                if (auto it = opId.find(defOp); it != opId.end())
                    deps.push_back(it->second);

        ops.push_back(scheduling::Operation{
            id, latency, resource, deadline,
            std::nullopt, std::nullopt, deps, opcode});
    });
    return ops;
}

// ---- Stage 2: build a minimal MLIR module with exactly one chrono.send ----
static mlir::ModuleOp buildModuleWithSend(mlir::MLIRContext &ctx,
                                          mlir::OpBuilder &builder)
{
    auto module = mlir::ModuleOp::create(mlir::UnknownLoc::get(&ctx));
    builder.setInsertionPointToStart(module.getBody());

    auto funcType = mlir::FunctionType::get(&ctx, {}, {});
    auto func = builder.create<mlir::func::FuncOp>(
        mlir::UnknownLoc::get(&ctx), "send_round", funcType);
    func.setVisibility(mlir::SymbolTable::Visibility::Private);
    auto *entry = func.addEntryBlock();
    builder.setInsertionPointToStart(entry);

    // Dummy operand for the send: %true = arith.constant true
    auto cst = builder.create<mlir::arith::ConstantOp>(
        mlir::UnknownLoc::get(&ctx), builder.getBoolAttr(true));
    mlir::Value syndrome = cst.getResult();

    // chrono.send %syndrome to @decoder_fpga {latency=10, deadline=850, resource=dsp1}
    mlir::OperationState sendState(mlir::UnknownLoc::get(&ctx), "chrono.send");
    sendState.addOperands(syndrome);
    sendState.addAttribute("target",
                           mlir::SymbolRefAttr::get(&ctx, "decoder_fpga"));
    auto *sendOp = builder.create(sendState);
    sendOp->setAttr("latency",  builder.getI64IntegerAttr(10));
    sendOp->setAttr("deadline", builder.getI64IntegerAttr(850));
    sendOp->setAttr("resource", builder.getStringAttr("dsp1"));

    builder.create<mlir::func::ReturnOp>(mlir::UnknownLoc::get(&ctx));
    builder.setInsertionPointToEnd(module.getBody());
    return module;
}
// ============================================================
// ChronoSynth LLVM Analysis Pass
// Analyses LLVM IR generated by the ChronoSynth backend.
// ============================================================

class ChronoSynthLLVMAnalysisPass
    : public llvm::PassInfoMixin<ChronoSynthLLVMAnalysisPass> {

public:

    llvm::PreservedAnalyses run(
        llvm::Module &module,
        llvm::ModuleAnalysisManager &) {

        llvm::outs() << "\n";
        llvm::outs() << "====================================\n";
        llvm::outs() << " ChronoSynth LLVM Analysis Pass\n";
        llvm::outs() << "====================================\n";

        unsigned functionCount = 0;
        unsigned totalBlocks = 0;
        unsigned totalMultiplications = 0;

        // Traverse every function in the LLVM module.
        for (llvm::Function &function : module) {

            // Ignore declarations without a function body.
            if (function.isDeclaration())
                continue;

            functionCount++;

            unsigned blockCount = 0;
            unsigned multiplicationCount = 0;

            llvm::outs() << "\nFunction: "
                         << function.getName() << "\n";

            // Traverse every basic block in this function.
            for (llvm::BasicBlock &block : function) {

                blockCount++;

                // Traverse every instruction in this block.
                for (llvm::Instruction &instruction : block) {

                    // Look for integer or floating-point multiplication.
                    if (instruction.getOpcode() != llvm::Instruction::Mul &&
                        instruction.getOpcode() != llvm::Instruction::FMul) {
                        continue;
                    }

                    multiplicationCount++;

                    llvm::outs() << "\n  Multiplication instruction:\n    ";

                    instruction.print(llvm::outs());
                    llvm::outs() << "\n";

                    // Inspect both operands.
                    for (unsigned i = 0;
                         i < instruction.getNumOperands(); i++) {

                        llvm::Value *operand =
                            instruction.getOperand(i);

                        llvm::outs() << "    Operand " << i + 1
                                     << " type: ";

                        operand->getType()->print(llvm::outs());

                        llvm::outs() << "\n";

                        // Is the operand a compile-time constant?
                        if (llvm::isa<llvm::Constant>(operand)) {

                            llvm::outs() << "    Operand "
                                         << i + 1
                                         << ": Constant\n";

                            llvm::outs() << "    Value: ";

                            operand->print(llvm::outs());

                            llvm::outs() << "\n";
                        }
                        else {

                            llvm::outs() << "    Operand "
                                         << i + 1
                                         << ": Computed/runtime value\n";
                        }
                    }
                }
            }

            llvm::outs() << "\n  Basic blocks: "
                         << blockCount << "\n";

            llvm::outs() << "  Multiplication instructions: "
                         << multiplicationCount << "\n";

            totalBlocks += blockCount;
            totalMultiplications += multiplicationCount;
        }

        // Print module-level statistics.
        llvm::outs() << "\n====================================\n";
        llvm::outs() << " LLVM Analysis Summary\n";
        llvm::outs() << "====================================\n";

        llvm::outs() << "Functions: "
                     << functionCount << "\n";

        llvm::outs() << "Basic blocks: "
                     << totalBlocks << "\n";

        llvm::outs() << "Multiplication instructions: "
                     << totalMultiplications << "\n";

        llvm::outs() << "====================================\n";

        // This pass only analyses IR; it does not modify it.
        return llvm::PreservedAnalyses::all();
    }
};
int main() {
    std::cout << "=== test_chrono_send_profile ===\n\n";

    using Clock = std::chrono::steady_clock;

    auto stageStart = Clock::now();

    std::vector<std::pair<std::string, double>> timings;

    auto reportStage = [&](const std::string &name) {
        auto now = Clock::now();

        double elapsed =
            std::chrono::duration<double, std::micro>(
                now - stageStart).count();

        timings.emplace_back(name, elapsed);

        std::cout << "[PROFILE] "
                  << std::left << std::setw(35) << name
                  << std::right << std::fixed << std::setprecision(2)
                  << elapsed << " us ("
                  << elapsed / 1000.0 << " ms)\n";

        stageStart = Clock::now();
    };

    // =====================================================================
    // Stage 1: op definition + registration
    // =====================================================================
    mlir::DialectRegistry registry;
    registry.insert<chronosynth::ChronoDialect>();
    registry.insert<mlir::func::FuncDialect>();
    registry.insert<mlir::arith::ArithDialect>();
    mlir::MLIRContext ctx(registry);
    ctx.loadAllAvailableDialects();
    ctx.allowUnregisteredDialects(false);

    bool registered = false;
    for (auto opInfo : ctx.getRegisteredOperations()) {
        if (opInfo.getStringRef() == "chrono.send") {
            registered = true;
            break;
        }
    }
    assert(registered && "STAGE 1 FAIL: chrono.send is not registered");
    std::cout << "[1/8] [OK] chrono.send is registered\n";
    reportStage("1. Dialect registration");

    // =====================================================================
    // Stage 2: build module + check operands/attributes
    // =====================================================================
    mlir::OpBuilder builder(&ctx);
    auto module = buildModuleWithSend(ctx, builder);

    mlir::Operation *sendOp = nullptr;
    module.walk([&](mlir::Operation *op) {
        if (op->getName().getStringRef() == "chrono.send") sendOp = op;
    });
    assert(sendOp && "STAGE 2 FAIL: chrono.send op not found in module");
    assert(sendOp->getNumOperands() == 1 && "STAGE 2 FAIL: expected 1 operand");
    assert(sendOp->getAttrOfType<mlir::SymbolRefAttr>("target")
           && "STAGE 2 FAIL: missing 'target' SymbolRefAttr");
    assert(sendOp->getAttrOfType<mlir::IntegerAttr>("latency")
           && "STAGE 2 FAIL: missing 'latency'");
    assert(sendOp->getAttrOfType<mlir::IntegerAttr>("deadline")
           && "STAGE 2 FAIL: missing 'deadline'");

    std::cout << "[2/8] [OK] operands/attrs: 1 operand, target="
              << sendOp->getAttrOfType<mlir::SymbolRefAttr>("target")
                        .getRootReference().str()
              << ", latency="
              << sendOp->getAttrOfType<mlir::IntegerAttr>("latency").getInt()
              << "ns, deadline="
              << sendOp->getAttrOfType<mlir::IntegerAttr>("deadline").getInt()
              << "ns\n";
    reportStage("2. MLIR module construction");

    // =====================================================================
    // Stage 3: verifier
    // =====================================================================
    if (mlir::failed(mlir::verify(module))) {
        std::cerr << "[3/8] [FAIL] VERIFIER REJECTED the module\n";
        return 1;
    }
    std::cout << "[3/8] [OK] SendOp::verify() accepted the op\n";
    reportStage("3. MLIR verification");

    // =====================================================================
    // Stage 4: TimingPreserver + ResourceValidation
    // =====================================================================
    mlir::PassManager pm(&ctx);
    pm.addPass(chrono::createTimingPreserverPass());
    pm.addPass(chrono::createResourceValidationPass());
    if (mlir::failed(pm.run(module))) {
        std::cerr << "[4/8] [FAIL] MLIR passes failed "
                     "(TimingPreserver or ResourceValidation rejected)\n";
        return 1;
    }
    std::cout << "[4/8] [OK] TimingPreserver + ResourceValidation passed "
                 "(resource=dsp1 accepted against Basys-3 pool)\n";

    // =====================================================================
    reportStage("4. MLIR validation passes");
    // Stage 5: bridge to scheduling::Operation
    // =====================================================================
    auto schedOps = extractScheduleOpsFromModule(module);
    assert(schedOps.size() == 1
           && "STAGE 5 FAIL: expected exactly 1 scheduling op");
    assert(schedOps[0].opcode == "FEEDBACK"
           && "STAGE 5 FAIL: chrono.send did not map to FEEDBACK");

    std::cout << "[5/8] [OK] bridge: chrono.send -> scheduling::Operation{"
              << "id="       << schedOps[0].id
              << ", latency=" << schedOps[0].latency_ns
              << ", resource=" << schedOps[0].resource
              << ", deadline=" << schedOps[0].deadline_ns.value_or(0)
              << ", opcode=FEEDBACK}\n";
    reportStage("5. MLIR-to-scheduler bridge");

    // =====================================================================
    // Stage 6: scheduler
    // =====================================================================
    scheduling::Scheduler scheduler;
    scheduling::Schedule schedule = scheduler.schedule(schedOps);

    if (schedule.start_times.count(schedOps[0].id) == 0) {
        std::cerr << "[6/8] [FAIL] scheduler produced no start time for the "
                     "send op. diagnostic = '"
                  << schedule.diagnostic << "'\n";
        return 1;
    }

    std::cout << "[6/8] [OK] scheduler: send scheduled at t="
              << schedule.start_times.at(schedOps[0].id) << "ns\n";
    reportStage("6. Z3 scheduling");

    // =====================================================================
    // Stage 7: Control IR + LLVM IR 
    // =====================================================================
    control::ControlIRConfig irCfg;
    auto instructions = control::generateInstructions(schedOps, schedule, irCfg);
    assert(!instructions.empty()
           && "STAGE 7 FAIL: Control IR produced no instructions");
    assert(instructions[0].opcode == control::Opcode::FEEDBACK
           && "STAGE 7 FAIL: expected FEEDBACK opcode in Control IR");
    std::cout << "[7/8] [OK] Control IR: " << instructions.size()
              << " instruction(s), opcode=FEEDBACK\n";

    backend::llvm::LLVMBackendConfig llvmCfg;

    // Generate LLVM IR for the development host (x86-64).
    llvmCfg.target          = backend::llvm::TargetArch::X86_64;

    llvmCfg.clock_period_ns = 1;
    llvmCfg.module_name     = "chrono_send_e2e";
    llvmCfg.emit_entry      = true;

    auto llvmResult = backend::llvm::emitLLVMIR(instructions, llvmCfg);
    assert(llvmResult.ok && "STAGE 7 FAIL: emitLLVMIR failed");
    assert(llvmResult.llvm_ir.find("x86_64-unknown-linux-gnu")
       != std::string::npos
       && "STAGE 7 FAIL: target triple not x86-64");
    assert(llvmResult.llvm_ir.find("chronosynth_mmio_write32")
           != std::string::npos
           && "STAGE 7 FAIL: MMIO HAL missing");
    assert(llvmResult.llvm_ir.find("@chronosynth_op_0")
           != std::string::npos
           && "STAGE 7 FAIL: per-op function missing");

    std::cout << "[7/8] [OK] LLVM IR emitted: target=x86-64, MMIO HAL "
          << "present, " << llvmResult.total_cycles
          << " cycle(s) total\n";
    reportStage("7. Control IR + LLVM IR generation");
    // ============================================================
// Stage 8: Run ChronoSynth LLVM Analysis Pass
// ============================================================

    std::cout << "\n[8/8] Running LLVM Analysis Pass...\n";

//  Parse the LLVM IR string generated by our backend.
    llvm::LLVMContext llvmContext;

    llvm::SMDiagnostic diagnostic;

    auto llvmModule = llvm::parseAssemblyString(
    llvmResult.llvm_ir,
    diagnostic,
    llvmContext
    );

    if (!llvmModule) {

     std::cerr << "Failed to parse generated LLVM IR:\n";

     diagnostic.print("ChronoSynth", llvm::errs());

    return 1;
     }

    // Set up LLVM's New Pass Manager.
    llvm::PassBuilder passBuilder;

    llvm::ModuleAnalysisManager moduleAnalysisManager;

    passBuilder.registerModuleAnalyses(moduleAnalysisManager);

// Create a module pass manager.
    llvm::ModulePassManager passManager;

// Register our custom pass.
    passManager.addPass(ChronoSynthLLVMAnalysisPass());

// Execute the pass on ChronoSynth's generated LLVM module.
    passManager.run(*llvmModule, moduleAnalysisManager);

    std::cout << "[8/8] [OK] LLVM Analysis Pass completed\n";
    reportStage("8. LLVM IR analysis");



    // Save stage-level timing results.
    std::ofstream timingFile("chrono_stage_timings.csv");

    timingFile << "Stage,Time_us,Time_ms\n";

    double totalTimeUs = 0.0;

    for (const auto &entry : timings) {
        timingFile << entry.first << ","
                   << std::fixed << std::setprecision(2)
                   << entry.second << ","
                   << entry.second / 1000.0 << "\n";

        totalTimeUs += entry.second;
    }

    timingFile << "TOTAL,"
               << totalTimeUs << ","
               << totalTimeUs / 1000.0 << "\n";

    timingFile.close();

    std::cout << "\nTotal measured stage time: "
              << totalTimeUs / 1000.0 << " ms\n";

    std::cout << "Stage timings saved to chrono_stage_timings.csv\n";

    // Dump artifacts to disk for inspection
    std::ofstream("chrono_send_e2e.ll") << llvmResult.llvm_ir;
    std::ofstream("chrono_send_e2e.json") << control::instructionsToJson(
        instructions,
        control::ControlIRMetadata{1, "basys3", 1000}).dump(2);

    std::cout << "\n=== ALL 8 STAGES PASSED ===\n";
    std::cout << "Artifacts written:\n";
    std::cout << "  chrono_send_e2e.ll   (x86-64 LLVM IR)\n";
    std::cout << "  chrono_send_e2e.json (Control IR)\n";
    return 0;
}
