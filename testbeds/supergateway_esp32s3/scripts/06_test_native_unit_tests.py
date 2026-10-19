#!/usr/bin/env python3
"""
Test 06: Execute Full Native Desktop Unity Unit Test Suite.
"""

import sys
import os
import subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_env import (
    log_step, log_info, log_success, log_error
)

def test_native_suite():
    log_step("06 - Native Unit Test Suite (Static/Dynamic Routing, UDPCL, TCPCLv4, BPA, CLM)")

    cmd = ["pio", "test", "-e", "native"]
    cur = os.path.dirname(os.path.abspath(__file__))
    while cur and not os.path.exists(os.path.join(cur, "platformio.ini")):
        parent = os.path.dirname(cur)
        if parent == cur:
            break
        cur = parent
    project_dir = cur
    log_info(f"Running '{' '.join(cmd)}' in {project_dir}...")

    proc = subprocess.run(cmd, cwd=project_dir, capture_output=True, text=True)

    lines = proc.stdout.splitlines()
    summary_started = False
    summary_lines = []
    for l in lines:
        if "SUMMARY" in l or "succeeded in" in l or "test cases" in l:
            summary_started = True
        if summary_started:
            summary_lines.append(l)

    if summary_lines:
        print("\n" + "\n".join(summary_lines) + "\n")
    else:
        print(proc.stdout[-1500:])

    if proc.returncode == 0 and "72 succeeded" in proc.stdout:
        log_success("All 72 native unit tests passed with 100% success rate!")
        return True
    elif proc.returncode == 0:
        log_success("PlatformIO test suite finished successfully.")
        return True
    else:
        log_error(f"PlatformIO test suite failed with returncode {proc.returncode}")
        return False

if __name__ == "__main__":
    success = test_native_suite()
    sys.exit(0 if success else 1)
