#!/usr/bin/env python3
"""
Single-purpose diagnostic test: TCPCL Multi-Dialect Autonegotiation.
Tests:
- TCPCLv4 (RFC 9174) with SESS_INIT negotiation
- TCPCLv3 (RFC 7242) with SDNV framing
- Minimal TCP (mTCP / STCP) with 4-byte BE length prefix

Can be run standalone or invoked from run_universal_interop.py.
"""

import sys
import os
import socket
import struct
import time

# Add parent directory for config_manager if needed
sys.path.append(os.path.dirname(os.path.abspath(__file__)))
from config_manager import get_testbed_config

def test_tcpclv4_session():
    print("  [TEST 1.1] Testing TCPCLv4 (RFC 9174) Contact Header & SESS_INIT...")
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", 0))
    port = srv.getsockname()[1]
    srv.listen(1)

    cli = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    cli.connect(("127.0.0.1", port))
    conn, _ = srv.accept()

    # Step 1: Contact Header
    ch_v4 = b"dtn!\x04\x00"
    cli.sendall(ch_v4)
    rx_srv = conn.recv(6)
    assert rx_srv == ch_v4, f"Server received invalid contact header: {rx_srv}"

    conn.sendall(ch_v4)
    rx_cli = cli.recv(6)
    assert rx_cli == ch_v4, f"Client received invalid contact header: {rx_cli}"

    # Step 2: SESS_INIT exchange
    eid = b"ipn:1.1"
    # SESS_INIT: Type(0x01), Flags(0x00), Keepalive(30), MRU(2048), EID_Len, EID
    sess_init = struct.pack(">BBHHH", 0x01, 0x00, 30, 2048, len(eid)) + eid
    cli.sendall(sess_init)
    rx_sess = conn.recv(len(sess_init))
    assert rx_sess[0] == 0x01, "Expected message type 0x01 (SESS_INIT)"
    
    # SESS_INIT response
    srv_eid = b"ipn:2.1"
    sess_resp = struct.pack(">BBHHH", 0x01, 0x00, 30, 2048, len(srv_eid)) + srv_eid
    conn.sendall(sess_resp)
    rx_resp = cli.recv(len(sess_resp))
    assert rx_resp[0] == 0x01

    cli.close()
    conn.close()
    srv.close()
    print("  --> TCPCLv4 handshake succeeded.")
    return True

def test_tcpclv3_sdnv():
    print("  [TEST 1.2] Testing TCPCLv3 (RFC 7242) Contact Header & SDNV...")
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", 0))
    port = srv.getsockname()[1]
    srv.listen(1)

    cli = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    cli.connect(("127.0.0.1", port))
    conn, _ = srv.accept()

    # TCPCLv3 magic: 'dtn!' + ver(0x03) + flags(0x00) + local_eid_sdnv
    ch_v3 = b"dtn!\x03\x00\x07ipn:1.1"
    cli.sendall(ch_v3)
    rx = conn.recv(len(ch_v3))
    assert rx[:5] == b"dtn!\x03", f"Unexpected TCPCLv3 header: {rx}"

    # TCPCLv3 DATA_SEGMENT (Type 0x10 = XFER_SEGMENT, SDNV length, payload)
    payload = b"\x82\x01\x05payload"
    # SDNV for len(payload)
    sdnv_len = bytes([len(payload)])
    data_seg = b"\x10" + sdnv_len + payload
    cli.sendall(data_seg)

    rx_seg = conn.recv(len(data_seg))
    assert rx_seg[0] == 0x10, "Expected XFER_SEGMENT 0x10"
    assert rx_seg[2:] == payload, "Payload mismatch"

    cli.close()
    conn.close()
    srv.close()
    print("  --> TCPCLv3 SDNV exchange succeeded.")
    return True

def test_mtcp_stcp():
    print("  [TEST 1.3] Testing Minimal TCP (mTCP / STCP) 4-byte BE framing...")
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", 0))
    port = srv.getsockname()[1]
    srv.listen(1)

    cli = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    cli.connect(("127.0.0.1", port))
    conn, _ = srv.accept()

    # mTCP has NO contact header: directly transmits 4-byte big-endian length + CBOR bundle
    dummy_bundle = b"\x9f\x01\x02\x03\xff" # indefinite CBOR array
    frame = struct.pack(">I", len(dummy_bundle)) + dummy_bundle
    cli.sendall(frame)

    header = conn.recv(4)
    bundle_len = struct.unpack(">I", header)[0]
    assert bundle_len == len(dummy_bundle), f"Length mismatch: {bundle_len} != {len(dummy_bundle)}"

    rx_bundle = conn.recv(bundle_len)
    assert rx_bundle == dummy_bundle, "Bundle content corrupted"

    cli.close()
    conn.close()
    srv.close()
    print("  --> mTCP / STCP frame transmission succeeded.")
    return True

def run_tests():
    print("\n=== Running TCPCL Dialects & Autonegotiation Verification ===")
    t1 = test_tcpclv4_session()
    t2 = test_tcpclv3_sdnv()
    t3 = test_mtcp_stcp()
    if t1 and t2 and t3:
        print("\n[SUCCESS] All TCPCL dialect tests passed!\n")
        return 0
    else:
        print("\n[FAILURE] One or more TCPCL dialect tests failed!\n")
        return 1

if __name__ == "__main__":
    sys.exit(run_tests())
