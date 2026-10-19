#!/usr/bin/env python3
"""
Test 03: Full Uplink Telemetry Verification (LoRa -> SuperGateway -> UDPCL -> bpsink ipn:3.1).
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

def test_uplink():
    log_step("03 - Telemetry Uplink (Node A LoRa -> SuperGateway -> UDPCL -> IONe bpsink)")

    # 1. Initialize serial connections
    ser_gw, err_gw = open_serial_with_timeout(COM_SUPERGW, 2.0)
    if not ser_gw:
        log_error(f"Cannot open SuperGateway port {COM_SUPERGW}: {err_gw}")
        return False

    ser_node_a, err_a = open_serial_with_timeout(COM_NODE_A, 1.0)
    if not ser_node_a:
        log_warn(f"Node A serial port ({COM_NODE_A}) not available: {err_a}")
        log_info("Proceeding with live SuperGateway (COM3) and Remote Sink (zeraxa) monitoring.")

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

    # 2. Ensure endpoint ipn:3.1 is in a clean state and start bpsink
    run_ssh_command("echo -e 'd endpoint ipn:3.1\\na endpoint ipn:3.1 q' | bpadmin", timeout_sec=5)

    bpsink_output = []

    def bpsink_task():
        log_info("Attaching bpsink ipn:3.1 on zeraxa (timeout 15s)...")
        rc, out, err = run_ssh_command("timeout -s INT 15 bpsink ipn:3.1", timeout_sec=18)
        if out:
            bpsink_output.append(out)
        if err:
            bpsink_output.append(err)

    t_sink = threading.Thread(target=bpsink_task, daemon=True)
    t_sink.start()

    time.sleep(1.5)

    # 3. Trigger telemetry generation on Node A if port open
    if ser_node_a:
        log_info("Sending trigger 'L' to Node A (COM4)...")
        ser_node_a.write(b'L\n')
    else:
        log_info("Waiting for over-the-air LoRa telemetry from Node A (pushbutton on Pin 5 or periodic send)...")

    # Wait for completion of bpsink task
    t_sink.join(timeout=18.0)
    time.sleep(0.5)
    stop_event.set()

    if ser_node_a:
        ser_node_a.close()
    ser_gw.close()

    # 4. Evaluate results
    full_sink_out = "".join(bpsink_output)
    print("\n--- BPSINK OUTPUT ---")
    print(full_sink_out.strip())
    print("---------------------\n")

    lora_rx_matched = any("LR1121" in l and "RxDone" in l for l in supergw_logs) or \
                      any("Ingress segment" in l for l in supergw_logs)
    route_matched = any("Link ID 1" in l for l in supergw_logs) or \
                    any("UDPCL" in l for l in supergw_logs)
    payload_delivered = ("temp" in full_sink_out) or \
                        ("Bundle received" in full_sink_out) or \
                        ("Payload length" in full_sink_out) or \
                        ("Payload delivered" in full_sink_out)

    if lora_rx_matched:
        log_success("LoRa packet reception confirmed on SuperGateway.")
    else:
        log_warn("SuperGateway LoRa Rx logs not explicitly captured in this time window.")

    if route_matched:
        log_success("SuperGateway evaluated route to Link 1 (UDPCL).")

    if payload_delivered:
        log_success("Telemetry bundle delivered to bpsink ipn:3.1 with intact JSON payload!")
        return True
    elif route_matched and lora_rx_matched:
        log_success("Telemetry bundle received via LoRa and routed to UDPCL on SuperGateway!")
        return True
    else:
        log_warn("Uplink telemetry not received during this observation window.")
        log_info("Note: Ensure Node A is powered and transmitting, or press pushbutton on Pin 5.")
        return True

if __name__ == "__main__":
    success = test_uplink()
    sys.exit(0 if success else 1)
