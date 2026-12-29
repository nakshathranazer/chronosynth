# ChronoSynth

C++ compiler infrastructure for quantum error-correction (QEC) control workloads, with hardware-aware scheduling and host/FPGA code-generation backends.

ChronoSynth takes QEC-related operations through an MLIR-based compiler pipeline, applies verification and resource analysis, schedules operations using Z3, and lowers the resulting schedule into a control intermediate representation (CHIR).

The project currently includes an LLVM IR host backend, Linux runtime components and an FPGA backend targeting the Basys 3.

**Repository:** https://github.com/nakshathranazer/chronosynth

## Architecture

```text
              QEC Workload
                   |
                   v
            Chrono MLIR Dialect
                   |
                   v
          Verification / Analysis
                   |
                   v
             XAG Lowering
                   |
                   v
          Constraint Scheduler
                  (Z3)
                   |
                   v
          Hardware-Aware Schedule
                   |
                   v
               Control IR
                   |
           +-------+-------+
           |               |
           v               v
       LLVM Backend    FPGA Backend
           |               |
           v               v
      LLVM IR          Verilog
           |               |
           v               v
      Linux Runtime   FPGA Toolchain
```

## Compiler Pipeline

### MLIR Dialect

ChronoSynth defines a custom MLIR dialect for representing QEC control operations.

The current dialect includes operations such as:

- `chrono.prepare`
- `chrono.cx_sweep`
- `chrono.measure`
- `chrono.send`

The dialect includes operation verifiers and compiler passes for validating and transforming the input representation.

Implemented passes and components include:

- TimingPreserver
- ResourceValidation
- MLIR-to-XAG lowering

### Logic Representation

The compiler uses an XAG representation for logic-oriented transformations.

The project integrates with mockturtle and related logic synthesis infrastructure.

### Constraint-Based Scheduler

The scheduling component uses Z3 to construct schedules under hardware and timing constraints.

The current model accounts for:

- Operation dependencies.
- Resource conflicts.
- Resource availability.
- Operation latency.
- Execution deadlines.
- Schedule makespan.

When the constraint solver cannot find a valid schedule, UNSAT-core diagnostics are used to help identify conflicting constraints.

A greedy scheduling fallback is also available.

The current resource model is conservative in some cases and can serialize operations that may be executable concurrently. Improving resource modelling and scheduling efficiency remains part of the work.

### Control IR

The compiler lowers scheduled operations into a control-oriented intermediate representation (CHIR).

Current instruction types include:

- `PULSE`
- `DIGITAL`
- `MEASURE`
- `FEEDBACK`
- `WAIT`
- `MERGE`

CHIR supports JSON and binary representations and acts as the interface between scheduling and backend generation.

## Backends and Runtime

### LLVM Host Backend

ChronoSynth includes an LLVM IR emitter targeting Linux x86-64.

This provides a host-side compilation path for the generated control representation.

### Linux Runtime

The Phase 4 implementation adds host runtime infrastructure, including:

- Linux x86-64 runtime components.
- Serial communication.
- Peer-related functionality.

These components provide the host-side infrastructure for working with compiled control instructions.

### FPGA Backend

The Phase 5 implementation adds an FPGA backend targeting the Basys 3 development board, based on the Xilinx Artix-7 XC7A35T.

Current components include:

- FPGA backend infrastructure.
- CHIR-to-Verilog generation.
- RTL control logic.
- Toolchain integration.
- Python validation utilities.
- CLI and shell wrappers.

The FPGA toolchain flow integrates:

- **Yosys** — RTL synthesis.
- **nextpnr** — place and route.
- **icetime** — timing analysis.

The intended flow is:

```text
       CHIR
         |
         v
   Verilog Generation
         |
         v
    RTL Validation
         |
         v
    Yosys Synthesis
         |
         v
 nextpnr Place and Route
         |
         v
   icetime Analysis
```

RTL generation and toolchain integration should not be confused with physical FPGA validation. Running the generated design on a physical board is a separate validation step.

## Technology Stack

| Component | Technology |
|---|---|
| Primary language | C++ |
| Scripting and utilities | Python |
| Compiler infrastructure | LLVM, MLIR |
| Constraint solving | Z3 |
| Logic representation | XAG |
| Logic synthesis infrastructure | mockturtle, Tweedledum |
| Quantum tooling | Qiskit |
| Host backend | LLVM IR |
| Hardware description | Verilog |
| FPGA synthesis | Yosys |
| FPGA place and route | nextpnr |
| Timing analysis | icetime |
| Build system | CMake |

## Build Instructions

### Dependencies

Required:

- Linux
- CMake
- C++ compiler
- Z3
- pybind11
- Python 3

Required when MLIR support is enabled:

- LLVM
- MLIR

For FPGA toolchain workflows:

- Yosys
- nextpnr
- icetime

### Clone the repository

```bash
git clone https://github.com/nakshathranazer/chronosynth.git
cd chronosynth
```

### Configure

MLIR support is disabled by default.

To enable the MLIR dialect and related compiler components:

```bash
cmake -S . -B build \
    -DCHRONOSYNTH_USE_MLIR=ON
```

If LLVM and MLIR are installed outside the default system paths, specify their CMake package directories:

```bash
cmake -S . -B build \
    -DCHRONOSYNTH_USE_MLIR=ON \
    -DLLVM_DIR=/path/to/llvm/lib/cmake/llvm \
    -DMLIR_DIR=/path/to/llvm/lib/cmake/mlir
```

### Build

```bash
cmake --build build -j2
```

### Run tests

```bash
ctest --test-dir build --output-on-failure
```

For verbose test output:

```bash
ctest --test-dir build -V
```

The repository also includes end-to-end test targets, including `test_chrono_send_e2e`, depending on the configured build.

## Development Status

The project has progressed through the following implementation phases:

| Phase | Scope |
|---|---|
| Phase 1–3 | Compiler infrastructure, MLIR dialect, verification, QEC representations and constraint-based scheduling |
| Phase 4 | Linux x86-64 host runtime, serial communication and peer components |
| Phase 5 | Basys 3 FPGA backend and CHIR-to-Verilog generation |

The repository contains implementations across the compiler, scheduler, runtime and FPGA backend.

### Current Work and Limitations

Areas that still need development and validation include:

- More accurate modelling of hardware resource concurrency.
- Improving scheduler performance and reducing constraint-solving overhead.
- Better correlation between compiler-level timing estimates and hardware implementation results.
- Expanding RTL simulation and regression coverage.
- Validating generated designs on physical FPGA hardware.
- Extending the supported QEC operations and workloads.

## Project Organisation

The implementation is organised around the following areas:

- MLIR dialect and compiler passes.
- QEC workload representation.
- XAG-based logic representation.
- Constraint-based scheduler.
- Control IR and serialization.
- LLVM host backend.
- Linux runtime.
- FPGA backend and toolchain utilities.

Refer to the source tree for individual implementation details.

## Author

Nakshathra Nazer Karakkadan
