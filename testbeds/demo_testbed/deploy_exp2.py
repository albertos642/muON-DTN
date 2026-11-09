import subprocess

script = """#!/bin/bash
set -e
SUPERGW_IP="${1:-10.1.73.57}"
cd "$(dirname "$0")"
echo "=== Avvio IONe Nodo 268500001 - Esperimento 2 (SuperGateway UDPCL) ==="
echo "SuperGateway IP: ${SUPERGW_IP}:4556"

export PATH=/usr/bin:/bin:/usr/local/bin:/home/alberto/ione-uartcl-cobs/.libs:$PATH
export LD_LIBRARY_PATH=/home/alberto/ione-uartcl-cobs/.libs:/usr/local/lib:$LD_LIBRARY_PATH

ionstop > /dev/null 2>&1 || true
killall -9 ionadmin bpadmin ipnadmin udpcli udpclo bpsink 2>/dev/null || true
sleep 1

cat << 'EOIONRC' > node_268500001.ionrc
1 268500001
s
a contact +0 +86400 268500001 268500001 1000000
a range   +0 +86400 268500001 268500001 0
a contact +0 +86400 268500001 268500004 1000000
a contact +0 +86400 268500004 268500001 1000000
a range   +0 +86400 268500001 268500004 0
a range   +0 +86400 268500004 268500001 0
a contact +0 +86400 268500004 268500002 1000
a contact +0 +86400 268500002 268500004 1000
a range   +0 +86400 268500004 268500002 0
a range   +0 +86400 268500002 268500004 0
m production 1000000
m consumption 1000000
EOIONRC

cat << EOBPRC > node_268500001.bprc
1
a scheme ipn 'ipnfw' 'ipnadminep'
a endpoint ipn:268500001.0 q
a endpoint ipn:268500001.1 q
a endpoint ipn:268500001.2 q
a protocol udp 1400 100
a induct udp 0.0.0.0:4558 udpcli
a outduct udp ${SUPERGW_IP}:4556 udpclo
s
EOBPRC

cat << EOIPNRC > node_268500001.ipnrc
a plan 268500004 udp/${SUPERGW_IP}:4556
a plan 268500002 udp/${SUPERGW_IP}:4556
EOIPNRC

ionadmin node_268500001.ionrc
bpadmin node_268500001.bprc
ipnadmin node_268500001.ipnrc

echo "=== IONe avviato con successo! ==="
echo "SuperGateway (268500004) & Node A (268500002) via UDPCL (${SUPERGW_IP}:4556)"
"""

p = subprocess.Popen(['ssh', '-p', '64246', 'alberto@zeraxa', 'cat > ~/demo_testbed_ione/exp2_supergateway/start_exp2.sh && chmod +x ~/demo_testbed_ione/exp2_supergateway/start_exp2.sh'], stdin=subprocess.PIPE)
p.communicate(input=script.encode('utf-8'))
print('Return code start_exp2:', p.returncode)
