#!/usr/bin/env python3
"""
Test 05: Verify RFC 9174 TCPCLv4 Contact Header & SESS_INIT Handshake.
"""

import sys
import os
import socket
import struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_env import (
    SUPERGW_IP, SUPERGW_TCP_PORT,
    log_step, log_info, log_success, log_error
)

def test_tcpcl_handshake():
    log_step("05 - RFC 9174 TCPCLv4 Contact Header & SESS_INIT Handshake Verification")
    log_info(f"Target SuperGateway TCPCLv4: {SUPERGW_IP}:{SUPERGW_TCP_PORT}")

    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.settimeout(5.0)

    try:
        sock.connect((SUPERGW_IP, SUPERGW_TCP_PORT))
        log_info("TCP connection established.")
    except Exception as e:
        log_error(f"Failed to connect to {SUPERGW_IP}:{SUPERGW_TCP_PORT}: {e}")
        return False

    try:
        # 1. Send Active Contact Header (RFC 9174 Section 4.2)
        # Magic: 'dtn!' (4 bytes) | Version: 0x04 (1 byte) | Flags: 0x00 (1 byte, CAN_TLS=0)
        contact_hdr = b"dtn!\x04\x00"
        log_info(f"Sending Contact Header: {contact_hdr.hex()} ('dtn!', v4, flags=0)...")
        sock.sendall(contact_hdr)

        # 2. Receive Passive Contact Header
        reply_hdr = sock.recv(6)
        if len(reply_hdr) < 6:
            log_error(f"Incomplete Contact Header reply from SuperGateway (got {len(reply_hdr)} bytes).")
            return False

        magic = reply_hdr[:4]
        version = reply_hdr[4]
        flags = reply_hdr[5]

        log_info(f"Received Contact Header reply: magic={magic}, version={version}, flags={flags}")
        if magic != b"dtn!":
            log_error(f"Invalid magic received: {magic} (expected b'dtn!')")
            return False
        if version != 4:
            log_error(f"Invalid TCPCL version: {version} (expected 4)")
            return False

        log_success("Contact Header exchange verified: RFC 9174 v4 confirmed.")

        # 3. Send SESS_INIT (RFC 9174 Section 4.3, Table 2: Type 0x07)
        # Type: 0x07 | Keepalive: uint16 | SegMRU: uint64 | XferMRU: uint64 | NodeLen: uint16 | NodeId | ExtLen: uint32
        node_id = b"ipn:3.1"
        sess_init = struct.pack(
            "!B H Q Q H",
            0x07,           # Message Type SESS_INIT (0x07 in RFC 9174)
            30,             # Keepalive 30s
            2048,           # Segment MRU 2048 B
            65536,          # Transfer MRU 64 KB
            len(node_id)    # Node ID len
        ) + node_id + struct.pack("!I", 0) # 0 extensions

        log_info(f"Sending SESS_INIT (Local EID: ipn:3.1, Keepalive: 30s)...")
        sock.sendall(sess_init)

        # 4. Receive SESS_INIT reply from SuperGateway
        # Read header: 1 byte type, 2 bytes keepalive, 8 bytes segMRU, 8 bytes xferMRU, 2 bytes nodeLen
        reply_init = sock.recv(21)
        if len(reply_init) < 21:
            log_error(f"Incomplete SESS_INIT reply (got {len(reply_init)} bytes).")
            return False

        msg_type, ka, seg_mru, xfer_mru, node_len = struct.unpack("!B H Q Q H", reply_init)
        if msg_type != 0x07:
            log_error(f"Unexpected message type in SESS_INIT response: {msg_type} (expected 0x07)")
            return False

        peer_node_id = sock.recv(node_len) if node_len > 0 else b""
        ext_len_raw = sock.recv(4)
        ext_len = struct.unpack("!I", ext_len_raw)[0] if len(ext_len_raw) == 4 else 0

        log_info(f"Received SuperGateway SESS_INIT:")
        log_info(f"  - Peer Node ID: {peer_node_id.decode('utf-8', errors='replace')}")
        log_info(f"  - Negotiated Keepalive: {ka} s")
        log_info(f"  - Peer Segment MRU: {seg_mru} bytes")
        log_info(f"  - Peer Transfer MRU: {xfer_mru} bytes")

        log_success("TCPCLv4 RFC 9174 Full Session Handshake SUCCESSFUL!")
        return True

    except Exception as e:
        log_error(f"TCPCLv4 handshake error: {e}")
        return False
    finally:
        sock.close()

if __name__ == "__main__":
    success = test_tcpcl_handshake()
    sys.exit(0 if success else 1)
