// =====================================================================
// ChronoDialect.td  --  DOCUMENTATION / VALIDATION ONLY
// =====================================================================
//
// This file is NOT the build source of truth for the Chrono dialect.
// The C++ op definitions, verifiers, and builders used by the compiler
// live in:
//
//     include/chronosynth/Dialect/ChronoOps.h
//
// which is what src/Dialect/ChronoDialect.cpp includes.
//
// This .td is kept because:
//   * tests/unit/cpp/test_chrono_dialect.cpp runs `mlir-tblgen` over it
//     as a cheap syntax/schema sanity check on the op/attr surface.
//   * It is a compact, tool-readable summary of the dialect.
//
// If you add or change an op:
//   1. Edit ChronoOps.h  (the real definition).
//   2. Mirror the change here so mlir-tblgen stays green.
//   3. Update src/Dialect/ChronoDialect.cpp's addOperations<> list.
//
// Do NOT generate C++ from this file at build time; the build does not
// depend on it and mixing a generated surface with the hand-written
// ChronoOps.h would give two competing sources of truth.
// =====================================================================
#ifndef CHRONO_DIALECT_TD
#define CHRONO_DIALECT_TD

include "mlir/IR/DialectBase.td"
include "mlir/IR/AttrTypeBase.td"
include "mlir/IR/OpBase.td"

def Chrono_Dialect : Dialect {
  let name = "chrono";
  let summary = "Chronosynth timing-aware IR dialect";
  let description = [{
    Dialect for quantum control operations with timing/resource/deadline annotations.
  }];
  let cppNamespace = "chronosynth";
}

// ---------- Attributes ----------
def LatencyAttr : AttrDef<Chrono_Dialect, "Latency"> {
  let mnemonic = "latency";
  let summary = "Latency in nanoseconds";
  let parameters = (ins "uint64_t":$value);
}
def ResourceAttr : AttrDef<Chrono_Dialect, "Resource"> {
  let mnemonic = "resource";
  let summary = "Resource identifier";
  let parameters = (ins "StringRef":$value);
}
def DeadlineAttr : AttrDef<Chrono_Dialect, "Deadline"> {
  let mnemonic = "deadline";
  let summary = "Deadline in nanoseconds";
  let parameters = (ins "uint64_t":$value);
}

// ---------- Operations ----------

def PrepareXOp : Op<Chrono_Dialect, "prepare_x"> {
  let summary = "Prepare X-type ancilla";
  let arguments = (ins Variadic<AnyType>:$qubits);
  let results = (outs Variadic<AnyType>:$results);
}
def PrepareZOp : Op<Chrono_Dialect, "prepare_z"> {
  let summary = "Prepare Z-type ancilla";
  let arguments = (ins Variadic<AnyType>:$qubits);
  let results = (outs Variadic<AnyType>:$results);
}

def CXSweepOp : Op<Chrono_Dialect, "cx_sweep"> {
  let summary = "CNOT sweep for stabilizer extraction";
  let arguments = (ins AnyType:$ancilla, Variadic<AnyType>:$data, StrAttr:$basis);
  let results = (outs);
}

def MeasureOp : Op<Chrono_Dialect, "measure"> {
  let summary = "Measure ancilla qubits";
  let arguments = (ins Variadic<AnyType>:$qubits);
  let results = (outs Variadic<AnyType>:$syndrome);
}

def SendOp : Op<Chrono_Dialect, "send"> {
  let summary = "Send data to decoder";
  let arguments = (ins AnyType:$data, SymbolRefAttr:$target);
  let results = (outs);
}

def ExpectOp : Op<Chrono_Dialect, "expect"> {
  let summary = "Expectation value measurement";
  let arguments = (ins Variadic<AnyType>:$qubits);
  let results = (outs AnyType:$result);
}

def XAGXorOp : Op<Chrono_Dialect, "xag_xor"> {
  let summary = "XOR gate from XAG network";
  let arguments = (ins Variadic<AnyType>:$inputs);
  let results = (outs AnyType:$output);
}

def XAGAndOp : Op<Chrono_Dialect, "xag_and"> {
  let summary = "AND gate from XAG network";
  let arguments = (ins Variadic<AnyType>:$inputs);
  let results = (outs AnyType:$output);
}

def ParallelOp : Op<Chrono_Dialect, "parallel"> {
  let summary = "Parallel region";
  let regions = (region AnyRegion:$body);
  let arguments = (ins OptionalAttr<DeadlineAttr>:$deadline);
}

#endif
