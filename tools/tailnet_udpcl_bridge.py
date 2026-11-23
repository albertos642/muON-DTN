#!/usr/bin/env python3
"""
UDPCL & Tailnet Discovery Bridge for Android Termux Hotspot ("Fyre Galaxy S24 Ultra").

Runs on the Android device (unrooted Termux, Python 3 stdlib only) to connect
a Wi-Fi hotspot client (ESP32-S3 SuperGateway) to the Tailscale Tailnet (100.64.0.0/10):
  1. HTTP Helper Server (default :4559):
     - Responds to GET /tailnet from the ESP32 SuperGateway with the phone's live
       Tailscale 100.64.x.y IP and learns the SuperGateway's Wi-Fi hotspot IP.
     - Exposes GET /health with forwarding counters and detected endpoints.
  2. Bidirectional UDPCL Relay (default :4556/UDP):
     - Forwards UDPCL bundles arriving from Tailnet (e.g. k3s cluster 100.64.0.2)
       directly to the SuperGateway on the hotspot LAN, and relays return UDPCL
       datagrams back to the originating Tailnet peer.
"""

import argparse
import ipaddress
import json
import signal
import socket
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse
from urllib.request import Request, urlopen

TAILNET_CIDR = ipaddress.IPv4Network("100.64.0.0/10")


def is_tailnet_ip(ip_str: str) -> bool:
    try:
        return ipaddress.IPv4Address(ip_str.strip()) in TAILNET_CIDR
    except Exception:
        return False


class BridgeState:
    def __init__(self, target_ip: str | None, target_port: int, listen_port: int,
                 whoami_url: str, probe_host: str, static_tailnet_ip: str | None):
        self.lock = threading.Lock()
        self.pinned_target = bool(target_ip)
        self.target_addr = (target_ip, target_port) if target_ip else None
        self.default_target_port = target_port
        self.listen_port = listen_port
        self.whoami_url = whoami_url
        self.probe_host = probe_host
        self.static_tailnet_ip = static_tailnet_ip
        self.cached_tailnet_ip = static_tailnet_ip if (static_tailnet_ip and is_tailnet_ip(static_tailnet_ip)) else None
        self.last_tailnet_peer = None
        self.last_node_id = ""
        self.rx_from_tailnet = 0
        self.tx_to_sgw = 0
        self.rx_from_sgw = 0
        self.tx_to_tailnet = 0
        self.dropped_no_target = 0
        self.last_probe_at = None
        self.last_packet_at = None
        self.stop_event = threading.Event()

    def detect_tailnet_ip(self) -> str | None:
        if self.static_tailnet_ip and is_tailnet_ip(self.static_tailnet_ip):
            with self.lock:
                self.cached_tailnet_ip = self.static_tailnet_ip
            return self.static_tailnet_ip

        # Method 1: Ask dtn-control-backend over Tailnet (verifies end-to-end Tailnet reachability)
        if self.whoami_url:
            try:
                req = Request(self.whoami_url, headers={"User-Agent": "muON-Termux-Bridge/1.0"})
                with urlopen(req, timeout=2.0) as resp:
                    if 200 <= resp.status < 300:
                        payload = json.loads(resp.read().decode("utf-8", errors="replace"))
                        candidate = str(payload.get("ip", "")).strip()
                        if payload.get("isTailnet") and is_tailnet_ip(candidate):
                            with self.lock:
                                self.cached_tailnet_ip = candidate
                            return candidate
            except Exception:
                pass

        # Method 2: Ask OS routing table via unconnected UDP connect() to Tailnet peer
        try:
            probe_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            try:
                probe_sock.connect((self.probe_host, 4556))
                local_ip = probe_sock.getsockname()[0]
                if is_tailnet_ip(local_ip):
                    with self.lock:
                        self.cached_tailnet_ip = local_ip
                    return local_ip
            finally:
                probe_sock.close()
        except Exception:
            pass

        with self.lock:
            self.cached_tailnet_ip = None
        return None


def log_msg(msg: str) -> None:
    ts = time.strftime("%H:%M:%S")
    print(f"[{ts}] {msg}", flush=True)


def make_handler(state: BridgeState):
    class TailnetHelperHandler(BaseHTTPRequestHandler):
        def log_message(self, format: str, *args) -> None:
            return

        def _send_json(self, code: int, obj: dict) -> None:
            raw = json.dumps(obj).encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(raw)))
            self.end_headers()
            self.wfile.write(raw)

        def do_GET(self) -> None:
            parsed = urlparse(self.path)
            if parsed.path == "/tailnet":
                qs = parse_qs(parsed.query)
                req_ip = (qs.get("localIp", [""])[0] or "").strip()
                req_port_raw = (qs.get("udpPort", [""])[0] or "").strip()
                node_id = (qs.get("nodeId", [""])[0] or "").strip()

                esp_ip = req_ip if req_ip else self.client_address[0]
                try:
                    esp_port = int(req_port_raw) if req_port_raw else state.default_target_port
                    if not (1 <= esp_port <= 65535):
                        esp_port = state.default_target_port
                except ValueError:
                    esp_port = state.default_target_port

                with state.lock:
                    state.last_probe_at = time.strftime("%Y-%m-%dT%H:%M:%S")
                    if node_id:
                        state.last_node_id = node_id
                    if not state.pinned_target and esp_ip:
                        state.target_addr = (esp_ip, esp_port)
                    active_target = state.target_addr

                tailnet_ip = state.detect_tailnet_ip()
                target_str = f"{active_target[0]}:{active_target[1]}" if active_target else ""
                if tailnet_ip:
                    log_msg(
                        f"[Helper] /tailnet OK -> tailnetIp={tailnet_ip}, "
                        f"learnedTarget={target_str} (from {self.client_address[0]})"
                    )
                    self._send_json(200, {
                        "tailnet": True,
                        "tailnetIp": tailnet_ip,
                        "udpPort": state.listen_port,
                        "learnedTarget": target_str,
                        "nodeId": node_id,
                    })
                else:
                    log_msg(
                        f"[Helper] /tailnet 503: Tailscale interface unreachable "
                        f"(learnedTarget={target_str})"
                    )
                    self._send_json(503, {
                        "tailnet": False,
                        "error": "tailscale_unreachable",
                        "learnedTarget": target_str,
                    })
                return

            if parsed.path == "/health":
                tailnet_ip = state.detect_tailnet_ip()
                with state.lock:
                    payload = {
                        "ok": True,
                        "tailnetIp": tailnet_ip,
                        "listenPort": state.listen_port,
                        "target": f"{state.target_addr[0]}:{state.target_addr[1]}" if state.target_addr else None,
                        "pinnedTarget": state.pinned_target,
                        "lastTailnetPeer": f"{state.last_tailnet_peer[0]}:{state.last_tailnet_peer[1]}" if state.last_tailnet_peer else None,
                        "lastNodeId": state.last_node_id,
                        "rxFromTailnet": state.rx_from_tailnet,
                        "txToSuperGateway": state.tx_to_sgw,
                        "rxFromSuperGateway": state.rx_from_sgw,
                        "txToTailnet": state.tx_to_tailnet,
                        "droppedNoTarget": state.dropped_no_target,
                        "lastProbeAt": state.last_probe_at,
                        "lastPacketAt": state.last_packet_at,
                    }
                self._send_json(200, payload)
                return

            self._send_json(404, {"error": "not_found"})

    return TailnetHelperHandler


def udp_relay_loop(udp_sock: socket.socket, state: BridgeState) -> None:
    udp_sock.settimeout(0.5)
    while not state.stop_event.is_set():
        try:
            data, src_addr = udp_sock.recvfrom(65535)
        except socket.timeout:
            continue
        except OSError:
            if state.stop_event.is_set():
                break
            continue

        src_ip, src_port = src_addr
        now_str = time.strftime("%Y-%m-%dT%H:%M:%S")

        with state.lock:
            target = state.target_addr
            is_from_sgw = (target is not None) and (src_ip == target[0]) and (not is_tailnet_ip(src_ip))

            if is_from_sgw:
                state.rx_from_sgw += 1
                state.last_packet_at = now_str
                peer = state.last_tailnet_peer
                if peer is not None:
                    try:
                        udp_sock.sendto(data, peer)
                        state.tx_to_tailnet += 1
                        log_msg(f"[UDPCL <- SGW] {len(data)}B {src_ip}:{src_port} -> {peer[0]}:{peer[1]}")
                    except OSError as exc:
                        log_msg(f"[UDPCL <- SGW] Send error to {peer}: {exc}")
                else:
                    log_msg(f"[UDPCL <- SGW] {len(data)}B from {src_ip}:{src_port} (no active Tailnet peer yet)")
            else:
                state.rx_from_tailnet += 1
                state.last_tailnet_peer = src_addr
                state.last_packet_at = now_str
                if target is not None:
                    try:
                        udp_sock.sendto(data, target)
                        state.tx_to_sgw += 1
                        log_msg(f"[UDPCL -> SGW] {len(data)}B {src_ip}:{src_port} -> {target[0]}:{target[1]}")
                    except OSError as exc:
                        log_msg(f"[UDPCL -> SGW] Send error to {target}: {exc}")
                else:
                    state.dropped_no_target += 1
                    log_msg(
                        f"[UDPCL WARN] {len(data)}B from {src_ip}:{src_port} dropped: "
                        f"SuperGateway target IP unknown yet (wait for /tailnet probe or pass --target)"
                    )


def main() -> int:
    parser = argparse.ArgumentParser(description="muON-DTN Android Termux Tailnet UDPCL Bridge")
    parser.add_argument("--listen-port", type=int, default=4556, help="UDPCL port exposed on Tailnet (default: 4556)")
    parser.add_argument("--helper-port", type=int, default=4559, help="HTTP helper port for SuperGateway (default: 4559)")
    parser.add_argument("--target", default=None, help="Optional static ESP32 SuperGateway IP on hotspot LAN")
    parser.add_argument("--target-port", type=int, default=4556, help="ESP32 SuperGateway UDPCL port (default: 4556)")
    parser.add_argument("--tailnet-probe-host", default="100.64.0.2", help="Tailnet peer IP used for route lookup (default: 100.64.0.2)")
    parser.add_argument(
        "--tailnet-whoami-url",
        default="http://100.64.0.2:30896/api/discovery/whoami",
        help="Backend whoami URL over Tailnet (default: http://100.64.0.2:30896/api/discovery/whoami)",
    )
    parser.add_argument("--tailnet-ip", default=None, help="Optional explicit Tailnet 100.64.x.y IP override")
    args = parser.parse_args()

    state = BridgeState(
        target_ip=args.target,
        target_port=args.target_port,
        listen_port=args.listen_port,
        whoami_url=args.tailnet_whoami_url,
        probe_host=args.tailnet_probe_host,
        static_tailnet_ip=args.tailnet_ip,
    )

    udp_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    udp_sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    udp_sock.bind(("0.0.0.0", args.listen_port))

    ThreadingHTTPServer.allow_reuse_address = True
    ThreadingHTTPServer.daemon_threads = True
    httpd = ThreadingHTTPServer(("0.0.0.0", args.helper_port), make_handler(state))

    detected = state.detect_tailnet_ip()
    log_msg("=== muON-DTN Android Termux Tailnet <-> UDPCL Bridge ===")
    log_msg(f"Tailnet IP detected : {detected if detected else 'NOT DETECTED YET (ensure Tailscale VPN is ON)'}")
    log_msg(f"HTTP Helper listening: http://0.0.0.0:{args.helper_port}/tailnet (health: /health)")
    log_msg(f"UDPCL Relay listening: 0.0.0.0:{args.listen_port}/udp -> {args.target or 'auto-learned from ESP32'}:{args.target_port}")

    def handle_sig(_signum, _frame):
        log_msg("Shutting down bridge...")
        state.stop_event.set()
        threading.Thread(target=httpd.shutdown, daemon=True).start()

    signal.signal(signal.SIGINT, handle_sig)
    signal.signal(signal.SIGTERM, handle_sig)

    relay_thread = threading.Thread(target=udp_relay_loop, args=(udp_sock, state), daemon=True)
    relay_thread.start()

    try:
        httpd.serve_forever(poll_interval=0.5)
    finally:
        state.stop_event.set()
        httpd.server_close()
        udp_sock.close()
        relay_thread.join(timeout=2.0)

    return 0


if __name__ == "__main__":
    sys.exit(main())
