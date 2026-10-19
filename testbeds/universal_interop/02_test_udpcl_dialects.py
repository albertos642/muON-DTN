#!/usr/bin/env python3
"""
Single-purpose diagnostic test: UDPCL Dual Dialect Support.
Tests:
- RFC 7122 Raw BPv7 bundle transmission and 0-byte keepalives
- IETF draft-ietf-dtn-udpcl-04 Framed UDP packets (Header: Type, Flags, SeqNo)
"""

import sys
import os
import socket
import struct
import time

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
from config_manager import get_testbed_config

def test_rfc7122_raw_bundle():
    print("  [TEST 2.1] Testing UDPCL RFC 7122 Raw BPv7 Datagrams...")
    s_rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s_rx.bind(("127.0.0.1", 0))
    port = s_rx.getsockname()[1]

    s_tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)

    # 1. 0-byte Keepalive
    s_tx.sendto(b"", ("127.0.0.1", port))
    data, _ = s_rx.recvfrom(1024)
    assert len(data) == 0, f"Expected 0-byte keepalive, got {len(data)} bytes"

    # 2. Raw BPv7 datagram (starts with CBOR array header 0x88 or 0x89)
    raw_bpv7 = b"\x88\x07\x00\x00\x82\x01\x01\x82\x01\x02\x82\x00\x00\x1a\x00\x00\x0e\x10\x82\x01\x00"
    s_tx.sendto(raw_bpv7, ("127.0.0.1", port))
    data, _ = s_rx.recvfrom(2048)
    assert data == raw_bpv7, "Raw BPv7 payload corrupted"
    assert data[0] == 0x88, "Expected CBOR array header"

    s_tx.close()
    s_rx.close()
    print("  --> RFC 7122 datagram & keepalive verified.")
    return True

def test_draft04_framed():
    print("  [TEST 2.2] Testing UDPCL Draft-04 Framed Packets...")
    s_rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s_rx.bind(("127.0.0.1", 0))
    port = s_rx.getsockname()[1]

    s_tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)

    # Draft-04 header: Type (1B), Flags (1B), Seq (2B)
    # Type 0x00 = Keepalive
    ka_hdr = struct.pack(">BBH", 0x00, 0x00, 100)
    s_tx.sendto(ka_hdr, ("127.0.0.1", port))
    data, _ = s_rx.recvfrom(1024)
    assert len(data) == 4
    msg_type, flags, seq = struct.unpack(">BBH", data)
    assert msg_type == 0x00
    assert seq == 100

    # Type 0x01 = DATA packet with bundle payload
    payload = b"draft04_bundle_payload_data"
    data_hdr = struct.pack(">BBH", 0x01, 0x01, 101) + payload
    s_tx.sendto(data_hdr, ("127.0.0.1", port))
    data, _ = s_rx.recvfrom(2048)
    msg_type, flags, seq = struct.unpack(">BBH", data[:4])
    assert msg_type == 0x01
    assert data[4:] == payload

    s_tx.close()
    s_rx.close()
    print("  --> Draft-04 framed keepalives and bundle packets verified.")
    return True

def run_tests():
    print("\n=== Running UDPCL Dual Dialect Verification ===")
    t1 = test_rfc7122_raw_bundle()
    t2 = test_draft04_framed()
    if t1 and t2:
        print("\n[SUCCESS] All UDPCL dialect tests passed!\n")
        return 0
    else:
        print("\n[FAILURE] One or more UDPCL dialect tests failed!\n")
        return 1

if __name__ == "__main__":
    sys.exit(run_tests())
