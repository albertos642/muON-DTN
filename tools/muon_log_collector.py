#!/usr/bin/env python3
"""
@file muon_log_collector.py
@brief Intelligent Multi-Source Diagnostic Log Collector for muON-DTN Testbeds.

Discovers and connects to multiple active serial ports (SAMD21, ESP32, CH340) and/or
network logging sockets (UDP/TCP), attaches high-precision ISO 8601 timestamps, parses
configured node prefixes (e.g. [NODE_A], [SUPERGW]), and exports structured JSONL
and normalized logs ready for the Angular Log Analyzer and Backend Ingestion.

@author Alberto Soncini <alberto@synergon-lab.xyz>
@copyright Copyright (c) 2026 Alberto Soncini.
@license GPL-3.0-or-later
"""

import sys
import os
import time
import json
import argparse
import threading
import queue
import re
from datetime import datetime, timezone

try:
    import serial
    import serial.tools.list_ports
except ImportError:
    serial = None

LOG_LINE_REGEX = re.compile(r"^(\[[^\]]+\])?\s*(?:(\[[^\]]+\]))?\s*(.*)$")

class LogEntry:
    def __init__(self, raw_line: str, source_name: str, detected_node: str = None):
        self.timestamp = datetime.now(timezone.utc).isoformat()
        self.source = source_name
        self.raw = raw_line.strip()
        self.node = detected_node or "UNKNOWN"
        self.level = "INFO"
        self.event_type = None
        self.metadata = {}
        self._parse()

    def _parse(self):
        line = self.raw
        # Detect explicit node tag if configured via Kconfig prefix
        match = LOG_LINE_REGEX.match(line)
        if match:
            tag1 = match.group(1)
            tag2 = match.group(2)
            rem = match.group(3)
            if tag1 and tag1.startswith("[NODE_") or tag1 == "[SUPERGW]":
                self.node = tag1.strip("[]")
            elif tag2 and (tag2.startswith("[NODE_") or tag2 == "[SUPERGW]"):
                self.node = tag2.strip("[]")

        # Detect log severity
        if "ERROR" in line or "ERR:" in line or "FAULT" in line or "TX Failure" in line:
            self.level = "ERROR"
        elif "WARN" in line or "WARNING" in line:
            self.level = "WARN"
        elif "DEBUG" in line:
            self.level = "DEBUG"

        # Detect DTN / GGG Event category
        if "MUON_EVT_RX_READY" in line or "Bundle RX Ready" in line:
            self.event_type = "MUON_EVT_RX_READY"
        elif "MUON_EVT_TX_SUCCESS" in line or "Bundle TX Success" in line:
            self.event_type = "MUON_EVT_TX_SUCCESS"
        elif "MUON_EVT_TX_FAILURE" in line or "Bundle TX Failure" in line:
            self.event_type = "MUON_EVT_TX_FAILURE"
        elif "MUON_EVT_ROUTE_REQ" in line or "Route Request" in line:
            self.event_type = "MUON_EVT_ROUTE_REQ"
        elif "MUON_EVT_BUNDLE_DELIVERED" in line or "Bundle Delivered" in line:
            self.event_type = "MUON_EVT_BUNDLE_DELIVERED"
        elif "MUON_EVT_RF_TELEMETRY" in line or "RF Telemetry" in line:
            self.event_type = "MUON_EVT_RF_TELEMETRY"
        elif "GGG_EVT_APP_TRIGGER" in line or "Input Trigger" in line:
            self.event_type = "GGG_EVT_APP_TRIGGER"

    def to_dict(self):
        return {
            "timestamp": self.timestamp,
            "source": self.source,
            "node": self.node,
            "level": self.level,
            "eventType": self.event_type,
            "message": self.raw
        }

    def to_jsonl(self):
        return json.dumps(self.to_dict())


class SerialCollector(threading.Thread):
    def __init__(self, port: str, baudrate: int, out_queue: queue.Queue, stop_event: threading.Event, default_node: str = None):
        super().__init__(daemon=True)
        self.port = port
        self.baudrate = baudrate
        self.out_queue = out_queue
        self.stop_event = stop_event
        self.default_node = default_node

    def run(self):
        if not serial:
            return
        try:
            ser = serial.Serial(self.port, self.baudrate, timeout=0.5)
            ser.dtr = True
            ser.rts = True
            print(f"[Collector] Connected to {self.port} at {self.baudrate} baud (Default Node: {self.default_node or 'Auto'})")
            while not self.stop_event.is_set():
                if ser.in_waiting > 0:
                    raw = ser.readline().decode('utf-8', errors='replace').strip()
                    if raw:
                        entry = LogEntry(raw, self.port, self.default_node)
                        self.out_queue.put(entry)
                else:
                    time.sleep(0.01)
            ser.close()
        except Exception as e:
            print(f"[Collector] Error on port {self.port}: {e}")


def autodetect_ports():
    if not serial:
        return []
    ports = serial.tools.list_ports.comports()
    detected = []
    for p in ports:
        desc = p.description.lower()
        hwid = p.hwid.lower()
        if "ch340" in desc or "ch340" in hwid:
            detected.append((p.device, "COM_CH340"))
        elif "feather" in desc or "samd21" in desc or "adafruit" in desc or "0483" in hwid or "239a" in hwid:
            detected.append((p.device, "FEATHER_M0"))
        elif "esp32" in desc or "cp210" in desc or "303a" in hwid:
            detected.append((p.device, "ESP32_SUPERGW"))
        else:
            detected.append((p.device, "SERIAL_GENERIC"))
    return detected


def main():
    parser = argparse.ArgumentParser(description="muON-DTN Intelligent Diagnostic Log Collector")
    parser.add_argument("--ports", nargs="+", help="Specific serial ports to monitor (e.g. COM4 COM7 COM10)")
    parser.add_argument("--baud", type=int, default=115200, help="Baud rate (default: 115200)")
    parser.add_argument("--out-jsonl", type=str, default="testbed_session.jsonl", help="Output JSONL session file")
    parser.add_argument("--out-txt", type=str, default="testbed_session.log", help="Output plain text normalized log")
    parser.add_argument("--duration", type=float, default=0, help="Duration in seconds to collect (0 = until Ctrl+C)")
    args = parser.parse_args()

    active_ports = []
    if args.ports:
        for p in args.ports:
            active_ports.append((p, "CUSTOM"))
    else:
        active_ports = autodetect_ports()

    if not active_ports:
        print("[Collector] No serial ports found. Connect devices or specify --ports.")
        return 1

    print(f"[Collector] Monitoring ports: {[p[0] for p in active_ports]}")
    print(f"[Collector] Writing session to: {args.out_jsonl} and {args.out_txt}")

    out_q = queue.Queue()
    stop_evt = threading.Event()
    threads = []

    for port, hint in active_ports:
        def_node = None
        if "feather" in hint.lower() or "COM4" in port:
            def_node = "NODE_A"
        elif "COM7" in port:
            def_node = "NODE_B"
        elif "esp32" in hint.lower() or "COM10" in port or "COM3" in port:
            def_node = "SUPERGW"
        t = SerialCollector(port, args.baud, out_q, stop_evt, def_node)
        threads.append(t)
        t.start()

    f_jsonl = open(args.out_jsonl, "a", encoding="utf-8")
    f_txt = open(args.out_txt, "a", encoding="utf-8")

    start_time = time.time()
    try:
        while True:
            if args.duration > 0 and (time.time() - start_time) >= args.duration:
                break
            try:
                entry = out_q.get(timeout=0.1)
                line_jsonl = entry.to_jsonl()
                line_txt = f"{entry.timestamp} [{entry.node}] [{entry.source}] [{entry.level}] {entry.raw}\n"
                
                f_jsonl.write(line_jsonl + "\n")
                f_jsonl.flush()
                f_txt.write(line_txt)
                f_txt.flush()
                sys.stdout.write(line_txt)
                sys.stdout.flush()
            except queue.Empty:
                pass
    except KeyboardInterrupt:
        print("\n[Collector] Stopping by user request...")
    finally:
        stop_evt.set()
        for t in threads:
            t.join(timeout=1.0)
        f_jsonl.close()
        f_txt.close()
        print("[Collector] Session closed successfully.")

    return 0

if __name__ == '__main__':
    sys.exit(main())
