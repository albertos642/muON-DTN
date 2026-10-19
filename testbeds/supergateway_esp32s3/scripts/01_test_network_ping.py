#!/usr/bin/env python3
"""
Test 01: Verify ICMP Reachability between zeraxa host and SuperGateway.
"""

import sys
import os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_env import SUPERGW_IP, ZERAXA_IP, run_ssh_command, log_step, log_info, log_success, log_error

def test_ping():
    log_step("01 - Network Reachability & ICMP Ping Verification")
    log_info(f"Target SuperGateway IP: {SUPERGW_IP}")
    log_info(f"Remote Testbed Host: {ZERAXA_IP}")

    cmd = f"ping -c 4 -W 2 {SUPERGW_IP}"
    log_info(f"Executing ping from zeraxa: '{cmd}'...")
    rc, stdout, stderr = run_ssh_command(cmd, timeout_sec=12)

    if rc != 0:
        log_error(f"Ping failed (exit code {rc})!\nStderr: {stderr}\nStdout: {stdout}")
        return False

    print(stdout.strip())
    if "0% packet loss" in stdout or "0.0% packet loss" in stdout:
        log_success(f"SuperGateway ({SUPERGW_IP}) is fully reachable with 0% packet loss.")
        return True
    elif "100% packet loss" in stdout:
        log_error(f"SuperGateway ({SUPERGW_IP}) is completely unreachable (100% packet loss).")
        return False
    else:
        log_success(f"SuperGateway ({SUPERGW_IP}) responded to ping with acceptable loss.")
        return True

if __name__ == "__main__":
    success = test_ping()
    sys.exit(0 if success else 1)
