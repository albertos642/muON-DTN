#!/usr/bin/env python3
"""
muON-DTN SuperGateway Master Test Suite Runner
Interactive and automated CLI tool to validate all SuperGateway capabilities.
"""

import sys
import os
import time
import argparse
import subprocess

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_env import (
    Colors, log_info, log_success, log_error, log_warn, log_step,
    SUPERGW_IP, ZERAXA_IP, COM_SUPERGW, COM_NODE_A
)

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))

TEST_REGISTRY = [
    ("01", "Verifica Connettività di Rete (ICMP Ping)", os.path.join(SCRIPT_DIR, "01_test_network_ping.py")),
    ("02", "Verifica Porte CLA & Demoni IONe", os.path.join(SCRIPT_DIR, "02_test_services_open.py")),
    ("03", "Test Telemetria Uplink (Nodo A -> SuperGW -> UDPCL -> bpsink)", os.path.join(SCRIPT_DIR, "03_test_uplink_telemetry.py")),
    ("04", "Test Attuazione Downlink (bpsendfile -> UDPCL -> LoRa -> LED)", os.path.join(SCRIPT_DIR, "04_test_downlink_actuation.py")),
    ("05", "Test Handshake TCPCLv4 RFC 9174 (Contact Header + SESS_INIT)", os.path.join(SCRIPT_DIR, "05_test_tcpcl_handshake.py")),
    ("06", "Esecuzione Suite Test Unitari Nativi (72 Unity Tests)", os.path.join(SCRIPT_DIR, "06_test_native_unit_tests.py")),
]

def run_single_script(script_path):
    proc = subprocess.run([sys.executable, script_path])
    return proc.returncode == 0

def print_banner():
    print(f"\n{Colors.BOLD}{Colors.CYAN}" + "="*75)
    print("      muON-DTN SuperGateway (ESP32-S3-LR1121) Testbed Test Runner")
    print("  LoRa (LR1121) <===> UDPCL (RFC 7122) & TCPCLv4 (RFC 9174) Convergence")
    print("="*75 + f"{Colors.ENDC}")
    print(f"Topology:")
    print(f"  - Node A:       Feather M0 LoRa (SX1276) @ {COM_NODE_A}")
    print(f"  - SuperGateway: ESP32-S3-LR1121 (Dual-Core SMP) @ {COM_SUPERGW} (IP: {SUPERGW_IP})")
    print(f"  - Remote Sink:  Linux PC IONe (Host: {ZERAXA_IP})\n")

def run_all_tests():
    print_banner()
    log_info("Starting Full Automated Test Execution Pipeline...\n")
    results = []
    start_time = time.time()

    for num, name, script_path in TEST_REGISTRY:
        print(f"\n{Colors.BOLD}{Colors.CYAN}>>> [RUNNING TEST {num}]: {name}{Colors.ENDC}\n")
        t0 = time.time()
        try:
            passed = run_single_script(script_path)
        except Exception as e:
            log_error(f"Unhandled exception during test {num}: {e}")
            passed = False
        duration = time.time() - t0
        results.append((num, name, passed, duration))
        time.sleep(1.0)

    total_duration = time.time() - start_time

    # Print summary table
    print(f"\n{Colors.BOLD}{Colors.CYAN}" + "="*75)
    print("                   SUPERGATEWAY TEST EXECUTION SUMMARY")
    print("="*75 + f"{Colors.ENDC}")
    all_passed = True
    for num, name, passed, duration in results:
        status_str = f"{Colors.GREEN}[ PASSED ]{Colors.ENDC}" if passed else f"{Colors.RED}[ FAILED ]{Colors.ENDC}"
        print(f"  Test {num} - {name:<50} {status_str} ({duration:.2f}s)")
        if not passed:
            all_passed = False

    print("="*75)
    if all_passed:
        print(f"{Colors.BOLD}{Colors.GREEN}OVERALL STATUS: ALL {len(results)} TESTS PASSED ({total_duration:.2f}s total){Colors.ENDC}\n")
        return 0
    else:
        print(f"{Colors.BOLD}{Colors.RED}OVERALL STATUS: SOME TESTS FAILED ({total_duration:.2f}s total){Colors.ENDC}\n")
        return 1

def run_live_serial():
    log_step("Live Serial Monitor (COM3 SuperGateway & COM4 Node A)")
    log_info("Press Ctrl+C to stop monitoring and return to menu.")
    from test_env import NonResetSerial
    import serial, threading

    try:
        ser_gw = NonResetSerial(COM_SUPERGW).open()
        ser_a = serial.Serial(COM_NODE_A, 115200, timeout=1)
    except Exception as e:
        log_error(f"Failed to open serial ports: {e}")
        return

    stop_evt = threading.Event()
    def read_gw():
        while not stop_evt.is_set():
            txt = ser_gw.read(512)
            if txt:
                for l in txt.splitlines():
                    if l.strip():
                        print(f"{Colors.BLUE}[SuperGW]{Colors.ENDC} {l.strip()}")
            time.sleep(0.02)

    def read_a():
        while not stop_evt.is_set():
            l = ser_a.readline()
            if l:
                txt = l.decode('utf-8', errors='replace').strip()
                if txt:
                    print(f"{Colors.YELLOW}[Node A]{Colors.ENDC}  {txt}")

    t1 = threading.Thread(target=read_gw, daemon=True)
    t2 = threading.Thread(target=read_a, daemon=True)
    t1.start()
    t2.start()

    try:
        while True:
            time.sleep(0.5)
    except KeyboardInterrupt:
        pass
    finally:
        stop_evt.set()
        ser_a.close()
        ser_gw.close()
        log_info("Live serial monitor stopped.")

def interactive_menu():
    while True:
        print_banner()
        print(f"{Colors.BOLD}Seleziona un'opzione di verifica:{Colors.ENDC}")
        for num, name, _ in TEST_REGISTRY:
            print(f"  [{num}] {name}")
        print("  [A]  Esegui TUTTI i test automaticamente (Full Pipeline)")
        print("  [L]  Monitoraggio seriale in tempo reale (COM3 & COM4)")
        print("  [Q]  Esci")

        choice = input(f"\n{Colors.BOLD}Scelta [1-6, A, L, Q]: {Colors.ENDC}").strip().upper()

        if choice == 'Q':
            print("\nUscita dal test runner. Arrivederci!")
            break
        elif choice == 'A':
            run_all_tests()
            input(f"\n{Colors.YELLOW}Premi Invio per tornare al menu...{Colors.ENDC}")
        elif choice == 'L':
            run_live_serial()
            input(f"\n{Colors.YELLOW}Premi Invio per tornare al menu...{Colors.ENDC}")
        else:
            matched = False
            for num, name, script_path in TEST_REGISTRY:
                if choice == num or choice == num.lstrip('0'):
                    matched = True
                    t0 = time.time()
                    passed = run_single_script(script_path)
                    duration = time.time() - t0
                    res = f"{Colors.GREEN}SUPERATO{Colors.ENDC}" if passed else f"{Colors.RED}FALLITO{Colors.ENDC}"
                    print(f"\nEsito Test {num}: {res} in {duration:.2f}s")
                    input(f"\n{Colors.YELLOW}Premi Invio per tornare al menu...{Colors.ENDC}")
                    break
            if not matched:
                print(f"{Colors.RED}Scelta non valida!{Colors.ENDC}")
                time.sleep(1)

def main():
    parser = argparse.ArgumentParser(description="muON-DTN SuperGateway Test Runner")
    parser.add_argument("--all", action="store_true", help="Run all tests non-interactively and exit")
    parser.add_argument("--test", type=str, help="Run specific test by number (e.g. 01, 03)")
    args = parser.parse_args()

    if args.all:
        sys.exit(run_all_tests())
    elif args.test:
        test_key = args.test.zfill(2)
        for num, name, script_path in TEST_REGISTRY:
            if num == test_key:
                passed = run_single_script(script_path)
                sys.exit(0 if passed else 1)
        log_error(f"Test '{args.test}' not found.")
        sys.exit(2)
    else:
        interactive_menu()

if __name__ == "__main__":
    main()
