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
import tempfile
import os
from qiskit import QuantumCircuit
from tweedledum.converters_qiskit import qiskit_qc_to_tweedledum
from tweedledum.classical import mockturtle
import chronosynth_xag

def analyze_qiskit_circuit(qc):
    """Compute feedforward and RTL cost for a Qiskit circuit."""
    # Convert Qiskit circuit to tweedledum XAG
    xag = qiskit_qc_to_tweedledum(qc)
    # Write to temporary Verilog file
    with tempfile.NamedTemporaryFile(mode='w', suffix='.v', delete=False) as f:
        verilog_file = f.name
        mockturtle.write_verilog(xag, verilog_file)
    # Load with Chronosynth bindings
    xag_cpp = chronosynth_xag.load_verilog(verilog_file)
    metrics = chronosynth_xag.analyze_xag(xag_cpp)
    # Clean up
    os.unlink(verilog_file)
    return metrics

def main():
    if len(sys.argv) != 2:
        print("Usage: analyze_qiskit_circuit.py <qasm_file>")
        sys.exit(1)
    qasm_file = sys.argv[1]
    qc = QuantumCircuit.from_qasm_file(qasm_file)
    metrics = analyze_qiskit_circuit(qc)
    print(json.dumps(metrics, indent=2))

if __name__ == "__main__":
    main()
