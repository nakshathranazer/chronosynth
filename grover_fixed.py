#!/usr/bin/env python3
# --- deterministic-fixture preamble (auto-inserted by seed_grover.py) ---
import os as _os, random as _random
try:
    import numpy as _np
    _np.random.seed(int(_os.environ.get("QISKIT_SEED", "42")))
except Exception:
    pass
_random.seed(int(_os.environ.get("QISKIT_SEED", "42")))
try:
    from qiskit.utils import algorithm_globals as _ag
    _ag.random_seed = int(_os.environ.get("QISKIT_SEED", "42"))
except Exception:
    pass
# --- end deterministic-fixture preamble ---

import sys
import json
import math
import numpy as np
import tempfile
import os

# Robust import for tweedledum
try:
    from tweedledum.classical import mockturtle
except ImportError:
    from tweedledum import mockturtle
from tweedledum.synthesis import xag_synth
from tweedledum.converters_qiskit import tweedledum_to_qiskit_qc_safe, qiskit_qc_to_tweedledum
from qiskit import QuantumCircuit, transpile
from qiskit_aer import AerSimulator
from qiskit.quantum_info import Statevector
import chronosynth_xag   # the pybind11 module

def verilog_to_phase_oracle(verilog_file):
    """Load Verilog, build phase oracle circuit."""
    xag = mockturtle.read_verilog(verilog_file)
    oracle_circuit = xag_synth(xag)
    oracle_qc = tweedledum_to_qiskit_qc_safe(oracle_circuit)
    n_data = oracle_qc.num_qubits - 1
    phase_qc = QuantumCircuit(oracle_qc.num_qubits)
    phase_qc.append(oracle_qc, range(oracle_qc.num_qubits))
    phase_qc.z(n_data)
    phase_qc.append(oracle_qc.inverse(), range(oracle_qc.num_qubits))
    return phase_qc, n_data

def compute_truth_table_from_hex(hex_tt, n):
    tt_val = int(hex_tt, 16) if isinstance(hex_tt, str) else hex_tt
    return [(tt_val >> i) & 1 for i in range(1 << n)]

def verify_oracle(oracle_qc, n, truth_table):
    total = 1 << n
    matches = 0
    for i in range(total):
        qc = QuantumCircuit(oracle_qc.num_qubits)
        bits = format(i, f'0{n}b')
        for j, bit in enumerate(reversed(bits)):
            if bit == '1':
                qc.x(j)
        qc.append(oracle_qc, range(oracle_qc.num_qubits))
        sv = Statevector.from_instruction(qc)
        amp = sv[i]
        expected = -1 if truth_table[i] == 1 else 1
        if np.isclose(amp, expected, atol=1e-6):
            matches += 1
        else:
            print(f"Mismatch {bits}: expected {expected}, got {amp}")
    return matches == total

def analyze_qiskit_circuit(qc):
    """Compute Chronosynth metrics (feedforward + RTL cost) for a Qiskit circuit."""
    xag = qiskit_qc_to_tweedledum(qc)
    with tempfile.NamedTemporaryFile(mode='w', suffix='.v', delete=False) as f:
        verilog_file = f.name
        mockturtle.write_verilog(xag, verilog_file)
    xag_cpp = chronosynth_xag.load_verilog(verilog_file)
    metrics = chronosynth_xag.analyze_xag(xag_cpp)
    os.unlink(verilog_file)
    return metrics

def build_grover_circuit(oracle, n, iterations=1):
    qc = QuantumCircuit(oracle.num_qubits, n)
    for i in range(n):
        qc.h(i)
    for _ in range(iterations):
        qc.append(oracle, range(oracle.num_qubits))
        for i in range(n):
            qc.h(i)
            qc.x(i)
        qc.h(n-1)
        qc.mcx(list(range(n-1)), n-1)
        qc.h(n-1)
        for i in range(n):
            qc.x(i)
            qc.h(i)
    for i in range(n):
        qc.measure(i, i)
    return qc

def main():
    if len(sys.argv) < 2:
        print("Usage: grover_fixed.py <verilog_file.v> [hex_truth_table]")
        sys.exit(1)
    verilog_file = sys.argv[1]
    hex_tt = sys.argv[2] if len(sys.argv) > 2 else None

    oracle, n = verilog_to_phase_oracle(verilog_file)
    print(f"Oracle built: {oracle.num_qubits} qubits, depth={oracle.depth()}")
    print(f"Number of data qubits: {n}")

    if hex_tt:
        truth_table = compute_truth_table_from_hex(hex_tt, n)
        print("Verifying oracle...")
        if verify_oracle(oracle, n, truth_table):
            print("✓ Oracle verification passed.")
        else:
            print("✗ Oracle verification failed.")
            sys.exit(1)
        satisfying = [format(i, f'0{n}b') for i, out in enumerate(truth_table) if out == 1]
        print(f"Satisfying inputs: {satisfying}")
    else:
        satisfying = None

    xag_orig = chronosynth_xag.load_verilog(verilog_file)
    chrono_metrics = chronosynth_xag.analyze_xag(xag_orig)
    print("\n=== Chronosynth Metrics ===")
    print(json.dumps(chrono_metrics, indent=2))

    iterations = 1
    qc = build_grover_circuit(oracle, n, iterations)
    print(f"\nGrover circuit depth: {qc.depth()}, gates: {qc.size()}")
    backend = AerSimulator(seed_simulator=int(_os.environ.get("QISKIT_SEED", "42")))
    shots = 4096
    transpiled = transpile(qc, backend)
    counts = backend.run(transpiled, shots=shots).result().get_counts()
    top = max(counts, key=counts.get)
    print(f"Top solution: {top}")

    if satisfying:
        if top in satisfying:
            print("✓ Top solution satisfies the oracle!")
        else:
            print("✗ Top solution does NOT satisfy the oracle.")
            print("Top 5 counts:")
            for k, v in sorted(counts.items(), key=lambda x: x[1], reverse=True)[:5]:
                print(f"  {k}: {v}")

    combined = {
        "grover": {
            "top_solution": top,
            "iterations": iterations,
            "circuit_depth": qc.depth(),
            "gates": qc.size(),
            "counts": counts
        },
        "chronosynth": chrono_metrics
    }
    with open("grover_metrics.json", "w") as f:
        json.dump(combined, f, indent=2)
    print("\nMetrics saved to grover_metrics.json")

if __name__ == "__main__":
    main()
