#include "chronosynth/backend/llvm_jit.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

#ifdef CHRONOSYNTH_HAVE_LLVM_ORC
#include <llvm/ExecutionEngine/Orc/LLJIT.h>
#include <llvm/ExecutionEngine/Orc/ExecutionUtils.h>
#include <llvm/ExecutionEngine/Orc/ThreadSafeModule.h>
#include <llvm/ExecutionEngine/Orc/Core.h>
#include <llvm/ExecutionEngine/Orc/AbsoluteSymbols.h>
#include <llvm/ExecutionEngine/Orc/Shared/ExecutorSymbolDef.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/Verifier.h>
#include <llvm/AsmParser/Parser.h>
#include <llvm/Support/SourceMgr.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Support/Error.h>
#endif

namespace chronosynth::backend {

// ---------------------------------------------------------------------------
// Process-wide cycle counter (used by both backends).
// ---------------------------------------------------------------------------
static std::atomic<uint64_t> g_cycles{0};

extern "C" void __chronosynth_tick(uint64_t cost) {
    g_cycles.fetch_add(cost, std::memory_order_relaxed);
}
extern "C" uint64_t __chronosynth_get_cycles() {
    return g_cycles.load(std::memory_order_relaxed);
}
extern "C" void __chronosynth_reset_cycles() {
    g_cycles.store(0, std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------
// Textual IR helpesr (used by the subprocess backend).
// ---------------------------------------------------------------------------
namespace {

// Parse "define <ret> @<name>(<args>)<attrs>{"
struct DefineLine {
    std::string ret_type;
    std::string name;
    std::string args;
    std::string tail;
};

bool parse_define(const std::string& line, DefineLine& out) {
    if (line.rfind("define ", 0) != 0) return false;
    size_t i = 7;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    size_t rt0 = i;
    while (i < line.size() && line[i] != ' ') ++i;
    if (i == rt0) return false;
    out.ret_type = line.substr(rt0, i - rt0);
    while (i < line.size() && line[i] == ' ') ++i;
    if (i >= line.size() || line[i] != '@') return false;
    ++i;
    size_t n0 = i;
    while (i < line.size() && line[i] != '(') ++i;
    out.name = line.substr(n0, i - n0);
    if (i >= line.size() || line[i] != '(') return false;
    size_t a0 = ++i;
    int depth = 1;
    while (i < line.size() && depth > 0) {
        if (line[i] == '(') ++depth;
        else if (line[i] == ')') { --depth; if (depth == 0) break; }
        ++i;
    }
    if (depth != 0) return false;
    out.args = line.substr(a0, i - a0);
    out.tail = line.substr(i);   // includes ')' and whatever follows
    return true;
}

bool is_phi_line(const std::string& line) {
    auto eq = line.find('=');
    std::string rhs = (eq == std::string::npos) ? line : line.substr(eq + 1);
    while (!rhs.empty() && (rhs[0] == ' ' || rhs[0] == '\t')) rhs.erase(0, 1);
    return rhs.rfind("phi ", 0) == 0;
}

uint64_t inst_cost(const std::string& line, const TimingModel& tm) {
    std::string inst = line;
    auto eq = inst.find('=');
    if (eq != std::string::npos) inst = inst.substr(eq + 1);
    while (!inst.empty() && (inst[0] == ' ' || inst[0] == '\t')) inst.erase(0, 1);
    auto semi = inst.find(';');
    if (semi != std::string::npos) inst = inst.substr(0, semi);
    std::string op;
    for (char c : inst) {
        if (c == ' ' || c == '\t' || c == '\n') break;
        op += c;
    }
    if (op == "phi" || op == "ret" || op == "unreachable") return 0;
    if (op == "add" || op == "sub" || op == "xor" || op == "and" || op == "or"
        || op == "icmp" || op == "fcmp" || op == "shl" || op == "lshr"
        || op == "ashr" || op == "select" || op == "zext" || op == "sext"
        || op == "trunc" || op == "bitcast" || op == "getelementptr")
        return tm.alu_cycles;
    if (op == "mul" || op == "fmul") return tm.mul_cycles;
    if (op == "sdiv" || op == "udiv" || op == "srem" || op == "urem" || op == "fdiv")
        return tm.div_cycles;
    if (op == "load" || op == "store") return tm.mem_cycles;
    if (op == "br" || op == "switch") return tm.branch_cycles;
    if (op == "call" || op == "invoke") return tm.call_cycles;
    return tm.default_cycles;
}

// Transform raw IR text:
//   * rename the entry function to __chronosynth_user_main
//   * insert __chronosynth_tick(cost) at each basic-block entry
//     (immediately after any phi group so the IR stays valid)
//   * append the cycle counter, tick implementation, and a wrapper @main
//     that prints CHRONOSYNTH_CYCLES=<n> RESULT=<r> to stdout
std::string instrument_textual(const std::string& ir,
                               const std::string& entry,
                               const TimingModel& tm)
{
    std::vector<std::string> out;
    std::vector<std::string> block_buf;
    bool in_function = false;
    bool in_block    = false;
    DefineLine dl;
    bool renamed     = false;
    std::string entry_ret;
    std::string entry_args;

    auto flush_block = [&]() {
        if (block_buf.empty()) { in_block = false; return; }
        // insert tick call after phi group
        size_t phi_end = 0;
        for (size_t i = 0; i < block_buf.size(); ++i) {
            if (is_phi_line(block_buf[i])) phi_end = i + 1;
            else break;
        }
        uint64_t cost = 0;
        for (size_t i = phi_end; i < block_buf.size(); ++i)
            cost += inst_cost(block_buf[i], tm);
        for (size_t i = 0; i < phi_end; ++i) out.push_back(block_buf[i]);
        if (cost > 0)
            out.push_back("  call void @__chronosynth_tick(i64 " +
                          std::to_string(cost) + ")");
        for (size_t i = phi_end; i < block_buf.size(); ++i) out.push_back(block_buf[i]);
        block_buf.clear();
        in_block = false;
    };

    std::istringstream in(ir);
    std::string line;
    while (std::getline(in, line)) {
        // Strip trailing \r from CRLF files
        if (!line.empty() && line.back() == '\r') line.pop_back();

        // Entering a function definition?
        if (!in_function && line.rfind("define ", 0) == 0) {
            DefineLine d;
            if (parse_define(line, d)) {
                in_function = true;
                if (d.name == entry) {
                    // Rewrite the definition line.
                    std::string new_line = "define " + d.ret_type +
                        " @__chronosynth_user_main" + d.tail;
                    out.push_back(new_line);
                    entry_ret  = d.ret_type;
                    entry_args = d.args;
                    renamed    = true;
                } else {
                    out.push_back(line);
                }
                if (!line.empty() && line.back() == '{') {
                    in_block = true;
                }
                continue;
            }
        }

        if (in_function) {
            // Label starts a new block
            if (!line.empty() && line[0] != ' ' && line[0] != '\t'
                && line.back() == ':' && line.find(' ') == std::string::npos
                && line.find(';') == std::string::npos) {
                flush_block();
                out.push_back(line);
                in_block = true;
                continue;
            }
            // Function end?
            if (!line.empty() && line[0] == '}' && line.find_first_not_of('}') == std::string::npos) {
                flush_block();
                out.push_back(line);
                in_function = false;
                continue;
            }
            // Inside a block body?
            if (in_block) { block_buf.push_back(line); }
            else           { out.push_back(line);    }
            continue;
        }

        out.push_back(line);
    }
    flush_block();

    // Append the runtime support + wrapper main.
    std::ostringstream extra;
    extra << "\n; ==== Chronosynth JIT runtime ====\n";
    extra << "@__chronosynth_cycles = global i64 0\n";
    extra << "declare i32 @printf(i8*, ...)\n";
    extra << "define void @__chronosynth_tick(i64 %cost) {\n";
    extra << "  %c = load i64, i64* @__chronosynth_cycles\n";
    extra << "  %n = add i64 %c, %cost\n";
    extra << "  store i64 %n, i64* @__chronosynth_cycles\n";
    extra << "  ret void\n}\n";

    if (renamed) {
        bool is_void = (entry_ret == "void");
        std::string fmt_text = is_void
            ? "CHRONOSYNTH_CYCLES=%lld\\0A\\00"
            : "CHRONOSYNTH_CYCLES=%lld RESULT=%lld\\0A\\00";
        size_t fmt_len = (is_void ? 24 : 36) + 1;  // no-embedding-null bytes + NUL

        extra << "@__chronosynth_fmt = private constant [" << fmt_len
              << " x i8] c\"" << fmt_text << "\"\n\n";

        extra << "define i32 @main() {\n";
        if (is_void) {
            extra << "  call void @__chronosynth_user_main()\n";
            extra << "  %c = load i64, i64* @__chronosynth_cycles\n";
            extra << "  %f = getelementptr inbounds [" << fmt_len
                  << " x i8], [" << fmt_len
                  << " x i8]* @__chronosynth_fmt, i32 0, i32 0\n";
            extra << "  %i = call i32 (i8*, ...) @printf(i8* %f, i64 %c)\n";
            extra << "  ret i32 0\n}\n";
        } else {
            extra << "  %r = call " << entry_ret << " @__chronosynth_user_main("
                  << entry_args << ")\n";
            extra << "  %c = load i64, i64* @__chronosynth_cycles\n";
            if (entry_ret == "i32") {
                extra << "  %r64 = sext i32 %r to i64\n";
            } else {
                extra << "  %r64 = add i64 %r, 0\n";
            }
            extra << "  %f = getelementptr inbounds [" << fmt_len
                  << " x i8], [" << fmt_len
                  << " x i8]* @__chronosynth_fmt, i32 0, i32 0\n";
            extra << "  %i = call i32 (i8*, ...) @printf(i8* %f, i64 %c, i64 %r64)\n";
            extra << "  ret i32 0\n}\n";
        }
    }

    std::ostringstream oss;
    for (auto& l : out) oss << l << "\n";
    oss << extra.str();
    return oss.str();
}

std::string find_lli(const std::string& user_path) {
    if (!user_path.empty()) return user_path;
#ifdef CHRONOSYNTH_LLI_PATH
    {
        std::string hint = CHRONOSYNTH_LLI_PATH;
        if (std::filesystem::exists(hint)) return hint;
    }
#endif
    static const char* candidates[] = {
        "/home/msi/llvm-20/bin/lli", "/usr/bin/lli", "/usr/local/bin/lli",
        "lli", "lli-20", "lli-19", "lli-18", "lli-17", nullptr
    };
    for (int i = 0; candidates[i]; ++i) {
        std::string c = candidates[i];
        if (c.find('/') == std::string::npos) {
            // Search PATH
            std::string cmd = "command -v " + c + " 2>/dev/null";
            FILE* p = popen(cmd.c_str(), "r");
            if (p) {
                char buf[512]; buf[0] = 0;
                if (fgets(buf, sizeof(buf), p)) {
                    std::string s(buf);
                    while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
                        s.pop_back();
                    pclose(p);
                    if (!s.empty()) return s;
                } else pclose(p);
            }
        } else if (std::filesystem::exists(c)) {
            return c;
        }
    }
    return "";
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// Impl
// ---------------------------------------------------------------------------
class LLVMJIT::Impl {
public:
    JITOptions opts;
    std::string lli_path;

    Impl(JITOptions o) : opts(std::move(o)) {
        if (!opts.force_subprocess) {
#ifdef CHRONOSYNTH_HAVE_LLVM_ORC
            orc_avail = true;
#endif
        }
        if (!orc_avail || opts.force_subprocess) {
            lli_path = find_lli(opts.lli_path);
            subprocess_avail = !lli_path.empty();
        }
    }

    bool orc_avail = false;
    bool subprocess_avail = false;

    JITResult runIR(const std::string& ir,
                    const std::vector<uint64_t>& args,
                    const std::string& entry);
    JITResult runSubprocess(const std::string& ir,
                            const std::vector<uint64_t>& args,
                            const std::string& entry);
    JITResult runORC(const std::string& ir,
                     const std::vector<uint64_t>& args,
                     const std::string& entry);
};

JITResult LLVMJIT::Impl::runSubprocess(const std::string& ir,
                                        const std::vector<uint64_t>&,
                                        const std::string& entry)
{
    JITResult r; r.backend = "lli";
    if (!subprocess_avail) {
        r.error = "no 'lli' binary found; install LLVM tools or set options.lli_path";
        return r;
    }
    std::string transformed = opts.instrument_for_cycles
        ? instrument_textual(ir, entry, opts.timing)
        : ir;

    namespace fs = std::filesystem;
    fs::path tmp = fs::temp_directory_path() /
        ("chronosynth_jit_" + std::to_string(getpid()) + ".ll");
    { std::ofstream(tmp) << transformed; }

    std::string cmd = lli_path + " " + tmp.string() + " 2>&1";
    FILE* p = popen(cmd.c_str(), "r");
    std::string out;
    if (p) {
        char buf[512];
        while (fgets(buf, sizeof(buf), p)) out += buf;
        pclose(p);
    }
    fs::remove(tmp);

    // Parse "CHRONOSYNTH_CYCLES=<n> [RESULT=<r>]"
    uint64_t cyc = 0; int64_t res = 0; bool got = false;
    {
        auto pos = out.find("CHRONOSYNTH_CYCLES=");
        if (pos != std::string::npos) {
            unsigned long long c = 0;
            if (sscanf(out.c_str() + pos, "CHRONOSYNTH_CYCLES=%llu", &c) == 1) {
                cyc = c; got = true;
            }
            auto rpos = out.find("RESULT=", pos);
            if (rpos != std::string::npos) {
                long long rr = 0;
                if (sscanf(out.c_str() + rpos, "RESULT=%lld", &rr) == 1) res = rr;
            }
        }
    }

    // A nonzero lli exit is usually a parse failure.  We can't see lli's
    // own exit code via popen easily; fall back to whether the marker
    // string was present.
    if (!got && opts.instrument_for_cycles) {
        r.error = "lli produced no CHRONOSYNTH_CYCLES marker; IR may be invalid.\nOutput:\n" + out;
        r.stdout_text = out;
        return r;
    }
    r.success      = true;
    r.cycles       = cyc;
    r.return_value = res;
    r.stdout_text  = out;
    return r;
}

#ifdef CHRONOSYNTH_HAVE_LLVM_ORC
JITResult LLVMJIT::Impl::runORC(const std::string& ir,
                                 const std::vector<uint64_t>& args,
                                 const std::string& entry)
{
    using namespace llvm;
    using namespace llvm::orc;
    JITResult r; r.backend = "orc";

    static std::once_flag init_flag;
    std::call_once(init_flag, []() {
        InitializeNativeTarget();
        InitializeNativeTargetAsmPrinter();
        InitializeNativeTargetAsmParser();
    });

    // Parse IR
    auto ctx = std::make_unique<LLVMContext>();
    SMDiagnostic diag;
    auto mem = MemoryBuffer::getMemBuffer(ir, "chronosynth_jit");
    auto mod = parseAssembly(*mem, diag, *ctx);
    if (!mod) {
        std::string msg;
        raw_string_ostream ros(msg);
        diag.print("chronosynth", ros);
        r.error = "IR parse error: " + ros.str();
        return r;
    }

    // Declare __chronosynth_tick if not declared
    if (!mod->getFunction("__chronosynth_tick")) {
        auto& c = mod->getContext();
        auto i64 = Type::getInt64Ty(c);
        auto v   = Type::getVoidTy(c);
        Function::Create(FunctionType::get(v, {i64}, false),
                         Function::ExternalLinkage, "__chronosynth_tick", mod.get());
    }

    // Instrument each basic block
    if (opts.instrument_for_cycles) {
        auto* tick = mod->getFunction("__chronosynth_tick");
        for (auto& F : *mod) {
            if (F.isDeclaration()) continue;
            for (auto& BB : F) {
                uint64_t cost = 0;
                for (auto& I : BB) {
                    switch (I.getOpcode()) {
                        case Instruction::PHI:
                        case Instruction::Ret:
                        case Instruction::Unreachable: break;
                        case Instruction::Mul:
                        case Instruction::FMul:   cost += opts.timing.mul_cycles;    break;
                        case Instruction::SDiv: case Instruction::UDiv:
                        case Instruction::SRem: case Instruction::URem:
                        case Instruction::FDiv:   cost += opts.timing.div_cycles;    break;
                        case Instruction::Load:
                        case Instruction::Store:  cost += opts.timing.mem_cycles;    break;
                        case Instruction::Br:
                        case Instruction::Switch: cost += opts.timing.branch_cycles; break;
                        case Instruction::Call:
                        case Instruction::Invoke: cost += opts.timing.call_cycles;   break;
                        default:                  cost += opts.timing.alu_cycles;    break;
                    }
                }
                if (cost == 0) continue;
                IRBuilder<> B(&*BB.getFirstInsertionPt());
                B.CreateCall(tick,
                    {ConstantInt::get(Type::getInt64Ty(mod->getContext()), cost)});
            }
        }
    }

    // Build the JIT and register our runtime hooks
    auto JIT = LLJITBuilder().create();
    if (!JIT) {
        r.error = "LLJITBuilder::create() failed: " +
                  toString(JIT.takeError());
        return r;
    }
    auto& ES = (*JIT)->getExecutionSession();

    SymbolMap syms;
    auto mkdef = [](void* p) {
        return ExecutorSymbolDef(ExecutorAddr::fromPtr(p),
            JITSymbolFlags::Exported | JITSymbolFlags::Callable);
    };
    syms[ES.intern("__chronosynth_tick")] =
        mkdef(reinterpret_cast<void*>(&::chronosynth::backend::__chronosynth_tick));
    syms[ES.intern("__chronosynth_get_cycles")] =
        mkdef(reinterpret_cast<void*>(&::chronosynth::backend::__chronosynth_get_cycles));
    syms[ES.intern("__chronosynth_reset_cycles")] =
        mkdef(reinterpret_cast<void*>(&::chronosynth::backend::__chronosynth_reset_cycles));
    if (auto err = (*JIT)->getMainJITDylib().define(absoluteSymbols(std::move(syms)))) {
        r.error = "symbol registration failed: " + toString(std::move(err));
        return r;
    }

    // Resolve libc symbols (printf, etc.)
    {
        auto& DL = (*JIT)->getDataLayout();
        auto G = DynamicLibrarySearchGenerator::GetForCurrentProcess(DL.getGlobalPrefix());
        if (!G) { r.error = "DynamicLibrarySearchGenerator failed"; return r; }
        (*JIT)->getMainJITDylib().addGenerator(std::move(*G));
    }

    // Hand the instrumented module to the JIT
    if (auto err = (*JIT)->addIRModule(
            ThreadSafeModule(std::move(mod), std::move(ctx)))) {
        r.error = "addIRModule failed: " + toString(std::move(err));
        return r;
    }

    // Look up the entry symbol
    auto sym = (*JIT)->lookup(entry);
    if (!sym) {
        r.error = "lookup('" + entry + "') failed: " + toString(sym.takeError());
        return r;
    }
    auto addr = sym.get();

    // Reset & run
    ::chronosynth::backend::__chronosynth_reset_cycles();
    auto t0 = std::chrono::steady_clock::now();

    // We don't know the exact signature without inspecting the module,
    // but for the vast majority of entries it is either i32() or i64().
    // Try a few sane casts.
    if (args.empty()) {
        // Peek at the function via the JIT is not exposed; do a safe
        // "as if int64_t()" call.  For i32() returns this works on x86-64
        // (upper bits garbage, we mask).
        using fn0 = int64_t (*)();
        auto f = addr.toPtr<fn0>();
        int64_t raw = f();
        // Detect i32 vs i64 by observing upper bits if the value is small.
        r.return_value = (int32_t)raw;   // truncate — fine for both i32 and small i64
        if (raw > 0x7fffffffLL || raw < -0x80000000LL) {
            r.return_value = raw;        // looks like a real i64
        }
    } else if (args.size() == 1) {
        using fn1 = int64_t (*)(int64_t);
        r.return_value = addr.toPtr<fn1>()((int64_t)args[0]);
    } else {
        using fn2 = int64_t (*)(int64_t, int64_t);
        r.return_value = addr.toPtr<fn2>()((int64_t)args[0], (int64_t)args[1]);
    }

    auto t1 = std::chrono::steady_clock::now();
    r.wall_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();
    r.cycles  = ::chronosynth::backend::__chronosynth_get_cycles();
    r.success = true;
    return r;
}
#endif // CHRONOSYNTH_HAVE_LLVM_ORC

JITResult LLVMJIT::Impl::runIR(const std::string& ir,
                                const std::vector<uint64_t>& args,
                                const std::string& entry)
{
    if (orc_avail) {
#ifdef CHRONOSYNTH_HAVE_LLVM_ORC
        return runORC(ir, args, entry);
#endif
    }
    return runSubprocess(ir, args, entry);
}

// ---------------------------------------------------------------------------
// Public wrapper
// ---------------------------------------------------------------------------
LLVMJIT::LLVMJIT(JITOptions opts) : impl_(new Impl(std::move(opts))) {}
LLVMJIT::~LLVMJIT() = default;

JITResult LLVMJIT::runIR(const std::string& ir,
                          const std::vector<uint64_t>& args,
                          const std::string& entry) {
    return impl_->runIR(ir, args, entry);
}

JITResult LLVMJIT::runFile(const std::string& path,
                            const std::vector<uint64_t>& args,
                            const std::string& entry) {
    std::ifstream f(path);
    if (!f) {
        JITResult r; r.error = "cannot open " + path; return r;
    }
    std::stringstream ss; ss << f.rdbuf();
    return runIR(ss.str(), args, entry);
}

void     LLVMJIT::resetCycles() { ::chronosynth::backend::__chronosynth_reset_cycles(); }
uint64_t LLVMJIT::cycles() const { return ::chronosynth::backend::__chronosynth_get_cycles(); }

bool LLVMJIT::usingORC()        const { return impl_->orc_avail; }
bool LLVMJIT::usingSubprocess() const { return impl_->subprocess_avail; }
const JITOptions& LLVMJIT::options() const { return impl_->opts; }

} // namespace chronosynth::backend
