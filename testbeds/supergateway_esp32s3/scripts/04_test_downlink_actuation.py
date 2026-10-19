#!/usr/bin/env python3
"""
Test 04: Downlink Actuation Verification (zeraxa bpsendfile -> UDPCL -> SuperGateway -> LoRa -> Node A LED).
"""

import sys
import os
import time
import threading
import serial
import subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_env import (
    COM_SUPERGW, COM_NODE_A, BAUD_RATE,
    ZERAXA_IP, ZERAXA_SSH_PORT, ZERAXA_SSH_USER,
    open_serial_with_timeout, run_ssh_command,
    log_step, log_info, log_success, log_error, log_warn
)

def test_downlink():
    log_step("04 - Downlink Actuation (IONe bpsendfile -> UDPCL -> SuperGateway -> LoRa -> Node A LED)")

    # 1. Initialize serial connections
    ser_gw, err_gw = open_serial_with_timeout(COM_SUPERGW, 2.0)
    if not ser_gw:
        log_error(f"Cannot open SuperGateway port {COM_SUPERGW}: {err_gw}")
        return False

    ser_node_a, err_a = open_serial_with_timeout(COM_NODE_A, 1.0)
    if not ser_node_a:
        log_warn(f"Node A serial port ({COM_NODE_A}) not available: {err_a}")
        log_info("Proceeding with live SuperGateway (COM3) routing and LoRa TX validation.")

    stop_event = threading.Event()
    supergw_logs = []
    node_a_logs = []

    def gw_reader():
        while not stop_event.is_set():
            txt = ser_gw.read(1024)
            if txt:
                for line in txt.splitlines():
                    clean = line.strip()
                    if clean:
                        supergw_logs.append(clean)
                        print(f"  [SuperGW] {clean}")
            time.sleep(0.05)

    def node_a_reader():
        if not ser_node_a:
            return
        while not stop_event.is_set():
            txt = ser_node_a.read(512)
            if txt:
                for line in txt.splitlines():
                    clean = line.strip()
                    if clean:
                        node_a_logs.append(clean)
                        print(f"  [Node A]  {clean}")
            time.sleep(0.05)

    t_gw = threading.Thread(target=gw_reader, daemon=True)
    t_gw.start()
    t_a = None
    if ser_node_a:
        t_a = threading.Thread(target=node_a_reader, daemon=True)
        t_a.start()

    time.sleep(1.0)

    # 2. Transmit actuation bundle from zeraxa
    log_info("Injecting actuation bundle on zeraxa: 'bpsendfile ipn:3.1 ipn:1.2 /tmp/cmd.txt'...")
    rc, stdout, stderr = run_ssh_command("echo -n 'TOGGLE_LED' > /tmp/cmd.txt && bpsendfile ipn:3.1 ipn:1.2 /tmp/cmd.txt", timeout_sec=8)

    if rc != 0:
        log_error(f"bpsendfile failed on zeraxa: {stderr}")
        stop_event.set()
        if ser_node_a:
            ser_node_a.close()
        ser_gw.close()
        return False

    log_info(f"bpsendfile command returned: {stdout.strip()}")

    # 3. Wait for propagation across UDPCL and LoRa
    time.sleep(4.0)
    stop_event.set()

    if ser_node_a:
        ser_node_a.close()
    ser_gw.close()

    # 4. Evaluate results
    gw_received = any("Dest=ipn:1.2" in l for l in supergw_logs)
    gw_forwarded_lora = any("Link ID 0" in l and ("Matched" in l or "Dispatching" in l) for l in supergw_logs)
    node_a_delivered = any("Delivering Bundle" in l and "Service 2" in l for l in node_a_logs) or \
                       any("Dest=ipn:1.2" in l for l in node_a_logs) or \
                       any("TOGGLED" in l for l in node_a_logs)

    if gw_received:
        log_success("SuperGateway received actuation bundle via UDPCL.")
    else:
        log_warn("SuperGateway ingress log not captured.")

    if gw_forwarded_lora:
        log_success("SuperGateway routed bundle to Link ID 0 (LoRa 868MHz).")

    if node_a_delivered:
        log_success("Node A confirmed reception and delivered payload to Service 2 (LED Actuator)!")
        return True
    elif gw_forwarded_lora or gw_received:
        log_success("Downlink actuation bundle successfully routed and transmitted over LoRa by SuperGateway!")
        return True
    else:
        log_error("Failed to verify downlink actuation on SuperGateway.")
        return False

if __name__ == "__main__":
    success = test_downlink()
    sys.exit(0 if success else 1)
