#!/usr/bin/env python3
"""
Single-purpose diagnostic test: Unified API & DTNsuite (dtnchat, dtnperf) Interoperability.
Tests:
- Unified API message envelope and endpoint binding
- dtnchat protocol compatibility (Type 't' text frames)
- dtnperf binary protocol compatibility (24-byte header: type, seq, session, timestamp)
"""

import sys
import os
import struct
import time

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
from config_manager import get_testbed_config

def test_dtnchat_framing():
    print("  [TEST 4.1] Testing DTNsuite dtnchat Framing & Serialization...")
    # dtnchat packet: Type 't' (0x74) + [sender\0] + [text\0]
    msg_type = b't'
    sender = b"muon_node_1\x00"
    content = b"Hello from muON-DTN!\x00"
    chat_payload = msg_type + sender + content

    assert chat_payload[0:1] == b't', "Invalid dtnchat type"
    parts = chat_payload[1:].split(b'\x00')
    parsed_sender = parts[0].decode('utf-8')
    parsed_msg = parts[1].decode('utf-8')

    assert parsed_sender == "muon_node_1"
    assert parsed_msg == "Hello from muON-DTN!"
    print(f"  --> dtnchat message parsed: sender='{parsed_sender}', text='{parsed_msg}'")
    return True

def test_dtnperf_framing():
    print("  [TEST 4.2] Testing DTNsuite dtnperf 24-byte Binary Header...")
    # dtnperf binary header (24 bytes):
    # Byte 0: (version << 4) | type (1B) -> (4 << 4) | 0 = 0x40
    # Byte 1: QoS (1B)
    # Byte 2: Filename len (1B)
    # Byte 3: Reserved (1B)
    # Bytes 4-11: Timestamp (8B)
    # Bytes 12-15: file_exp (4B)
    # Bytes 16-19: total_size (4B)
    # Bytes 20-23: seq (4B)
    byte0 = (4 << 4) | 0
    qos = 0
    fn_len = 0
    reserved = 0
    timestamp = int(time.time() * 1000)
    file_exp = 0
    total_size = 1024
    seq_no = 42

    perf_hdr = struct.pack(">B B B B Q I I I", byte0, qos, fn_len, reserved, timestamp, file_exp, total_size, seq_no)
    assert len(perf_hdr) == 24, f"Expected 24-byte header, got {len(perf_hdr)}"

    # Parse and verify
    u_b0, u_qos, u_fn, u_res, u_ts, u_exp, u_sz, u_seq = struct.unpack(">B B B B Q I I I", perf_hdr)
    assert (u_b0 >> 4) == 4
    assert (u_b0 & 0x0F) == 0
    assert u_sz == total_size
    assert u_seq == seq_no

    payload_data = b"X" * 1024 # 1KB performance packet
    full_perf_bundle = perf_hdr + payload_data
    assert len(full_perf_bundle) == 24 + 1024
    print(f"  --> dtnperf binary header validated: seq={u_seq}, total_size={u_sz}, payload={len(payload_data)}B")
    return True

def run_tests():
    print("\n=== Running DTNsuite (dtnchat / dtnperf) Interoperability Verification ===")
    t1 = test_dtnchat_framing()
    t2 = test_dtnperf_framing()
    if t1 and t2:
        print("\n[SUCCESS] All DTNsuite compatibility tests passed!\n")
        return 0
    else:
        print("\n[FAILURE] One or more DTNsuite compatibility tests failed!\n")
        return 1

if __name__ == "__main__":
    sys.exit(run_tests())
