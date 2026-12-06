#include "chronosynth/backend/llvm_jit.h"

#include <cassert>
#include <iostream>

using namespace chronosynth::backend;

int main() {
    // --- Test 1: simple return ---
    {
        LLVMJIT jit;
        std::cout << "[backend] " << (jit.usingORC() ? "ORC JIT" :
                       (jit.usingSubprocess() ? "lli subprocess" : "none"))
                  << "\n";
        if (!jit.usingORC() && !jit.usingSubprocess()) {
            std::cerr << "FAIL: no JIT backend available\n";
            return 1;
        }
        auto r = jit.runIR(R"(
define i32 @main() {
  ret i32 42
}
)");
        if (!r.success) {
            std::cerr << "Test 1 FAIL: " << r.error << "\n"; return 1;
        }
        if (r.return_value != 42) {
            std::cerr << "Test 1 FAIL: expected 42, got " << r.return_value << "\n";
            return 1;
        }
        std::cout << "Test 1 PASS (simple return): result=" << r.return_value << "\n";
    }

    // --- Test 2: loop with cycle counting ---
    {
        LLVMJIT jit;
        auto r = jit.runIR(R"(
define i32 @main() {
entry:
  br label %loop
loop:
  %i = phi i32 [ 0, %entry ], [ %next, %loop ]
  %next = add i32 %i, 1
  %done = icmp eq i32 %next, 10
  br i1 %done, label %exit, label %loop
exit:
  ret i32 %next
}
)");
        if (!r.success) {
            std::cerr << "Test 2 FAIL: " << r.error << "\n"; return 1;
        }
        if (r.return_value != 10) {
            std::cerr << "Test 2 FAIL: expected 10, got " << r.return_value << "\n";
            return 1;
        }
        if (r.cycles == 0) {
            std::cerr << "Test 2 FAIL: expected cycles > 0, got 0\n"; return 1;
        }
        if (r.cycles > 500) {
            std::cerr << "Test 2 FAIL: cycles=" << r.cycles << " suspiciously high\n";
            return 1;
        }
        std::cout << "Test 2 PASS (loop): result=" << r.return_value
                  << " cycles=" << r.cycles << "\n";
    }

    // --- Test 3: invalid IR is rejected ---
    {
        LLVMJIT jit;
        auto r = jit.runIR("this is not valid LLVM IR");
        if (r.success) {
            std::cerr << "Test 3 FAIL: invalid IR accepted\n"; return 1;
        }
        std::cout << "Test 3 PASS (invalid IR rejected)\n";
    }

    // --- Test 4: no-instrument mode still executes correctly ---
    {
        JITOptions opts;
        opts.instrument_for_cycles = false;
        LLVMJIT jit(opts);
        auto r = jit.runIR(R"(
define i32 @main() {
  ret i32 7
}
)");
        if (!r.success || r.return_value != 7) {
            std::cerr << "Test 4 FAIL: " << r.error << " result=" << r.return_value << "\n";
            return 1;
        }
        std::cout << "Test 4 PASS (no-instrument mode)\n";
    }

    std::cout << "All LLVM JIT tests passed.\n";
    return 0;
}
