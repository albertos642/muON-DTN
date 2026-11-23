#!/usr/bin/env bash
set -euo pipefail

SESSION_NAME="muon-udpcl-bridge"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BRIDGE_PY="${SCRIPT_DIR}/tailnet_udpcl_bridge.py"

NO_TMUX=0
DETACH_ONLY=0
RESTART_SESSION=0
PASS_ARGS=()

for arg in "$@"; do
  case "$arg" in
    --no-tmux)
      NO_TMUX=1
      ;;
    --detach)
      DETACH_ONLY=1
      ;;
    --restart)
      RESTART_SESSION=1
      ;;
    *)
      PASS_ARGS+=("$arg")
      ;;
  esac
done

if ! command -v python3 >/dev/null 2>&1; then
  echo "[ERRORE] python3 non trovato. Su Termux installalo con: pkg install python" >&2
  exit 1
fi

if [[ ! -f "${BRIDGE_PY}" ]]; then
  echo "[ERRORE] Script bridge non trovato: ${BRIDGE_PY}" >&2
  exit 1
fi

if command -v termux-wake-lock >/dev/null 2>&1; then
  termux-wake-lock || true
  echo "[INFO] Termux wake-lock acquisito per evitare sospensioni Android."
fi

if [[ "${NO_TMUX}" -eq 1 ]] || ! command -v tmux >/dev/null 2>&1; then
  if [[ "${NO_TMUX}" -eq 0 ]]; then
    echo "[INFO] tmux non trovato (installabile con: pkg install tmux). Avvio in foreground..."
  fi
  cleanup() {
    if command -v termux-wake-unlock >/dev/null 2>&1; then
      termux-wake-unlock || true
    fi
  }
  trap cleanup EXIT
  exec python3 "${BRIDGE_PY}" "${PASS_ARGS[@]}"
fi

if [[ "${RESTART_SESSION}" -eq 1 ]] && tmux has-session -t "${SESSION_NAME}" 2>/dev/null; then
  echo "[INFO] Arresto sessione tmux esistente '${SESSION_NAME}'..."
  tmux kill-session -t "${SESSION_NAME}"
fi

if tmux has-session -t "${SESSION_NAME}" 2>/dev/null; then
  echo "[INFO] La sessione tmux '${SESSION_NAME}' e' gia' in esecuzione."
else
  CMD="python3 \"${BRIDGE_PY}\""
  for a in "${PASS_ARGS[@]}"; do
    CMD="${CMD} $(printf '%q' "$a")"
  done
  tmux new-session -d -s "${SESSION_NAME}" "${CMD}"
  echo "[OK] Avviata sessione tmux '${SESSION_NAME}' in background."
fi

echo "  - Per ricollegarti ai log : tmux attach -t ${SESSION_NAME}"
echo "  - Per staccarti lasciando attivo: Ctrl+B poi premi D"
echo "  - Per fermare il bridge  : tmux kill-session -t ${SESSION_NAME}"

if [[ "${DETACH_ONLY}" -eq 0 ]]; then
  exec tmux attach -t "${SESSION_NAME}"
fi
