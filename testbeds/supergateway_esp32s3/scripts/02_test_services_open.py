#!/usr/bin/env python3
"""
Test 02: Verify Convergence Layer listening ports and IONe daemon health.
"""

import sys
import os
import socket
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_env import (
    SUPERGW_IP, SUPERGW_TCP_PORT, SUPERGW_UDP_PORT,
    ZERAXA_IP, run_ssh_command,
    log_step, log_info, log_success, log_error, log_warn
)

def test_services():
    log_step("02 - Convergence Layer Ports & Gateway Services Verification")

    # 1. Verify SuperGateway TCPCL listening port
    log_info(f"Checking SuperGateway TCPCLv4 listening port {SUPERGW_IP}:{SUPERGW_TCP_PORT}...")
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.settimeout(3.0)
    try:
        res = s.connect_ex((SUPERGW_IP, SUPERGW_TCP_PORT))
        if res == 0:
            log_success(f"SuperGateway TCPCL port {SUPERGW_TCP_PORT} is OPEN and accepting connections.")
        else:
            log_error(f"SuperGateway TCPCL port {SUPERGW_TCP_PORT} connection failed with errno {res}.")
            s.close()
            return False
    except Exception as e:
        log_error(f"Failed to connect to SuperGateway TCP port: {e}")
        s.close()
        return False
    finally:
        s.close()

    # 2. Check IONe Gateway processes on zeraxa
    log_info(f"Verifying active IONe daemons on {ZERAXA_IP}...")
    rc, stdout, stderr = run_ssh_command("ps aux | grep -E 'udpcli|udpclo|tcpcli|bpclock|ipnfw' | grep -v grep")
    if rc != 0 or not stdout.strip():
        log_error("No active IONe processes detected on zeraxa!")
        log_warn("You may need to start the IONe gateway via start_gateway.sh or tmux.")
        return False

    lines = stdout.strip().splitlines()
    daemons_found = set()
    for l in lines:
        for d in ['udpcli', 'udpclo', 'tcpcli', 'bpclock', 'ipnfw']:
            if d in l:
                daemons_found.add(d)

    log_info(f"Detected running IONe daemons: {', '.join(sorted(daemons_found))}")
    required_daemons = {'udpcli', 'udpclo', 'bpclock', 'ipnfw'}
    missing = required_daemons - daemons_found
    if missing:
        log_error(f"Missing required IONe daemons: {missing}")
        return False

    log_success("All required IONe convergence daemons are active.")
    return True

if __name__ == "__main__":
    success = test_services()
    sys.exit(0 if success else 1)
