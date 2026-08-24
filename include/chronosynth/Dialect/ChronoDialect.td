// Chrono Dialect – for quantum/classical control with timing & resource annotations.
// This TableGen file defines the dialect, operations, and attributes.

#ifndef CHRONO_DIALECT_TD
#define CHRONO_DIALECT_TD

include "mlir/IR/AttrTypeBase.td"
include "mlir/IR/OpBase.td"
include "mlir/IR/OpBase.td"

// ---------- The Dialect ----------
def Chrono_Dialect : Dialect {
  let name = "chrono";
  let summary = "A dialect for quantum/classical control with timing and resource annotations.";
  let description = [{
    The Chrono dialect provides operations for quantum circuits, classical arithmetic,
    and real-time control loops. Each operation can carry latency (in cycles or ns),
    resource binding (e.g., LUT array, DSP slice), and an optional deadline (in ns).
  }];
  let cppNamespace = "chrono";
}

// ---------- Attributes ----------
def LatencyAttr : Attr<CPred<"$_self.isa<IntegerAttr>()">, "integer latency (cycles or ns)"> {
  let storageType = "mlir::IntegerAttr";
  let returnType = "uint64_t";
  let constBuilderCall = "mlir::IntegerAttr::get($_builder.getIntegerType(64), $0)";
}

def ResourceAttr : Attr<CPred<"$_self.isa<StringAttr>()">, "resource name (e.g., \"lut_array[0]\")"> {
  let storageType = "mlir::StringAttr";
  let returnType = "std::string";
  let constBuilderCall = "mlir::StringAttr::get($_builder.getContext(), $0)";
}

def DeadlineAttr : Attr<CPred<"$_self.isa<IntegerAttr>()">, "optional deadline in ns (0 = none)"> {
  let storageType = "mlir::IntegerAttr";
  let returnType = "uint64_t";
  let constBuilderCall = "mlir::IntegerAttr::get($_builder.getIntegerType(64), $0)";
}

// ---------- Base Operation with common attributes ----------
class ChronoOp<string mnemonic, list<Trait> traits = []> :
    Op<Chrono_Dialect, mnemonic, traits> {
  let summary = "Base Chrono operation with latency, resource, deadline";
  let description = [{
    Every Chrono operation may have:
      - latency (required) : integer number of cycles or nanoseconds.
      - resource (required) : string naming the hardware resource (e.g., "lut0", "dsp0").
      - deadline (optional) : integer deadline in ns.
  }];
  let arguments = (ins
    LatencyAttr:$latency,
    ResourceAttr:$resource,
    OptionalAttr<DeadlineAttr>:$deadline
  );
}

// ---------- Quantum Operations ----------
def PrepareXOp : ChronoOp<"prepare_x"> {
  let summary = "Prepare an X‑type ancilla qubit";
  let arguments = (ins
    LatencyAttr:$latency,
    ResourceAttr:$resource,
    OptionalAttr<DeadlineAttr>:$deadline,
    Variadic<AnyType>:$qubits
  );
  let results = (outs AnyType:$ancilla);
}

def PrepareZOp : ChronoOp<"prepare_z"> {
  let summary = "Prepare a Z‑type ancilla qubit";
  let arguments = (ins
    LatencyAttr:$latency,
    ResourceAttr:$resource,
    OptionalAttr<DeadlineAttr>:$deadline,
    Variadic<AnyType>:$qubits
  );
  let results = (outs AnyType:$ancilla);
}

def CXSweepOp : ChronoOp<"cx_sweep"> {
  let summary = "Perform a CNOT sweep for X or Z stabilizers";
  let arguments = (ins
    LatencyAttr:$latency,
    ResourceAttr:$resource,
    OptionalAttr<DeadlineAttr>:$deadline,
    AnyType:$ancilla,
    Variadic<AnyType>:$data_qubits,
    StringAttr:$stabilizer_type   // "X" or "Z"
  );
}

def MeasureOp : ChronoOp<"measure"> {
  let summary = "Measure ancilla qubits";
  let arguments = (ins
    LatencyAttr:$latency,
    ResourceAttr:$resource,
    OptionalAttr<DeadlineAttr>:$deadline,
    Variadic<AnyType>:$qubits
  );
  let results = (outs AnyType:$syndrome);
}

def SendOp : ChronoOp<"send"> {
  let summary = "Send syndrome bits to decoder";
  let arguments = (ins
    LatencyAttr:$latency,
    ResourceAttr:$resource,
    OptionalAttr<DeadlineAttr>:$deadline,
    AnyType:$data
  );
  let results = (outs);
}

// ---------- Classical Operations (from XAG) ----------
def XAGXorOp : ChronoOp<"xag_xor"> {
  let summary = "XOR gate from XAG";
  let arguments = (ins
    LatencyAttr:$latency,
    ResourceAttr:$resource,
    OptionalAttr<DeadlineAttr>:$deadline,
    AnyType:$lhs,
    AnyType:$rhs
  );
  let results = (outs AnyType:$result);
}

def XAGAndOp : ChronoOp<"xag_and"> {
  let summary = "AND gate from XAG";
  let arguments = (ins
    LatencyAttr:$latency,
    ResourceAttr:$resource,
    OptionalAttr<DeadlineAttr>:$deadline,
    AnyType:$lhs,
    AnyType:$rhs
  );
  let results = (outs AnyType:$result);
}

// ---------- Control Flow ----------
def ParallelOp : ChronoOp<"parallel"> {
  let summary = "Execute a set of operations in parallel";
  let arguments = (ins
    LatencyAttr:$latency,
    ResourceAttr:$resource,
    OptionalAttr<DeadlineAttr>:$deadline
  );
  let regions = (region);
  let hasVerifier = 1;
}

#endif // CHRONO_DIALECT_TD

// ---------- Decoder Operations ----------
def ExpectOp : ChronoOp<"expect"> {
  let summary = "Wait for decoder response (inter‑FPGA communication)";
  let description = [{
    Models the expectation that a decoder result will arrive after a certain latency.
    Typically used after `chrono.send`. The operation carries a latency (600 ns default)
    and an optional deadline (850 ns default).
  }];
  let arguments = (ins
    LatencyAttr:$latency,
    ResourceAttr:$resource,
    OptionalAttr<DeadlineAttr>:$deadline,
    AnyType:$send_handle   // reference to the sent syndrome
  );
  let results = (outs AnyType:$decoder_result);
}

// ---------- Decoder Operations ----------
def ExpectOp : ChronoOp<"expect"> {
  let summary = "Wait for decoder response (inter‑FPGA communication)";
  let description = [{
    Models the expectation that a decoder result will arrive after a certain latency.
    Typically used after `chrono.send`. The operation carries a latency (600 ns default)
    and an optional deadline (850 ns default).
  }];
  let arguments = (ins
    LatencyAttr:$latency,
    ResourceAttr:$resource,
    OptionalAttr<DeadlineAttr>:$deadline,
    AnyType:$send_handle
  );
  let results = (outs AnyType:$decoder_result);
}
