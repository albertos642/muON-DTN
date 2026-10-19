#!/usr/bin/env python3
"""
Interactive Container Runner: Universal Compatibility Test Suite.
Chains and coordinates all single-purpose test scripts for muON-DTN:
- 01_test_tcpcl_dialects.py
- 02_test_udpcl_dialects.py
- 03_test_security_tls_mtls.py
- 04_test_unified_api_dtnsuite.py
- 05_test_unibo_bp_uartcl.py
- 06_test_native_node_cli.py
- interop_matrix.py

Supports non-interactive automated execution (--all, --no-interactive)
as well as interactive selection with live configuration tuning.
"""

import sys
import os
import time
import subprocess
import argparse

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
from config_manager import get_testbed_config, prompt_for_config, save_testbed_config

class Ansi:
    HEADER = '\033[95m'
    BLUE = '\033[94m'
    CYAN = '\033[96m'
    GREEN = '\033[92m'
    YELLOW = '\033[93m'
    RED = '\033[91m'
    BOLD = '\033[1m'
    UNDERLINE = '\033[4m'
    ENDC = '\033[0m'

TEST_SCRIPTS = [
    {
        "id": "1",
        "title": "TCPCL Multi-Dialect Autonegotiation (v4, v3, mTCP/STCP)",
        "script": "01_test_tcpcl_dialects.py",
        "desc": "Validates RFC 9174 contact header, RFC 7242 SDNV, and mTCP length prefix."
    },
    {
        "id": "2",
        "title": "UDPCL Dual Dialect (RFC 7122 Raw vs Draft-04 Framed)",
        "script": "02_test_udpcl_dialects.py",
        "desc": "Validates raw CBOR datagrams, 0-byte keepalives, and framed UDP header parsing."
    },
    {
        "id": "3",
        "title": "Security Extensions (TLS 1.3, DTLS, mTLS Policy)",
        "script": "03_test_security_tls_mtls.py",
        "desc": "Validates cryptographic upgrade, DTN ALPN, duplex encryption, and mTLS peer rejection."
    },
    {
        "id": "4",
        "title": "Unified API & DTNsuite Compatibility (dtnchat, dtnperf)",
        "script": "04_test_unified_api_dtnsuite.py",
        "desc": "Validates Unibo Unified API abstraction, dtnchat 't' text frames, and dtnperf 24B binary headers."
    },
    {
        "id": "5",
        "title": "Unibo-BP UARTCL-COBS Convergence Layer Integration",
        "script": "05_test_unibo_bp_uartcl.py",
        "desc": "Validates COBS zero-elimination codec, CRC-16 CCITT, and framed serial envelopes."
    },
    {
        "id": "6",
        "title": "muON-DTN Native POSIX/Windows CLI & Router Daemon",
        "script": "06_test_native_node_cli.py",
        "desc": "Executes muon_node binary verifying CLI flags, bundle routing, and security options."
    },
    {
        "id": "7",
        "title": "Full Multi-Stack Interoperability Matrix (All Reference Stacks)",
        "script": "interop_matrix.py",
        "desc": "Simulates complete interop matrix: IONe, Unibo-BP, ud3tn, picod3tn, hardy, HDTN, DTNME."
    }
]

def run_single_script(script_name):
    script_path = os.path.join(os.path.dirname(os.path.abspath(__file__)), script_name)
    start_time = time.time()
    res = subprocess.run([sys.executable, script_path], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    duration = time.time() - start_time
    return res.returncode == 0, res.stdout, duration

def run_suite(selected_indices=None):
    if selected_indices is None:
        tests_to_run = TEST_SCRIPTS
    else:
        tests_to_run = [TEST_SCRIPTS[i] for i in selected_indices if 0 <= i < len(TEST_SCRIPTS)]

    print(f"\n{Ansi.HEADER}{Ansi.BOLD}{'='*70}{Ansi.ENDC}")
    print(f"{Ansi.HEADER}{Ansi.BOLD}   muON-DTN Universal Compatibility Test Runner{Ansi.ENDC}")
    print(f"{Ansi.HEADER}{Ansi.BOLD}{'='*70}{Ansi.ENDC}\n")

    results = []
    for test in tests_to_run:
        print(f"{Ansi.BOLD}{Ansi.CYAN}--> Executing: {test['title']} ({test['script']})...{Ansi.ENDC}")
        passed, output, duration = run_single_script(test["script"])
        
        # Indent output
        for line in output.strip().splitlines():
            print(f"    {line}")
        
        status_str = f"{Ansi.GREEN}[PASSED]{Ansi.ENDC}" if passed else f"{Ansi.RED}[FAILED]{Ansi.ENDC}"
        print(f"    Status: {status_str} ({duration:.2f}s)\n")
        results.append({
            "title": test["title"],
            "script": test["script"],
            "passed": passed,
            "duration": duration
        })

    # Display Pretty Table Summary
    print(f"\n{Ansi.BOLD}{'='*70}{Ansi.ENDC}")
    print(f"{Ansi.BOLD}  Universal Compatibility Test Suite - Execution Summary{Ansi.ENDC}")
    print(f"{Ansi.BOLD}{'='*70}{Ansi.ENDC}")
    print(f"{'Test Description':<52} | {'Status':<8} | {'Time':<6}")
    print(f"{'-'*52}-+-{'-'*8}-+-{'-'*6}")
    all_passed = True
    total_time = 0.0
    for r in results:
        status_col = f"{Ansi.GREEN}PASSED{Ansi.ENDC}" if r["passed"] else f"{Ansi.RED}FAILED{Ansi.ENDC}"
        if not r["passed"]:
            all_passed = False
        total_time += r["duration"]
        title_trunc = r["title"][:50]
        print(f"{title_trunc:<52} | {status_col:<17} | {r['duration']:>5.2f}s")
    print(f"{'-'*52}-+-{'-'*8}-+-{'-'*6}")
    summary_verdict = f"{Ansi.GREEN}ALL TESTS PASSED{Ansi.ENDC}" if all_passed else f"{Ansi.RED}ONE OR MORE TESTS FAILED{Ansi.ENDC}"
    print(f"Total Duration: {total_time:.2f}s | Final Result: {summary_verdict}\n")
    return all_passed

def interactive_menu():
    cfg = get_testbed_config()
    while True:
        print(f"\n{Ansi.BOLD}{Ansi.CYAN}===================================================================={Ansi.ENDC}")
        print(f"{Ansi.BOLD}{Ansi.CYAN}   muON-DTN Universal Compatibility Suite - Interactive Menu        {Ansi.ENDC}")
        print(f"{Ansi.BOLD}{Ansi.CYAN}===================================================================={Ansi.ENDC}")
        for t in TEST_SCRIPTS:
            print(f"  [{t['id']}] {t['title']}")
        print(f"  [A] Run ALL Tests (Complete Suite & Matrix)")
        print(f"  [C] Configure Environment & Target Hardware Settings")
        print(f"  [Q] Quit")
        print(f"{Ansi.CYAN}--------------------------------------------------------------------{Ansi.ENDC}")
        
        choice = input(f"{Ansi.BOLD}Select an option (A/1-7/C/Q): {Ansi.ENDC}").strip().upper()
        if choice == 'Q':
            print("Exiting.")
            break
        elif choice == 'A':
            run_suite()
        elif choice == 'C':
            cfg = prompt_for_config()
            save_testbed_config(cfg)
            print("Configuration updated.")
        elif choice in [t["id"] for t in TEST_SCRIPTS]:
            idx = int(choice) - 1
            run_suite([idx])
        else:
            print(f"{Ansi.RED}Invalid choice '{choice}', please try again.{Ansi.ENDC}")

def main():
    parser = argparse.ArgumentParser(description="Universal Compatibility Test Suite Runner for muON-DTN")
    parser.add_argument("--all", action="store_true", help="Run all tests non-interactively")
    parser.add_argument("--test", type=str, help="Run specific test by ID (1-7) or script name")
    parser.add_argument("--no-interactive", action="store_true", help="Run without interactive prompts")
    parser.add_argument("--config", type=str, help="Path to custom JSON testbed configuration")
    args = parser.parse_args()

    if args.all or args.no_interactive:
        success = run_suite()
        sys.exit(0 if success else 1)
    elif args.test:
        matching = []
        for i, t in enumerate(TEST_SCRIPTS):
            if t["id"] == args.test or t["script"] == args.test:
                matching.append(i)
        if matching:
            success = run_suite(matching)
            sys.exit(0 if success else 1)
        else:
            print(f"Test '{args.test}' not found.")
            sys.exit(1)
    else:
        interactive_menu()

if __name__ == "__main__":
    main()
