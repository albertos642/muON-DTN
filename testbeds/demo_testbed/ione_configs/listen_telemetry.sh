#!/usr/bin/env bash
# ==============================================================================
# @file listen_telemetry.sh
# @brief Listens for incoming telemetry bundles from Node A (ipn:268500002.1)
# ==============================================================================

echo "[*] Starting BP sink listener on local endpoint ipn:268500001.1..."
echo "[*] Waiting for BME280 telemetry bundles forwarded by Node B..."
bpsink ipn:268500001.1
