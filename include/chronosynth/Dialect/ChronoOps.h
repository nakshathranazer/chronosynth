// =====================================================================
// ChronoOps.h  --  BUILD SOURCE OF TRUTH for the Chrono dialect ops.
// =====================================================================
//
// This header defines the Chrono ops' C++ classes, builders, parsers,
// printers, and verifiers.  src/Dialect/ChronoDialect.cpp registers
// exactly the ops declared here.
//
// It is deliberately hand-written (not generated from ChronoDialect.td)
// because the Chrono ops need custom verifiers that TableGen would only
// express as extra C++ anyway, and because ChronoOps.h is also consumed
// by MLIRToXAG.cpp through ChronoDialect.h.
//
// ChronoDialect.td is a parallel, documentation/validation-only summary
// of the same surface.  If you add or change an op:
//   1. Edit this file.
//   2. Mirror the change in ChronoDialect.td so mlir-tblgen stays green.
//   3. Add the op to ChronoDialect::ChronoDialect()'s addOperations<>.
//
// Do not generate a second set of op classes from the .td; two
// competing sources of truth for the dialect surface is exactly what
// this comment exists to prevent.
// =====================================================================
#pragma once

#include "mlir/IR/OpDefinition.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/BuiltinTypes.h"
#include "mlir/IR/OperationSupport.h"
#include "mlir/IR/OpImplementation.h"   // <-- provides complete OpAsmPrinter/OpAsmParser
#include "llvm/ADT/ArrayRef.h"

namespace chronosynth {

namespace detail {

// Shared check for "N qubits in -> N qubits/bits out" ops (prepare, measure).
inline mlir::LogicalResult verifyOneResultPerOperand(mlir::Operation *op,
                                                      llvm::StringRef mnemonic) {
  if (op->getNumOperands() == 0)
    return op->emitOpError() << mnemonic << ": requires at least one qubit operand";
  if (op->getNumOperands() != op->getNumResults())
    return op->emitOpError()
           << mnemonic << ": expected one result per input qubit (got "
           << op->getNumOperands() << " operands, " << op->getNumResults()
           << " results)";
  return mlir::success();
}

// Shared check for binary/n-ary XAG gates (xag_xor, xag_and).
inline mlir::LogicalResult verifyXagGate(mlir::Operation *op, llvm::StringRef mnemonic) {
  if (op->getNumOperands() < 2)
    return op->emitOpError() << mnemonic << ": requires at least two input operands";
  if (op->getNumResults() != 1)
    return op->emitOpError() << mnemonic << ": expects exactly one result";
  return mlir::success();
}

} // namespace detail

// ---------------------------------------------------------------------
// PrepareXOp / PrepareZOp
// ---------------------------------------------------------------------
class PrepareXOp : public mlir::Op<PrepareXOp> {
public:
  using mlir::Op<PrepareXOp>::Op;
  static llvm::StringRef getOperationName() { return "chrono.prepare_x"; }
  static void build(mlir::OpBuilder &builder, mlir::OperationState &state) {}
  static llvm::ArrayRef<llvm::StringRef> getAttributeNames() { return {}; }
  static mlir::ParseResult parse(mlir::OpAsmParser &parser, mlir::OperationState &result) {
    return mlir::success();
  }
  void print(mlir::OpAsmPrinter &p) { p.printKeywordOrString(getOperationName()); }
  mlir::LogicalResult verify() {
    return detail::verifyOneResultPerOperand(getOperation(), "chrono.prepare_x");
  }
};

class PrepareZOp : public mlir::Op<PrepareZOp> {
public:
  using mlir::Op<PrepareZOp>::Op;
  static llvm::StringRef getOperationName() { return "chrono.prepare_z"; }
  static void build(mlir::OpBuilder &builder, mlir::OperationState &state) {}
  static llvm::ArrayRef<llvm::StringRef> getAttributeNames() { return {}; }
  static mlir::ParseResult parse(mlir::OpAsmParser &parser, mlir::OperationState &result) {
    return mlir::success();
  }
  void print(mlir::OpAsmPrinter &p) { p.printKeywordOrString(getOperationName()); }
  mlir::LogicalResult verify() {
    return detail::verifyOneResultPerOperand(getOperation(), "chrono.prepare_z");
  }
};

// ---------------------------------------------------------------------
// CXSweepOp: ancilla (1) + data (>=1) + basis attr in {"X","Z"}
// ---------------------------------------------------------------------
class CXSweepOp : public mlir::Op<CXSweepOp> {
public:
  using mlir::Op<CXSweepOp>::Op;
  static llvm::StringRef getOperationName() { return "chrono.cx_sweep"; }
  static void build(mlir::OpBuilder &builder, mlir::OperationState &state) {}
  static llvm::ArrayRef<llvm::StringRef> getAttributeNames() {
    static llvm::StringRef names[] = {"basis"};
    return names;
  }
  static mlir::ParseResult parse(mlir::OpAsmParser &parser, mlir::OperationState &result) {
    return mlir::success();
  }
  void print(mlir::OpAsmPrinter &p) { p.printKeywordOrString(getOperationName()); }
  mlir::LogicalResult verify() {
    mlir::Operation *op = getOperation();
    if (op->getNumOperands() < 2)
      return op->emitOpError()
             << "chrono.cx_sweep: requires an ancilla operand and at least one data qubit";
    auto basisAttr = op->getAttrOfType<mlir::StringAttr>("basis");
    if (!basisAttr)
      return op->emitOpError() << "chrono.cx_sweep: missing required 'basis' string attribute";
    auto basis = basisAttr.getValue();
    if (basis != "X" && basis != "Z")
      return op->emitOpError()
             << "chrono.cx_sweep: 'basis' must be \"X\" or \"Z\", got \"" << basis << "\"";
    return mlir::success();
  }
};

// ---------------------------------------------------------------------
// MeasureOp: qubits (>=1) -> syndrome, one bit per qubit
// ---------------------------------------------------------------------
class MeasureOp : public mlir::Op<MeasureOp> {
public:
  using mlir::Op<MeasureOp>::Op;
  static llvm::StringRef getOperationName() { return "chrono.measure"; }
  static void build(mlir::OpBuilder &builder, mlir::OperationState &state) {}
  static llvm::ArrayRef<llvm::StringRef> getAttributeNames() { return {}; }
  static mlir::ParseResult parse(mlir::OpAsmParser &parser, mlir::OperationState &result) {
    return mlir::success();
  }
  void print(mlir::OpAsmPrinter &p) { p.printKeywordOrString(getOperationName()); }
  mlir::LogicalResult verify() {
    return detail::verifyOneResultPerOperand(getOperation(), "chrono.measure");
  }
};

// ---------------------------------------------------------------------
// SendOp: data (1) -> @target (SymbolRefAttr), no results
// ---------------------------------------------------------------------
class SendOp : public mlir::Op<SendOp> {
public:
  using mlir::Op<SendOp>::Op;
  static llvm::StringRef getOperationName() { return "chrono.send"; }
  static void build(mlir::OpBuilder &builder, mlir::OperationState &state) {}
  static llvm::ArrayRef<llvm::StringRef> getAttributeNames() {
    static llvm::StringRef names[] = {"target"};
    return names;
  }
  static mlir::ParseResult parse(mlir::OpAsmParser &parser, mlir::OperationState &result) {
    return mlir::success();
  }
  void print(mlir::OpAsmPrinter &p) { p.printKeywordOrString(getOperationName()); }
  mlir::LogicalResult verify() {
    mlir::Operation *op = getOperation();
    if (op->getNumOperands() != 1)
      return op->emitOpError() << "chrono.send: expects exactly one data operand";
    if (!op->getAttrOfType<mlir::SymbolRefAttr>("target"))
      return op->emitOpError() << "chrono.send: missing required 'target' symbol reference";
    // Task 19: the decoder is a first-class citizen in the IR.  Every send
    // must declare its latency envelope so the scheduler can place it.
    if (!op->getAttrOfType<mlir::IntegerAttr>("latency"))
      return op->emitOpError()
             << "chrono.send: missing required 'latency' integer attribute "
                "(ns the transfer occupies the link, e.g. 10)";
    if (!op->getAttrOfType<mlir::IntegerAttr>("deadline"))
      return op->emitOpError()
             << "chrono.send: missing required 'deadline' integer attribute "
                "(ns by which the transfer must complete, e.g. 850)";
    return mlir::success();
  }
};

// ---------------------------------------------------------------------
// ExpectOp: qubits (>=1) -> result (1)
// ---------------------------------------------------------------------
class ExpectOp : public mlir::Op<ExpectOp> {
public:
  using mlir::Op<ExpectOp>::Op;
  static llvm::StringRef getOperationName() { return "chrono.expect"; }
  static void build(mlir::OpBuilder &builder, mlir::OperationState &state) {}
  static llvm::ArrayRef<llvm::StringRef> getAttributeNames() { return {}; }
  static mlir::ParseResult parse(mlir::OpAsmParser &parser, mlir::OperationState &result) {
    return mlir::success();
  }
  void print(mlir::OpAsmPrinter &p) { p.printKeywordOrString(getOperationName()); }
  mlir::LogicalResult verify() {
    mlir::Operation *op = getOperation();
    if (op->getNumOperands() == 0)
      return op->emitOpError() << "chrono.expect: requires at least one qubit operand";
    if (op->getNumResults() != 1)
      return op->emitOpError() << "chrono.expect: expects exactly one result";
    // Task 19: symmetric with chrono.send -- the decoder's response must be
    // bracketed by an explicit latency and deadline.
    if (!op->getAttrOfType<mlir::IntegerAttr>("latency"))
      return op->emitOpError()
             << "chrono.expect: missing required 'latency' integer attribute "
                "(decoder latency in ns, e.g. 600)";
    if (!op->getAttrOfType<mlir::IntegerAttr>("deadline"))
      return op->emitOpError()
             << "chrono.expect: missing required 'deadline' integer attribute "
                "(round deadline in ns, e.g. 850)";
    return mlir::success();
  }
};

// ---------------------------------------------------------------------
// XAGXorOp / XAGAndOp: inputs (>=2) -> output (1)
// ---------------------------------------------------------------------
class XAGXorOp : public mlir::Op<XAGXorOp> {
public:
  using mlir::Op<XAGXorOp>::Op;
  static llvm::StringRef getOperationName() { return "chrono.xag_xor"; }
  static void build(mlir::OpBuilder &builder, mlir::OperationState &state) {}
  static llvm::ArrayRef<llvm::StringRef> getAttributeNames() { return {}; }
  static mlir::ParseResult parse(mlir::OpAsmParser &parser, mlir::OperationState &result) {
    return mlir::success();
  }
  void print(mlir::OpAsmPrinter &p) { p.printKeywordOrString(getOperationName()); }
  mlir::LogicalResult verify() {
    return detail::verifyXagGate(getOperation(), "chrono.xag_xor");
  }
};

class XAGAndOp : public mlir::Op<XAGAndOp> {
public:
  using mlir::Op<XAGAndOp>::Op;
  static llvm::StringRef getOperationName() { return "chrono.xag_and"; }
  static void build(mlir::OpBuilder &builder, mlir::OperationState &state) {}
  static llvm::ArrayRef<llvm::StringRef> getAttributeNames() { return {}; }
  static mlir::ParseResult parse(mlir::OpAsmParser &parser, mlir::OperationState &result) {
    return mlir::success();
  }
  void print(mlir::OpAsmPrinter &p) { p.printKeywordOrString(getOperationName()); }
  mlir::LogicalResult verify() {
    return detail::verifyXagGate(getOperation(), "chrono.xag_and");
  }
};

// ---------------------------------------------------------------------
// ParallelOp: one region body; optional 'deadline' must be an integer;
// body must not be structurally empty.
// ---------------------------------------------------------------------
class ParallelOp : public mlir::Op<ParallelOp, mlir::OpTrait::OneRegion> {
public:
  using mlir::Op<ParallelOp, mlir::OpTrait::OneRegion>::Op;
  static llvm::StringRef getOperationName() { return "chrono.parallel"; }
  static void build(mlir::OpBuilder &builder, mlir::OperationState &state) {
    state.addRegion();
  }
  static llvm::ArrayRef<llvm::StringRef> getAttributeNames() {
    static llvm::StringRef names[] = {"deadline"};
    return names;
  }
  static mlir::ParseResult parse(mlir::OpAsmParser &parser, mlir::OperationState &result) {
    return mlir::success();
  }
  void print(mlir::OpAsmPrinter &p) { p.printKeywordOrString(getOperationName()); }
  mlir::LogicalResult verify() {
    mlir::Operation *op = getOperation();
    if (op->getNumRegions() != 1 || op->getRegion(0).empty())
      return op->emitOpError() << "chrono.parallel: requires a non-empty body region";
    if (op->getRegion(0).front().empty())
      return op->emitOpError() << "chrono.parallel: body block must contain at least one operation";
    if (auto deadlineAttr = op->getAttr("deadline")) {
      if (!mlir::isa<mlir::IntegerAttr>(deadlineAttr))
        return op->emitOpError() << "chrono.parallel: 'deadline' attribute must be an integer";
    }
    return mlir::success();
  }
};

} // namespace chronosynth
