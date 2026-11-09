#!/usr/bin/env bash
# ==============================================================================
# @file send_command_to_node_a.sh
# @brief Sends an actuation bundle to toggle Node A LED (ipn:268500002.2)
# ==============================================================================

CMD_PAYLOAD="${1:-TOGGLE_LED}"
TMP_CMD_FILE="/tmp/cmd_actuate.txt"

echo "${CMD_PAYLOAD}" > "${TMP_CMD_FILE}"

echo "[*] Transmitting command bundle from ipn:268500001.2 to Node A (ipn:268500002.2)..."
bpsendfile ipn:268500001.2 ipn:268500002.2 "${TMP_CMD_FILE}"

echo "[+] Command bundle submitted to IONe outduct. Node B will relay to Node A via LoRa."
