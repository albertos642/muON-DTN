#!/usr/bin/env bash
# ==============================================================================
# @file stop_gateway.sh
# @brief Gracefully terminates IONe daemons and releases resources.
# ==============================================================================

echo "[*] Stopping IONe BPv7 Engine..."
bpstop 2>/dev/null || true

echo "[*] Stopping IONe Node Daemon..."
ionstop 2>/dev/null || true

echo "[*] Releasing IPC and SDR shared memory..."
killm 2>/dev/null || true

echo "[+] IONe Node 268500001 stopped cleanly."
