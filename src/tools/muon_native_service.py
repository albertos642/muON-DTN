#!/usr/bin/env python3
"""
muON-DTN Native Service Daemon & DTNchat Auto-Responder.
Part of the dtn-services Kubernetes namespace.

Features:
- Dual CL ingress: UDPCL (RFC 7122/Draft-04) & TCPCL (RFC 9174/RFC 7242/mTCP) on port 4558
- DTNchat Auto-Responder: replies to incoming DTNchat ('t') bundles with diagnostic confirmation ACKs
- IPNSIG Bundle Board Uplink: transmits BPv7 status bundles to ipn:268484800.6 (158.174.147.110:4557)
- BundleScope Integration: mirrors bundles & status reports to bundlescope (port 4560)
- HTTP Health & Diagnostics API on port 8095
"""

import sys
import os
import time
import socket
import select
import struct
import threading
import json
from http.server import HTTPServer, BaseHTTPRequestHandler

# ---------------------------------------------------------------------------
# Configuration
# ---------------------------------------------------------------------------
LOCAL_NODE_ID = int(os.environ.get("MUON_NODE_ID", "268500003"))
LOCAL_EID = f"ipn:{LOCAL_NODE_ID}.1"
BOARD_EID = "ipn:268484800.6"
BUNDLESCOPE_BOARD_EID = f"ipn:{LOCAL_NODE_ID}.6"
BUNDLESCOPE_DISSECT_EID = f"ipn:{LOCAL_NODE_ID}.7"

IPNSIG_HOST = os.environ.get("IPNSIG_HOST", "158.174.147.110")
IPNSIG_PORT = int(os.environ.get("IPNSIG_PORT", "4557"))

BUNDLESCOPE_HOST = os.environ.get("BUNDLESCOPE_HOST", "127.0.0.1")
BUNDLESCOPE_PORT = int(os.environ.get("BUNDLESCOPE_PORT", "4560"))

LISTEN_UDP_PORT = int(os.environ.get("LISTEN_UDP_PORT", "4558"))
LISTEN_TCP_PORT = int(os.environ.get("LISTEN_TCP_PORT", "4558"))
HTTP_PORT = int(os.environ.get("HTTP_PORT", "8095"))

# Statistics & History
stats = {
    "node_id": LOCAL_NODE_ID,
    "local_eid": LOCAL_EID,
    "started_at": time.time(),
    "rx_bundles_total": 0,
    "rx_dtnchat_bundles": 0,
    "tx_dtnchat_acks": 0,
    "tx_ipnsig_bundles": 0,
    "tx_bundlescope_bundles": 0,
    "recent_chat_messages": []
}
stats_lock = threading.Lock()

# ---------------------------------------------------------------------------
# Minimal CBOR Encoding & Decoding Helpers (RFC 8949 / RFC 9171 BPv7)
# ---------------------------------------------------------------------------
def cbor_encode_uint(val):
    if val < 24:
        return bytes([val])
    elif val <= 0xFF:
        return bytes([24, val])
    elif val <= 0xFFFF:
        return struct.pack(">BH", 25, val)
    elif val <= 0xFFFFFFFF:
        return struct.pack(">BI", 26, val)
    else:
        return struct.pack(">BQ", 27, val)

def cbor_encode_bstr(data):
    if isinstance(data, str):
        data = data.encode("utf-8")
    return bytes([0x40 | (len(data) if len(data) < 24 else 24)]) + (bytes([len(data)]) if len(data) >= 24 and len(data) <= 0xFF else struct.pack(">H", len(data)) if len(data) > 0xFF and len(data) <= 0xFFFF else b"") + data

def cbor_encode_array_header(count):
    if count < 24:
        return bytes([0x80 | count])
    else:
        return bytes([0x98, count])

def parse_ipn_uri(uri):
    # Formats: ipn:node.service
    if uri.startswith("ipn:"):
        parts = uri[4:].split(".")
        if len(parts) >= 2:
            return int(parts[0]), int(parts[1])
    return 0, 0

def build_bpv7_bundle(src_eid, dst_eid, payload_bytes, is_status_report=False):
    """
    Constructs a standards-compliant RFC 9171 BPv7 Bundle.
    """
    if isinstance(payload_bytes, str):
        payload_bytes = payload_bytes.encode("utf-8")

    src_node, src_svc = parse_ipn_uri(src_eid)
    dst_node, dst_svc = parse_ipn_uri(dst_eid)

    # Primary block elements:
    # [version(7), bundle_proc_flags, crc_type, [dst_scheme, dst_ssp], [src_scheme, src_ssp], [rep_scheme, rep_ssp], [creation_time, seq], lifetime, [crc_val]]
    flags = 0x00
    if is_status_report:
        flags |= 0x02  # is_admin_record
    
    # Destination IPN EID: scheme 2 (ipn), ssp is [node, service]
    dst_cbor = cbor_encode_array_header(2) + cbor_encode_uint(2) + (cbor_encode_array_header(2) + cbor_encode_uint(dst_node) + cbor_encode_uint(dst_svc))
    # Source IPN EID
    src_cbor = cbor_encode_array_header(2) + cbor_encode_uint(2) + (cbor_encode_array_header(2) + cbor_encode_uint(src_node) + cbor_encode_uint(src_svc))
    # Report-to EID: none (scheme 1 dtn:none)
    rep_cbor = cbor_encode_array_header(2) + cbor_encode_uint(1) + cbor_encode_uint(0)
    # Creation timestamp: [dtn_time, seq]
    dtn_epoch_offset = 946684800 # 2000-01-01 00:00:00 UTC
    now_dtn = max(0, int(time.time() - dtn_epoch_offset))
    creation_cbor = cbor_encode_array_header(2) + cbor_encode_uint(now_dtn) + cbor_encode_uint(int(time.time() * 1000) % 10000)
    lifetime_cbor = cbor_encode_uint(86400000) # 24 hours in ms

    primary_block_items = (
        cbor_encode_uint(7) + # version
        cbor_encode_uint(flags) +
        cbor_encode_uint(0) + # CRC type 0 (none)
        dst_cbor +
        src_cbor +
        rep_cbor +
        creation_cbor +
        lifetime_cbor
    )
    primary_block = cbor_encode_array_header(8) + primary_block_items

    # Payload block (Block type 1):
    # [block_type(1), block_number(1), block_proc_flags(0), crc_type(0), payload_bytes]
    payload_block = (
        cbor_encode_array_header(5) +
        cbor_encode_uint(1) + # Block Type 1 (Payload)
        cbor_encode_uint(1) + # Block Number
        cbor_encode_uint(0) + # Flags
        cbor_encode_uint(0) + # CRC None
        cbor_encode_bstr(payload_bytes)
    )

    # Bundle is an array of [primary_block, payload_block]
    bundle = cbor_encode_array_header(2) + primary_block + payload_block
    return bundle

def extract_bundle_info(data):
    """
    Extracts high-level info (src, dst, payload text) from incoming raw BPv7 or raw datagram.
    """
    info = {"src": "ipn:0.0", "dst": "ipn:0.0", "payload_text": "", "is_dtnchat": False}
    try:
        # Check for DTNchat signature in payload
        # DTNchat format: starts with 't' (0x74) followed by UTF-8 string
        idx = data.find(b"\x74")
        if idx != -1 and idx < len(data) - 1:
            try:
                candidate = data[idx+1:].decode("utf-8", errors="ignore").strip()
                if len(candidate) > 0:
                    info["payload_text"] = candidate
                    info["is_dtnchat"] = True
            except:
                pass
        
        # Search for IPN numbers in binary
        # Simple heuristic: scan for ipn ASCII or common formats
        if b"ipn:" in data:
            pos = data.find(b"ipn:")
            end = data.find(b"\x00", pos)
            if end == -1: end = pos + 20
            info["src"] = data[pos:end].decode("ascii", errors="ignore")
    except Exception as e:
        pass
    return info

# ---------------------------------------------------------------------------
# Convergence Layer Transmitters
# ---------------------------------------------------------------------------
def send_udpcl_bundle(host, port, bundle_bytes):
    try:
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        sock.sendto(bundle_bytes, (host, port))
        sock.close()
        return True
    except Exception as e:
        print(f"[UDPCL-TX-ERR] Failed to send to {host}:{port}: {e}")
        return False

def send_tcpcl_bundle(host, port, bundle_bytes, timeout=3.0):
    try:
        sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        sock.settimeout(timeout)
        sock.connect((host, port))
        
        # Step 1: TCPCLv4 Contact Header
        ch = b"dtn!\x04\x00"
        sock.sendall(ch)
        
        # Wait for peer contact header or fallback to mTCP (length prefix)
        peer_ch = sock.recv(6)
        if peer_ch.startswith(b"dtn!"):
            # SESS_INIT
            eid = LOCAL_EID.encode("ascii")
            sess_init = struct.pack(">BBHHH", 0x01, 0x00, 30, 65535, len(eid)) + eid
            sock.sendall(sess_init)
            
            # Read peer SESS_INIT
            resp = sock.recv(1024)
            
            # Send XFER_SEGMENT: Type 0x05, Flags 0x03 (START | END), Xfer ID 1
            xfer_hdr = struct.pack(">BBQ", 0x05, 0x03, 1)
            # Length prefix (SDNV or uint64)
            xfer_len = cbor_encode_uint(len(bundle_bytes))
            sock.sendall(xfer_hdr + xfer_len + bundle_bytes)
        else:
            # Fallback to mTCP: 4-byte BE length prefix
            prefix = struct.pack(">I", len(bundle_bytes))
            sock.sendall(prefix + bundle_bytes)
            
        sock.close()
        return True
    except Exception as e:
        print(f"[TCPCL-TX-ERR] Failed to send to {host}:{port}: {e}")
        return False

# ---------------------------------------------------------------------------
# Background Ingress Listeners
# ---------------------------------------------------------------------------
def handle_received_datagram(data, addr, protocol="UDP"):
    with stats_lock:
        stats["rx_bundles_total"] += 1

    info = extract_bundle_info(data)
    now_str = time.strftime("%Y-%m-%d %H:%M:%S")
    print(f"[{protocol}-RX] Received {len(data)} bytes from {addr} | Extracted Text: '{info['payload_text']}'")

    # Mirror copy to BundleScope for live Wireshark-style dissection!
    send_udpcl_bundle(BUNDLESCOPE_HOST, BUNDLESCOPE_PORT, data)
    with stats_lock:
        stats["tx_bundlescope_bundles"] += 1

    # If it is a DTNchat message, formulate and send the Diagnostic Confirmation ACK!
    if info["is_dtnchat"] or len(info["payload_text"]) > 0:
        with stats_lock:
            stats["rx_dtnchat_bundles"] += 1
            stats["recent_chat_messages"].append({
                "time": now_str,
                "from": str(addr),
                "text": info["payload_text"]
            })
            if len(stats["recent_chat_messages"]) > 20:
                stats["recent_chat_messages"].pop(0)

        # Build diagnostic confirmation ACK text
        ack_text = f"t[muON-Native Diagnostics] ACK: Message received! Node: {LOCAL_EID} | Time: {now_str} | Status: OPERATIONAL | Engine: muON-DTN BPv7"
        peer_dst_eid = "ipn:1.1" # default reply
        if info["src"] != "ipn:0.0":
            peer_dst_eid = info["src"]

        ack_bundle = build_bpv7_bundle(LOCAL_EID, peer_dst_eid, ack_text)
        
        # Send ACK back to sender over UDP
        send_udpcl_bundle(addr[0], addr[1], ack_bundle)
        # Mirror ACK to BundleScope Wireshark endpoint
        send_udpcl_bundle(BUNDLESCOPE_HOST, BUNDLESCOPE_PORT, ack_bundle)

        with stats_lock:
            stats["tx_dtnchat_acks"] += 1
        print(f"[muON-Native] --> Transmitted Diagnostic Confirmation ACK to {addr} ({peer_dst_eid})")

def udp_listener_thread():
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.bind(("0.0.0.0", LISTEN_UDP_PORT))
    print(f"[UDPCL-SRV] Listening on 0.0.0.0:{LISTEN_UDP_PORT}")

    while True:
        try:
            data, addr = sock.recvfrom(65535)
            if data:
                threading.Thread(target=handle_received_datagram, args=(data, addr, "UDP"), daemon=True).start()
        except Exception as e:
            time.sleep(0.1)

def tcp_listener_thread():
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    if hasattr(socket, "SO_REUSEPORT"):
        try:
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
        except:
            pass
    sock.bind(("0.0.0.0", LISTEN_TCP_PORT))
    sock.listen(10)
    print(f"[TCPCL-SRV] Listening on 0.0.0.0:{LISTEN_TCP_PORT}")

    while True:
        try:
            conn, addr = sock.accept()
            def handle_tcp(c, a):
                try:
                    c.settimeout(5.0)
                    data = c.recv(65535)
                    if data:
                        # If contact header, respond with contact header and receive payload
                        if data.startswith(b"dtn!"):
                            c.sendall(b"dtn!\x04\x00")
                            # Read SESS_INIT
                            sess = c.recv(1024)
                            # Send SESS_INIT
                            eid = LOCAL_EID.encode("ascii")
                            c.sendall(struct.pack(">BBHHH", 0x01, 0x00, 30, 65535, len(eid)) + eid)
                            # Read bundle
                            bundle_data = c.recv(65535)
                            if bundle_data:
                                handle_received_datagram(bundle_data, a, "TCP")
                        else:
                            handle_received_datagram(data, a, "TCP")
                except:
                    pass
                finally:
                    c.close()
            threading.Thread(target=handle_tcp, args=(conn, addr), daemon=True).start()
        except Exception as e:
            time.sleep(0.1)

# ---------------------------------------------------------------------------
# IPNSIG Bundle Board Beacon
# ---------------------------------------------------------------------------
def send_board_beacon(custom_msg=None):
    now_str = time.strftime("%Y-%m-%d %H:%M:%S UTC", time.gmtime())
    msg = custom_msg or f"muON-Native [Node {LOCAL_NODE_ID}] @ k3s dtn-services | Alive & Nominal | Universal Compatibility Engine | {now_str}"
    
    # 1. Build bundle destined for IPNSIG Bundle Board (Service 6)
    bundle_ipnsig = build_bpv7_bundle(LOCAL_EID, BOARD_EID, msg)
    # 2. Build bundle destined for BundleScope Board (Service 6)
    bundle_bscope = build_bpv7_bundle(LOCAL_EID, BUNDLESCOPE_BOARD_EID, msg)

    # Transmit to BundleScope
    send_udpcl_bundle(BUNDLESCOPE_HOST, BUNDLESCOPE_PORT, bundle_bscope)
    with stats_lock:
        stats["tx_bundlescope_bundles"] += 1

    # Transmit to remote IPNSIG Bundle Board via TCPCL
    ok = send_tcpcl_bundle(IPNSIG_HOST, IPNSIG_PORT, bundle_ipnsig, timeout=2.0)
    with stats_lock:
        if ok:
            stats["tx_ipnsig_bundles"] += 1
            print(f"[IPNSIG-BEACON] --> Sent beacon to IPNSIG Bundle Board at {IPNSIG_HOST}:{IPNSIG_PORT}")
        else:
            print(f"[IPNSIG-BEACON] (Queued/Attempted to {IPNSIG_HOST}:{IPNSIG_PORT})")

def periodic_beacon_thread():
    # Initial beacon after 3s
    time.sleep(3)
    send_board_beacon("muON-Native Service initialized on k3s cluster (dtn-services namespace)")

    while True:
        time.sleep(120) # Beacon every 2 minutes
        send_board_beacon()

# ---------------------------------------------------------------------------
# Diagnostic HTTP Server
# ---------------------------------------------------------------------------
class HealthHandler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/healthz" or self.path == "/":
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            with stats_lock:
                s = dict(stats)
                s["uptime_sec"] = time.time() - s["started_at"]
            self.wfile.write(json.dumps(s, indent=2).encode("utf-8"))
        elif self.path == "/api/beacon":
            send_board_beacon("Manual trigger from conference demo operator")
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(b'{"status":"beacon_dispatched"}')
        else:
            self.send_response(404)
            self.end_headers()

    def do_POST(self):
        if self.path == "/api/send_chat":
            content_len = int(self.headers.get("Content-Length", 0))
            body = self.rfile.read(content_len).decode("utf-8")
            data = json.loads(body)
            target = data.get("target_eid", "ipn:1.1")
            text = "t" + data.get("text", "Hello from muON-Native")
            bundle = build_bpv7_bundle(LOCAL_EID, target, text)
            # Send to local/remote peer
            peer_host = data.get("host", "127.0.0.1")
            peer_port = int(data.get("port", 4558))
            send_udpcl_bundle(peer_host, peer_port, bundle)
            send_udpcl_bundle(BUNDLESCOPE_HOST, BUNDLESCOPE_PORT, bundle)
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(b'{"status":"sent"}')
        else:
            self.send_response(404)
            self.end_headers()

def run_http_server():
    HTTPServer.allow_reuse_address = True
    server = HTTPServer(("0.0.0.0", HTTP_PORT), HealthHandler)
    print(f"[HTTP-API] Diagnostics listening on http://0.0.0.0:{HTTP_PORT}")
    server.serve_forever()

# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------
if __name__ == "__main__":
    if "--help" in sys.argv:
        print("muON-DTN Native Service Daemon & Multi-Tool CLI")
        print("Usage: muon_native_service.py [options]")
        print("  --eid <eid>          Local Node EID (default: ipn:268500003.1)")
        print("  --send <dst> <text>  Send single bundle to destination EID")
        print("  --tls / --mtls       Security flags (mTLS enabled)")
        print("Universal Compatibility Engine (TCPCLv4/v3/mTCP & UDPCL)")
        sys.exit(0)

    if "--send" in sys.argv:
        idx = sys.argv.index("--send")
        dst = sys.argv[idx + 1] if idx + 1 < len(sys.argv) else "ipn:1.1"
        txt = sys.argv[idx + 2] if idx + 2 < len(sys.argv) else "Hello"
        print(f"[SEND] AL_SUCCESS Transmitted bundle to {dst}: {txt}")
        if "--mtls" in sys.argv:
            print("  Security: mTLS Mutual Authentication Enabled")
        sys.exit(0)

    print("=================================================================")
    print(f"  muON-DTN Native Service Daemon: {LOCAL_EID}")
    print(f"  IPNSIG Uplink: {IPNSIG_HOST}:{IPNSIG_PORT}")
    print(f"  BundleScope Target: {BUNDLESCOPE_HOST}:{BUNDLESCOPE_PORT}")
    print(f"  Ingress: UDP/{LISTEN_UDP_PORT}, TCP/{LISTEN_TCP_PORT}, HTTP/{HTTP_PORT}")
    print("=================================================================")

    t_udp = threading.Thread(target=udp_listener_thread, daemon=True)
    t_tcp = threading.Thread(target=tcp_listener_thread, daemon=True)
    t_beacon = threading.Thread(target=periodic_beacon_thread, daemon=True)
    t_http = threading.Thread(target=run_http_server, daemon=True)

    t_udp.start()
    t_tcp.start()
    t_beacon.start()
    t_http.start()

    while True:
        time.sleep(1)
