#!/usr/bin/env bash
# ==============================================================================
# @file start_gateway.sh
# @brief IONe-uartcl-cobs Startup Script for Node 268500001 (Linux Gateway).
#
# Interoperates with:
# - Node B: Adafruit Feather M0 LoRa Gateway (ipn:268500003) via UARTCL-COBS
# - Node A: Adafruit Feather M0 LoRa Sensor  (ipn:268500002) via LoRaCL
# ==============================================================================

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SERIAL_PORT="${1:-/dev/ttyACM0}"
BAUD_RATE="${2:-115200}"

echo "========================================================"
echo " Starting IONe Gateway Node 268500001                   "
echo " Target Serial Device: ${SERIAL_PORT} @ ${BAUD_RATE} bps"
echo " Topology: Linux PC (268500001) <-> Node B (268500003) <-> Node A (268500002)"
echo "========================================================"

if [ ! -e "${SERIAL_PORT}" ]; then
    echo "[!] Warning: Serial device ${SERIAL_PORT} not found."
    echo "    Verify connection or provide port name as argument:"
    echo "    Usage: ./start_gateway.sh [/dev/ttyACM0|/dev/ttyUSB0|/dev/serial/by-id/...] [115200]"
fi

# Stop any running ION instances
echo "[*] Cleaning up existing ION processes..."
ionstop 2>/dev/null || true
killm 2>/dev/null || true

# Prepare temporary working directory
mkdir -p /tmp/ion_demo_testbed
cd "${SCRIPT_DIR}"

TMP_BPRC="/tmp/ion_demo_testbed/node_268500001.bprc"
TMP_IPNRC="/tmp/ion_demo_testbed/node_268500001.ipnrc"
sed "s|/dev/ttyACM0:115200|${SERIAL_PORT}:${BAUD_RATE}|g" node_268500001.bprc > "${TMP_BPRC}"
sed "s|/dev/ttyACM0:115200|${SERIAL_PORT}:${BAUD_RATE}|g" node_268500001.ipnrc > "${TMP_IPNRC}"

echo "[1/3] Initializing ION SDR and Contact Plan..."
ionadmin node_268500001.ionrc

echo "[2/3] Initializing BPv7 Engine and UART-COBS CLA..."
bpadmin "${TMP_BPRC}"

echo "[3/3] Initializing IPN Routing Table..."
ipnadmin "${TMP_IPNRC}"

echo "========================================================"
echo "[+] IONe Node 268500001 successfully started!"
echo "    Induct & Outduct running on ${SERIAL_PORT}:${BAUD_RATE}"
echo "    Real-time log:        tail -f ${SCRIPT_DIR}/ion.log"
echo "    Receive telemetry:    ./listen_telemetry.sh"
echo "    Send command to A:    ./send_command_to_node_a.sh"
echo "    Stop gateway:         ./stop_gateway.sh"
echo "========================================================"
