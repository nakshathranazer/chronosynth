#include "chronosynth/backend/llvm_jit.h"
#include <nlohmann/json.hpp>

#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace chronosynth::backend;

static void usage() {
    std::cout <<
"chronosynth_jit_cli — Task 42 instant-simulation driver\n"
"\n"
"  chronosynth_jit_cli <input.ll> [options]\n"
"\n"
"Options:\n"
"  --entry=<name>         entry function (default: main)\n"
"  --args=<n1,n2>         up to 2 i64 arguments\n"
"  --no-instrument        skip cycle counting\n"
"  --force-subprocess     force 'lli' subprocess (skip ORC)\n"
"  --lli=<path>           path to 'lli' binary\n"
"  --json                 emit JSON result\n"
"  --list-backends        show which backends are available\n"
"  -h, --help             this message\n";
}

int main(int argc, char** argv) {
    if (argc < 2) { usage(); return 1; }
    std::string input;
    std::string entry = "main";
    std::string lli_path;
    std::vector<uint64_t> args;
    bool no_instrument = false;
    bool force_sub    = false;
    bool json         = false;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "-h" || a == "--help") { usage(); return 0; }
        else if (a == "--list-backends") {
            LLVMJIT jit;
            std::cout << "ORC JIT:        " << (jit.usingORC()        ? "available" : "unavailable") << "\n";
            std::cout << "lli subprocess: " << (jit.usingSubprocess() ? "available" : "unavailable") << "\n";
            return 0;
        }
        else if (a == "--json")             json = true;
        else if (a == "--no-instrument")    no_instrument = true;
        else if (a == "--force-subprocess") force_sub = true;
        else if (a.rfind("--entry=", 0) == 0) entry = a.substr(8);
        else if (a.rfind("--lli=", 0) == 0)   lli_path = a.substr(6);
        else if (a.rfind("--args=", 0) == 0) {
            std::string s = a.substr(7);
            std::stringstream ss(s);
            std::string tok;
            while (std::getline(ss, tok, ',')) {
                if (!tok.empty()) args.push_back(std::stoull(tok));
            }
        }
        else if (!a.empty() && a[0] != '-') { input = a; }
        else { std::cerr << "unknown flag: " << a << "\n"; usage(); return 1; }
    }
    if (input.empty()) { std::cerr << "no input file\n"; usage(); return 1; }

    JITOptions opts;
    opts.force_subprocess      = force_sub;
    opts.lli_path              = lli_path;
    opts.instrument_for_cycles = !no_instrument;

    LLVMJIT jit(opts);
    auto r = jit.runFile(input, args, entry);

    if (json) {
        nlohmann::json j;
        j["success"]      = r.success;
        j["backend"]      = r.backend;
        j["return_value"] = r.return_value;
        j["cycles"]       = r.cycles;
        j["wall_ns"]      = r.wall_ns;
        if (!r.error.empty()) j["error"] = r.error;
        std::cout << j.dump(2) << "\n";
    } else {
        std::cout << "Backend:      " << r.backend << "\n";
        std::cout << "Success:      " << (r.success ? "yes" : "no") << "\n";
        if (!r.error.empty()) std::cout << "Error:        " << r.error << "\n";
        std::cout << "Return value: " << r.return_value << "\n";
        std::cout << "Cycles:       " << r.cycles << "\n";
        std::cout << "Wall time:    " << r.wall_ns / 1000 << " us\n";
    }
    return r.success ? 0 : 1;
}
