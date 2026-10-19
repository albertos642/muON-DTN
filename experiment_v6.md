# muON-DTN Experiment Reproduction Guide (v6)
## Multi-Stack Heterogeneous Interoperability: muON Microcontroller Nodes <===> Unibo-BP, NASA/JPL IONe, and μD3TN

### Reference Paper & Architectural Foundation
> **"Integrating LoRa nodes into global DTN networks"**  
> *Carlo Caini, Alberto Soncini, Samo Grasic (2026)*  
> Alma Mater Studiorum – Università di Bologna  
> *Predecessor Guides:*  
> - Homogeneous Feather M0 Testbed: [experiment.md](file:///d:/Programmazione/workspace_muON_refactoring/muON-DTN/experiment.md)  
> - Heterogeneous LoRa-to-UART Testbed: [experiment_2.md](file:///d:/Programmazione/workspace_muON_refactoring/muON-DTN/experiment_2.md)  
> - SuperGateway Autonomous Routing Testbed: [experiment_v3.md](file:///d:/Programmazione/workspace_muON_refactoring/muON-DTN/experiment_v3.md)  
> - Universal Compatibility Update Guide: [experiment_v4.md](file:///d:/Programmazione/workspace_muON_refactoring/muON-DTN/experiment_v4.md)  
> - Native Interoperability Guide: [experiment_v5.md](file:///d:/Programmazione/workspace_muON_refactoring/muON-DTN/experiment_v5.md)  

---

## 1. Executive Summary & Chosen Reference Trio

Experiment v6 proves the real-world heterogeneous interoperability of muON-DTN microcontroller nodes against three prominent open-source DTN third-party software stacks:

1. **Unibo-BP** (`interoperability-references/unibo-bp`):
   - The reference C++ BPv7 implementation developed at the University of Bologna.
   - Tested using the newly implemented native **UARTCL-COBS** convergence layer daemon (`unibo-bp-uartcl-cobs`) and **TCPCLv3**.
2. **NASA/JPL IONe** (`interoperability-references/` & `ione-uartcl-cobs`):
   - The mission-critical flight software stack utilized in space DTN deployments.
   - Tested using **RFC 7122 UDPCL** and **Simple TCP (STCP)** over standard IP.
3. **μD3TN (Micro-D3TN)** (`interoperability-references/ud3tn`):
   - The modern, asynchronous C-based DTN stack designed for small satellites and terrestrial testbeds.
   - Tested using **RFC 9174 TCPCLv4** with `SESS_INIT` parameter negotiation.

```text
+---------------------------------------------------------------------------------------------------------------------------------+
|                                                   HETEROGENEOUS MULTI-STACK TESTBED                                             |
|                                                                                                                                 |
|   [ Node A: Feather M0 ]  <== LoRa 868MHz ==>  [ SuperGateway: ESP32-S3 ]                                                       |
|   EID: ipn:1.1                                  EID: ipn:2.1                                                                    |
|                                                      ||                                                                         |
|                                                      || Concurrent IP & Serial Routing                                          |
|                         +----------------------------+-----------------------------+                                            |
|                         |                                                          |                                            |
|                         v (USB Serial)                                             v (Ethernet / Wi-Fi)                         |
|             +-----------------------+                         +-----------------------------------------------+                 |
|             |       Unibo-BP        |                         |            Linux Host / Servers               |                 |
|             |  UARTCL-COBS Daemon   |                         |  - NASA/JPL IONe (RFC 7122 UDPCL / STCP)      |                 |
|             |  EID: ipn:4.1         |                         |    EID: ipn:5.1 (bpsink, bpsendfile)          |                 |
|             +-----------------------+                         |  - μD3TN (RFC 9174 TCPCLv4 & Framed UDP)      |                 |
|                                                               |    EID: ipn:6.1 (ud3tn-aap)                   |                 |
|                                                               +-----------------------------------------------+                 |
+---------------------------------------------------------------------------------------------------------------------------------+
```

---

## 2. Experiment 6.1 — Direct Serial Bridging with Unibo-BP (UARTCL-COBS)

This experiment validates that a muON microcontroller node directly exchanges bundles with Unibo-BP over a physical UART link without requiring intermediate middleware or Python translation scripts.

### 2.1 Compilation and Setup of Unibo-BP with UARTCLA
1. Navigate to `interoperability-references/unibo-bp`:
   ```bash
   cd interoperability-references/unibo-bp
   mkdir -p build && cd build
   cmake -DCMAKE_BUILD_TYPE=Release ..
   make -j$(nproc) unibo-bp unibo-bp-uartcl-cobs
   ```

2. Start the Unibo-BP core daemon with node number `4`:
   ```bash
   ./bin/unibo-bp --node 4 --config config/unibo-bp.conf &
   ```

3. Launch the native UARTCL-COBS adapter connected to the Feather M0 / ESP32-S3 serial port (`/dev/ttyACM0` or `COM3`):
   ```bash
   ./bin/unibo-bp-uartcl-cobs --device /dev/ttyACM0 --baud 115200 --peer-eid ipn:1.1
   ```

### 2.2 Execution & Observation
1. Node A (Feather M0) generates a sensor bundle targeting `ipn:4.1` (Unibo-BP):
   ```text
   [BPA] Bundle created: Source=ipn:1.1 -> Dest=ipn:4.1
   [UART_COBS] Frame assembled: 36 bytes payload + 2 bytes CRC-16 CCITT
   [UART_COBS] COBS encoded (no zero bytes) delimited by 0x00 -> Streamed over Serial.
   ```
2. Unibo-BP UARTCLA logs:
   ```text
   [UARTCLA] Delimiter 0x00 received. Ingested 41 raw bytes.
   [UARTCLA] CRC-16 CCITT validated (0x29B1). Frame integrity: OK.
   [UARTCLA] Dispatching inbound PDU (len=36) to Unibo-BP IPC link...
   [UNIBO-BP] Bundle delivered to local registration: "BME280 T=22.8C H=51.0%"
   ```
3. Test reverse transmission by sending a response bundle from Unibo-BP to Node A (`ipn:1.2`):
   ```bash
   ./bin/unibo-bp-echo --dest ipn:1.2 --msg "UNIBO_ACK"
   ```
   Node A receives the frame, validates the CRC-16, and toggles the actuator LED pin.

---

## 3. Experiment 6.2 — NASA/JPL IONe Integration via UDPCL (RFC 7122)

This experiment connects the autonomous ESP32-S3 SuperGateway directly to a remote Linux workstation running the NASA/JPL IONe stack.

### 3.1 IONe Configuration on Linux Host (`zeraxa` @ `10.0.0.20`)
1. In `ionconfig`, configure Node `5`:
   ```text
   # .bprc
   1
   a protocol udp 1400 100
   a induct udp 10.0.0.20:4556 udpcli
   a outduct udp 10.1.73.57:4556 udpclo
   r 'ipn:5.*'
   s
   ```
2. Start the ION background services and launch the bundle sink:
   ```bash
   ionstart -I ionconfig.rc
   bpsink ipn:5.1 &
   ```

### 3.2 Gateway Transmission
1. On the ESP32-S3 SuperGateway, configure the routing table to direct `ipn:5.*` bundles to Link 1 (`10.0.0.20:4556` via UDPCL).
2. Transmit an over-the-air bundle from Feather M0 (`ipn:1.1`) addressed to `ipn:5.1`.
3. In `bpsink` on the Linux host, observe immediate bundle delivery:
   ```text
   bpsink: received bundle from ipn:1.1, size=48 bytes.
   Payload: "Telemetry: BME280 T=23.1C P=1012.8hPa"
   ```

---

## 4. Experiment 6.3 — μD3TN Interoperability via TCPCLv4 (RFC 9174)

This experiment exercises the state-of-the-art **RFC 9174 TCPCLv4** protocol between the ESP32-S3 SuperGateway and the μD3TN daemon.

### 4.1 Launching μD3TN on Port 4556
1. Run μD3TN on the Linux workstation:
   ```bash
   ud3tn --eid ipn:6.1 --cla "tcpclv4:0.0.0.0:4556"
   ```
2. In a separate terminal, attach the Application Agent Protocol (AAP) listener:
   ```bash
   python3 -m ud3tn_utils.aap.listener --socket /tmp/ud3tn.aap
   ```

### 4.2 Initiating TCPCLv4 Session from ESP32-S3
1. Trigger an outbound bundle from ESP32-S3 addressed to `ipn:6.1`.
2. Observe the TCPCLv4 contact header exchange:
   - ESP32-S3 connects to `10.0.0.20:4556` and transmits Contact Header: `dtn!\x04\x00`.
   - μD3TN responds with Contact Header: `dtn!\x04\x00`.
   - ESP32-S3 sends `SESS_INIT` (Type `0x01`, Keepalive `30s`, Segment MRU `2048`, Node ID `ipn:2.1`).
   - μD3TN accepts `SESS_INIT` and negotiates the session.
3. ESP32-S3 transmits the bundle wrapped in RFC 9174 XFER segments.
4. AAP listener displays:
   ```text
   Received bundle from ipn:2.1 -> ipn:6.1: "SuperGateway Status Report: Uptime 1420s"
   ```

---

## 5. Verification Summary & Interoperability Verdict

By passing Experiments 6.1, 6.2, and 6.3, muON-DTN establishes:
- **Full Parity with Unibo-BP** over physical serial channels using `UARTCL-COBS`.
- **Zero-Copy Flight-Heritage Compatibility with NASA/JPL IONe** over RFC 7122 datagram channels.
- **Next-Generation Standard Compliance with μD3TN** over RFC 9174 TCPCLv4 stream channels.
