// Small CLI: run the FPGA toolchain once and print the report as JSON.
//
// Usage:
//   fpga_toolchain_cli <source_sv> <top_module>
//                      [--min-freq MHZ] [--max-luts N] [--work-dir DIR]
//
// Exit status:
//   0  toolchain ok (all required steps succeeded, thresholds met)
//   1  toolchain ok == false (a tool that ran failed, or a threshold
//      was missed)
//   2  bad invocation

#include "chronosynth/toolchain/fpga_toolchain.h"

#include <cstdint>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: " << argv[0]
                  << " <source_sv> <top_module>"
                     " [--min-freq[-mhz] MHZ] [--max-lut[s] N]"
                     " [--work-dir DIR]\n";
        return 2;
    }

    chronosynth::toolchain::ToolchainConfig cfg;
    cfg.source_sv_path = argv[1];
    cfg.top_module     = argv[2];

    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        if ((a == "--min-freq" || a == "--min-freq-mhz") && i + 1 < argc) {
            try { cfg.min_freq_mhz = std::stod(argv[++i]); }
            catch (...) { std::cerr << "bad " << a << "\n"; return 2; }
        } else if ((a == "--max-luts" || a == "--max-lut") && i + 1 < argc) {
            try { cfg.max_lut_count =
                      static_cast<uint32_t>(std::stoul(argv[++i])); }
            catch (...) { std::cerr << "bad " << a << "\n"; return 2; }
        } else if (a == "--work-dir" && i + 1 < argc) {
            cfg.work_dir = argv[++i];
        } else {
            std::cerr << "unknown argument: " << a << "\n";
            return 2;
        }
    }

    chronosynth::toolchain::FPGAToolchain tc(cfg);
    const auto rep = tc.run();
    std::cout << tc.toJson(rep).dump(2) << std::endl;
    return rep.ok ? 0 : 1;
}
