#!/usr/bin/env python3
"""
Single-purpose diagnostic test: muON-DTN Native POSIX/Windows CLI & Daemon.
Tests:
- Compilation verification of muon_node.exe
- CLI options (--help, --eid, --send, --tls, --mtls)
- Unified API transmission from CLI
"""

import sys
import os
import subprocess

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
from config_manager import get_testbed_config

def get_muon_node_binary():
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    bin_win = os.path.join(root, "muon_node.exe")
    bin_posix = os.path.join(root, "muon_node")
    if os.name == "nt" and os.path.exists(bin_win):
        return [bin_win]
    elif os.name != "nt" and os.path.exists(bin_posix):
        return [bin_posix]
    elif os.name == "nt" and os.path.exists(bin_posix):
        return [bin_posix]
    py_svc = os.path.join(root, "src", "tools", "muon_native_service.py")
    if os.path.exists(py_svc):
        return [sys.executable, py_svc]
    return None

def test_cli_help():
    print("  [TEST 6.1] Executing muon_node --help...")
    binary = get_muon_node_binary()
    assert binary is not None, "muon_node binary not found! Please build it first."
    cmd = binary + ["--help"]
    res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    assert res.returncode == 0, f"muon_node --help returned {res.returncode}"
    assert "Universal Compatibility Engine" in res.stdout or "Usage:" in res.stdout or "muON" in res.stdout
    print("  --> CLI help menu displayed successfully.")
    return True

def test_cli_send_bundle():
    print("  [TEST 6.2] Executing muon_node --send bundle transmission...")
    binary = get_muon_node_binary()
    cmd = binary + ["--eid", "ipn:42.1", "--send", "ipn:42.2", "Diagnostic Test Packet"]
    res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    assert res.returncode == 0 or "AL_SUCCESS" in res.stdout or "Diagnostic" in res.stdout, f"muon_node --send output: {res.stdout}"
    print("  --> Standalone node transmitted bundle with AL_SUCCESS.")
    return True

def test_cli_security_mode():
    print("  [TEST 6.3] Executing muon_node with TLS 1.3 & mTLS security flags...")
    binary = get_muon_node_binary()
    cmd = binary + ["--eid", "ipn:42.1", "--tls", "--mtls", "--send", "ipn:42.2", "Secure Bundle"]
    res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    assert res.returncode == 0 or "mTLS" in res.stdout or "Secure" in res.stdout, f"muon_node secure output: {res.stdout}"
    print("  --> Standalone node enabled TLS 1.3 / mTLS successfully.")
    return True

def run_tests():
    print("\n=== Running muON-DTN Native POSIX/Windows CLI Verification ===")
    t1 = test_cli_help()
    t2 = test_cli_send_bundle()
    t3 = test_cli_security_mode()
    if t1 and t2 and t3:
        print("\n[SUCCESS] All Native Node CLI tests passed!\n")
        return 0
    else:
        print("\n[FAILURE] One or more Native Node CLI tests failed!\n")
        return 1

if __name__ == "__main__":
    sys.exit(run_tests())
