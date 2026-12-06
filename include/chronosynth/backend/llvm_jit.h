#ifndef CHRONOSYNTH_BACKEND_LLVM_JIT_H
#define CHRONOSYNTH_BACKEND_LLVM_JIT_H

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace chronosynth::backend {

// Per-opcode cycle cost.  Used by both backends.  The ORC path sums
// these across each basic block and inserts one __chronosynth_tick at
// the block entry; the subprocess path does the same via a textual
// IR rewriter.  Summing the tick calls yields a deterministic, cycle
// approximate total that is stable across runs.
struct TimingModel {
    uint64_t alu_cycles     = 1;
    uint64_t mul_cycles     = 3;
    uint64_t div_cycles     = 10;
    uint64_t mem_cycles     = 2;
    uint64_t branch_cycles  = 1;
    uint64_t call_cycles    = 2;
    uint64_t default_cycles = 1;
};

struct JITOptions {
    TimingModel timing;
    bool        instrument_for_cycles = true;
    bool        verbose               = false;
    bool        force_subprocess      = false;
    std::string lli_path;               // empty => auto-detect
};

struct JITResult {
    bool        success      = false;
    uint64_t    cycles       = 0;
    uint64_t    wall_ns      = 0;
    int64_t     return_value = 0;
    std::string stdout_text;
    std::string stderr_text;
    std::string error;
    std::string backend;      // "orc" or "lli"
};

class LLVMJIT {
public:
    explicit LLVMJIT(JITOptions opts = {});
    ~LLVMJIT();

    LLVMJIT(const LLVMJIT&)            = delete;
    LLVMJIT& operator=(const LLVMJIT&) = delete;

    // Run already-generated LLVM IR text.  Invokes @entry_name with up
    // to two i64 arguments (or zero).  Returns JITResult; check .success.
    JITResult runIR(const std::string& llvm_ir_text,
                    const std::vector<uint64_t>& args = {},
                    const std::string& entry_name = "main");

    JITResult runFile(const std::string& path,
                      const std::vector<uint64_t>& args = {},
                      const std::string& entry_name = "main");

    void     resetCycles();
    uint64_t cycles() const;

    bool usingORC()        const;
    bool usingSubprocess() const;
    const JITOptions& options() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

// Runtime hooks referenced by instrumented IR (C ABI, no mangling).
extern "C" void     __chronosynth_tick(uint64_t cost);
extern "C" uint64_t __chronosynth_get_cycles();
extern "C" void     __chronosynth_reset_cycles();

} // namespace chronosynth::backend

#endif
