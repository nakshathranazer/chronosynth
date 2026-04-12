#include "chronosynth/phase0/chronolr_stabilizer.h"
#include <sstream>

namespace chronosynth::phase0 {

std::string getChronolRStabilizerFunction() {
    std::ostringstream code;
    code << "// ChronolR function for surface code stabilizer extraction (distance 5)\n";
    code << "// Generated from Chronosynth Task 5\n\n";
    code << "func stabilizer_extraction_round() -> () {\n";
    code << "  // Parallel preparation of X and Z ancillas (deadline 50 ns)\n";
    code << "  chrono.parallel {\n";
    code << "    %x_anc = chrono.prepare_x %ancilla[0:11];\n";
    code << "    %z_anc = chrono.prepare_z %ancilla[12:23];\n";
    code << "  } deadline = 50ns;\n\n";
    code << "  // X-stabilizer CNOT sweep (200 ns)\n";
    code << "  chrono.cx_sweep(%x_anc, %data_qubits, \"X\") deadline = 200ns;\n\n";
    code << "  // Z-stabilizer CNOT sweep (200 ns)\n";
    code << "  chrono.cx_sweep(%z_anc, %data_qubits, \"Z\") deadline = 200ns;\n\n";
    code << "  // Measure ancillas (50 ns)\n";
    code << "  %syndrome = chrono.measure(%ancilla) deadline = 50ns;\n\n";
    code << "  // Stream syndrome to decoder (10 ns)\n";
    code << "  chrono.send %syndrome to @decoder_fpga deadline = 10ns;\n\n";
    code << "  return;\n";
    code << "}\n";
    return code.str();
}

} // namespace chronosynth::phase0
