#include "chronosynth/backend/llvm_backend.h"

#include <algorithm>
#include <sstream>
#include <stdexcept>

namespace chronosynth::backend::llvm {

const char* targetArchName(TargetArch a) {
    switch (a) {
        case TargetArch::X86_64:       return "x86_64";
        case TargetArch::X86:          return "x86";
        case TargetArch::ARM_Cortex_M: return "arm_cortex_m";
        case TargetArch::ARM_Cortex_A: return "arm_cortex_a";
        case TargetArch::RISCV_RV32:   return "riscv32";
        case TargetArch::RISCV_RV64:   return "riscv64";
    }
    return "unknown";
}

const char* targetTriple(TargetArch a) {
    switch (a) {
        case TargetArch::X86_64:       return "x86_64-unknown-linux-gnu";
        case TargetArch::X86:          return "i386-unknown-linux-gnu";
        case TargetArch::ARM_Cortex_M: return "thumbv7m-none-eabi";
        case TargetArch::ARM_Cortex_A: return "aarch64-unknown-linux-gnu";
        case TargetArch::RISCV_RV32:   return "riscv32-unknown-elf";
        case TargetArch::RISCV_RV64:   return "riscv64-unknown-elf";
    }
    return "unknown-unknown-unknown";
}

DelayStrategy defaultDelayFor(TargetArch a) {
    switch (a) {
        case TargetArch::ARM_Cortex_M: return DelayStrategy::NopChain;
        case TargetArch::RISCV_RV32:   return DelayStrategy::NopChain;
        case TargetArch::RISCV_RV64:   return DelayStrategy::NopChain;
        case TargetArch::X86_64:
        case TargetArch::X86:
        case TargetArch::ARM_Cortex_A: return DelayStrategy::TimerPoll;
    }
    return DelayStrategy::NopChain;
}

uint64_t nsToCycles(uint64_t ns, uint64_t clock_period_ns) {
    if (clock_period_ns == 0)
        throw std::invalid_argument("nsToCycles: clock_period_ns must be > 0");
    if (ns == 0) return 1;
    return (ns + clock_period_ns - 1) / clock_period_ns;
}

namespace {

uint32_t opcodeCode(control::Opcode op) {
    switch (op) {
        case control::Opcode::PULSE:    return 0x01;
        case control::Opcode::DIGITAL:  return 0x02;
        case control::Opcode::MEASURE:  return 0x03;
        case control::Opcode::FEEDBACK: return 0x04;
        case control::Opcode::WAIT:     return 0x05;
        case control::Opcode::MERGE:    return 0x06;
    }
    return 0xFF;
}

bool isHostedTriple(const std::string& t) {
    return t.find("linux")   != std::string::npos
        || t.find("darwin")  != std::string::npos
        || t.find("windows") != std::string::npos;
}

void emitNops(std::ostringstream& os, uint64_t count) {
    if (count == 0) return;
    constexpr uint64_t CHUNK = 16;
    while (count > 0) {
        const uint64_t this_chunk = std::min(count, CHUNK);
        os << "  call void asm sideeffect \"";
        for (uint64_t i = 0; i < this_chunk; ++i) {
            if (i) os << "\\0A";
            os << "nop";
        }
        os << "\", \"~{memory}\"()\n";
        count -= this_chunk;
    }
}

void emitHal(std::ostringstream& os, const LLVMBackendConfig& cfg) {
    os << "; Memory-mapped I/O base address.  Mutable so tests / lli can\n";
    os << "; point it at a stack buffer.  Firmware normally leaves this at\n";
    os << "; the default and relies on the FPGA bus wrapper's address decode.\n";
    os << "@chronosynth_mmio_base = global i64 " << cfg.mmio_base
       << ", align 8\n\n";

    os << "; Register map (offsets from @chronosynth_mmio_base).\n";
    os << "@REG_CTRL      = constant i64 " << regs::CTRL      << "\n";
    os << "@REG_STATUS    = constant i64 " << regs::STATUS    << "\n";
    os << "@REG_OPCODE    = constant i64 " << regs::OPCODE    << "\n";
    os << "@REG_SYNDROME  = constant i64 " << regs::SYNDROME  << "\n";
    os << "@REG_TIMESTAMP = constant i64 " << regs::TIMESTAMP << "\n\n";

    os << "; HAL: 32-bit MMIO write at (base + offset).\n";
    os << "define void @chronosynth_mmio_write32(i64 %offset, i32 %value) {\n";
    os << "entry:\n";
    os << "  %base = load i64, ptr @chronosynth_mmio_base, align 8\n";
    os << "  %addr = add i64 %base, %offset\n";
    os << "  %ptr = inttoptr i64 %addr to ptr\n";
    os << "  store volatile i32 %value, ptr %ptr, align 4\n";
    os << "  ret void\n";
    os << "}\n\n";

    os << "; HAL: 32-bit MMIO read at (base + offset).\n";
    os << "define i32 @chronosynth_mmio_read32(i64 %offset) {\n";
    os << "entry:\n";
    os << "  %base = load i64, ptr @chronosynth_mmio_base, align 8\n";
    os << "  %addr = add i64 %base, %offset\n";
    os << "  %ptr = inttoptr i64 %addr to ptr\n";
    os << "  %v = load volatile i32, ptr %ptr, align 4\n";
    os << "  ret i32 %v\n";
    os << "}\n\n";

    os << "; HAL: override the MMIO base address (test / lli hook).\n";
    os << "define void @chronosynth_set_mmio_base(i64 %base) {\n";
    os << "entry:\n";
    os << "  store i64 %base, ptr @chronosynth_mmio_base, align 8\n";
    os << "  ret void\n";
    os << "}\n\n";

    os << "; Bitfield decode helpers for STATUS word.\n";
    os << "define i1 @chronosynth_status_busy(i32 %s) {\n";
    os << "  %b = and i32 %s, 1\n";
    os << "  %r = icmp ne i32 %b, 0\n";
    os << "  ret i1 %r\n";
    os << "}\n\n";
    os << "define i1 @chronosynth_status_done(i32 %s) {\n";
    os << "  %b = and i32 %s, 2\n";
    os << "  %r = icmp ne i32 %b, 0\n";
    os << "  ret i1 %r\n";
    os << "}\n\n";
    os << "define i1 @chronosynth_status_hard_fail(i32 %s) {\n";
    os << "  %b = and i32 %s, 4\n";
    os << "  %r = icmp ne i32 %b, 0\n";
    os << "  ret i1 %r\n";
    os << "}\n\n";

    os << "; Wait for FPGA STATUS.DONE, abort on STATUS.HARD_FAIL.\n";
    os << "; Returns 0 on success, 1 on hard_fail.\n";
    os << "define i32 @chronosynth_wait_done() {\n";
    os << "entry:\n";
    os << "  br label %loop\n\n";
    os << "loop:\n";
    os << "  %s = call i32 @chronosynth_mmio_read32(i64 " << regs::STATUS << ")\n";
    os << "  %fail = call i1 @chronosynth_status_hard_fail(i32 %s)\n";
    os << "  br i1 %fail, label %fail_exit, label %check_done\n\n";
    os << "check_done:\n";
    os << "  %done = call i1 @chronosynth_status_done(i32 %s)\n";
    os << "  br i1 %done, label %ok_exit, label %loop\n\n";
    os << "ok_exit:\n";
    os << "  ret i32 0\n\n";
    os << "fail_exit:\n";
    os << "  ret i32 1\n";
    os << "}\n\n";

    os << "; Precise delay via FPGA free-running cycle counter.\n";
    os << "; Returns only after `target` FPGA cycles have elapsed.\n";
    os << "define void @chronosynth_delay_cycles(i32 %target) {\n";
    os << "entry:\n";
    os << "  %t0 = call i32 @chronosynth_mmio_read32(i64 " << regs::TIMESTAMP << ")\n";
    os << "  br label %loop\n\n";
    os << "loop:\n";
    os << "  %t1 = call i32 @chronosynth_mmio_read32(i64 " << regs::TIMESTAMP << ")\n";
    os << "  %diff = sub i32 %t1, %t0\n";
    os << "  %done = icmp uge i32 %diff, %target\n";
    os << "  br i1 %done, label %exit, label %loop\n\n";
    os << "exit:\n";
    os << "  ret void\n";
    os << "}\n\n";
}

void emitOneOp(std::ostringstream& os, std::size_t idx,
               const control::Instruction& inst,
               const LLVMBackendConfig& cfg,
               DelayStrategy eff_delay,
               LLVMInstructionStats& stats)
{
    const uint64_t cycles = nsToCycles(inst.duration_ns, cfg.clock_period_ns);

    stats.start_time_ns = inst.start_time_ns;
    stats.duration_ns   = inst.duration_ns;
    stats.nop_count     = cycles;
    stats.opcode_name   = control::opcodeToString(inst.opcode);

    if (!cfg.emit_handshake && eff_delay == DelayStrategy::NopChain
        && cycles > cfg.max_nops_per_instruction) {
        throw std::runtime_error(
            "LLVMBackend: instruction " + std::to_string(idx) +
            " needs " + std::to_string(cycles) +
            " NOPs, exceeds cap " +
            std::to_string(cfg.max_nops_per_instruction));
    }
    if ((idx >> 24) != 0) {
        throw std::runtime_error(
            "LLVMBackend: instruction index " + std::to_string(idx) +
            " overflows the 24-bit cmd-word field");
    }

    const uint32_t cmd = (static_cast<uint32_t>(idx) << 8)
                       | opcodeCode(inst.opcode);

    os << "define i32 @chronosynth_op_" << idx << "() {\n";
    os << "entry:\n";
    os << "  ; " << control::opcodeToString(inst.opcode)
       << "  t=" << inst.start_time_ns << "ns"
       << "  dur=" << inst.duration_ns << "ns"
       << "  = " << cycles << " cycle(s)\n";
    os << "  call void @chronosynth_mmio_write32(i64 "
       << regs::OPCODE << ", i32 " << cmd << ")\n";
    os << "  call void @chronosynth_mmio_write32(i64 "
       << regs::CTRL << ", i32 1)\n";

    if (cfg.emit_handshake) {
        os << "  %r = call i32 @chronosynth_wait_done()\n";
        os << "  ret i32 %r\n";
    } else {
        if (eff_delay == DelayStrategy::TimerPoll) {
            os << "  call void @chronosynth_delay_cycles(i32 "
               << cycles << ")\n";
        } else {
            emitNops(os, cycles);
        }
        os << "  ret i32 0\n";
    }
    os << "}\n\n";
}

void emitDispatcher(std::ostringstream& os, std::size_t n) {
    os << "define i32 @chronosynth_run() {\n";
    os << "entry:\n";
    if (n == 0) {
        os << "  ret i32 0\n";
    } else {
        for (std::size_t i = 0; i < n; ++i) {
            os << "  %r" << i << " = call i32 @chronosynth_op_"
               << i << "()\n";
        }
        if (n == 1) {
            os << "  ret i32 %r0\n";
        } else {
            os << "  %acc_0_1 = or i32 %r0, %r1\n";
            for (std::size_t i = 2; i < n; ++i) {
                os << "  %acc_0_" << i << " = or i32 %acc_0_"
                   << (i - 1) << ", %r" << i << "\n";
            }
            os << "  ret i32 %acc_0_" << (n - 1) << "\n";
        }
    }
    os << "}\n\n";
}

void emitEntry(std::ostringstream& os, const std::string& triple) {
    if (isHostedTriple(triple)) {
        os << "define i32 @main(i32 %argc, ptr %argv) {\n";
        os << "entry:\n";
        os << "  %r = call i32 @chronosynth_run()\n";
        os << "  ret i32 %r\n";
        os << "}\n";
    } else {
        os << "define void @_start() {\n";
        os << "entry:\n";
        os << "  %r = call i32 @chronosynth_run()\n";
        os << "  br label %halt\n\n";
        os << "halt:\n";
        os << "  br label %halt\n";
        os << "}\n";
    }
}

} // namespace

LLVMEmitResult emitLLVMIR(
    const std::vector<control::Instruction>& instructions,
    const LLVMBackendConfig& cfg)
{
    LLVMEmitResult r;
    r.target_triple = targetTriple(cfg.target);

    if (cfg.clock_period_ns == 0) {
        r.diagnostic = "LLVMBackend: clock_period_ns must be > 0";
        return r;
    }
    if (cfg.module_name.empty()) {
        r.diagnostic = "LLVMBackend: module_name must not be empty";
        return r;
    }

    DelayStrategy eff_delay = cfg.delay_strategy;
    if (eff_delay == DelayStrategy::Auto)
        eff_delay = defaultDelayFor(cfg.target);

    try {
        std::ostringstream os;
        os << "; ModuleID = '" << cfg.module_name << "'\n";
        os << "source_filename = \"" << cfg.module_name << "\"\n";
        os << "target triple = \"" << r.target_triple << "\"\n\n";

        emitHal(os, cfg);

        r.stats.reserve(instructions.size());
        for (std::size_t i = 0; i < instructions.size(); ++i) {
            LLVMInstructionStats st;
            emitOneOp(os, i, instructions[i], cfg, eff_delay, st);
            r.total_cycles += st.nop_count;
            r.stats.push_back(std::move(st));
        }

        emitDispatcher(os, instructions.size());

        if (cfg.emit_entry)
            emitEntry(os, r.target_triple);

        r.llvm_ir = os.str();
        r.ok      = true;
    } catch (const std::exception& e) {
        r.diagnostic = e.what();
        r.ok = false;
    }
    return r;
}

nlohmann::json toJson(const LLVMEmitResult& r) {
    nlohmann::json j;
    j["ok"]            = r.ok;
    j["target_triple"] = r.target_triple;
    j["diagnostic"]    = r.diagnostic;
    j["total_cycles"]  = r.total_cycles;
    j["instructions"]  = nlohmann::json::array();
    for (const auto& s : r.stats) {
        j["instructions"].push_back({
            {"start_time_ns", s.start_time_ns},
            {"duration_ns",   s.duration_ns},
            {"nop_count",     s.nop_count},
            {"opcode",        s.opcode_name}
        });
    }
    return j;
}

} // namespace chronosynth::backend::llvm
