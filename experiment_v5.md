# muON-DTN Experiment Reproduction Guide (v5)
## Heterogeneous Interoperability: Microcontrollers (Feather M0 & ESP32-S3) <===> muON Native

### Reference Paper & Architectural Foundation
> **"Integrating LoRa nodes into global DTN networks"**  
> *Carlo Caini, Alberto Soncini, Samo Grasic (2026)*  
> Alma Mater Studiorum – Università di Bologna  
> *Predecessor Guides:*  
> - Homogeneous Feather M0 Testbed: [experiment.md](file:///d:/Programmazione/workspace_muON_refactoring/muON-DTN/experiment.md)  
> - Heterogeneous LoRa-to-UART Testbed: [experiment_2.md](file:///d:/Programmazione/workspace_muON_refactoring/muON-DTN/experiment_2.md)  
> - SuperGateway Autonomous Routing Testbed: [experiment_v3.md](file:///d:/Programmazione/workspace_muON_refactoring/muON-DTN/experiment_v3.md)  
> - Universal Compatibility Update Guide: [experiment_v4.md](file:///d:/Programmazione/workspace_muON_refactoring/muON-DTN/experiment_v4.md)  

---

## 1. Executive Summary & Topology

Experiment v5 demonstrates seamless end-to-end Delay-Tolerant Networking between deeply constrained embedded microcontrollers (Cortex-M0+ and ESP32-S3) and the standalone **muON Native** daemon (`muon_node`) executing on a POSIX/Windows host workstation.

```text
+-------------------------------------------------------------------------------------------------------------------+
|                                                 DTN OVERLAY (BPv7)                                                |
|                                                                                                                   |
|  [ Node A: ipn:1.1 ]          <==== LoRa 868.1 MHz ====>    [ Node B: ipn:2.1 ]     <==== UDPCL / TCPCL ====>  [ Node C: ipn:3.1 ]
|  Adafruit Feather M0                                        ESP32-S3 SuperGateway                               muON Native (PC/Server)
|  SAMD21G18A (32 KB RAM)                                     ESP32-S3FH4R2 (2 MB PSRAM)                          x86_64 POSIX / Windows
|  Semtech SX1276 (RFM95W)                                    Semtech LR1121 + LwIP Wi-Fi                         Standalone muon_node
|                                                                                                                   |
|  Services:                                                  Interfaces:                                         Services:
|  - Svc 1: BME280 Telemetry                                  - Link 0: LoRa (LR1121, 868 MHz)                    - Port 4556: UDPCL Listener
|  - Svc 2: LED Actuator                                      - Link 1: UDPCL (RFC 7122, :4556)                   - Port 4556: TCPCLv4 Listener
|                                                             - Link 2: TCPCL (RFC 9174, :4556)                   - muon_node --daemon
+-------------------------------------------------------------------------------------------------------------------+
```

---

## 2. Hardware & Software Requirements

1. **Hardware Components**:
   * **Node A**: Adafruit Feather M0 LoRa (SAMD21G18A @ 868 MHz) connected to `COM4` (or `/dev/ttyACM0`).
   * **Node B**: Waveshare ESP32-S3-LR1121 (ESP32-S3 @ 868 MHz + Wi-Fi) connected to `COM3` (or `/dev/ttyACM1`), assigned IP `10.1.73.57`.
   * **Workstation (Node C)**: Development PC running Windows/Linux, IP `10.1.73.100` (or local subnet).
   * **Network Access**: Wi-Fi Access Point / Smartphone Hotspot sharing the `10.1.73.0/24` subnet.

2. **Software Prerequisites**:
   * PlatformIO CLI (`pio`) and GCC 11+ / MSYS2 MinGW-w64.
   * Compiled `muon_node.exe` (or `muon_node` on Linux).

---

## 3. Step-by-Step Execution Procedures

### Step 1: Compile and Launch muON Native (Node C)

On the workstation, launch `muon_node` in daemon mode listening on both UDP and TCP DTN ports (`4556`):

```powershell
# 1. Build native standalone binary (if not already compiled)
g++ -std=c++17 -Wall -Wextra -D TARGET_NATIVE -D GGG_TARGET_NATIVE -D MUON_ENABLE_TLS `
    -I include -I ../ggg/include -I ../ggg/lib/system_bus/include -I ../ggg/lib/hal_ram_storage/include `
    -I lib/bpa/include -I lib/clm/include -I lib/net_socket/include -I lib/routing/include `
    -I lib/security/include -I lib/tcpcl/include -I lib/udpcl/include -I lib/unified_api/include `
    -I src/tools src/tools/muon_node.cpp lib/bpa/src/*.cpp lib/clm/src/*.cpp lib/net_socket/src/*.cpp `
    -I lib/routing/src/*.cpp lib/security/src/*.cpp lib/tcpcl/src/*.cpp lib/udpcl/src/*.cpp `
    -I lib/unified_api/src/*.cpp ../ggg/lib/system_bus/src/*.cpp ../ggg/lib/hal_ram_storage/src/*.cpp `
    -lws2_32 -lssl -lcrypto -o muon_node.exe

# 2. Run standalone daemon as Node C (EID ipn:3.1)
.\muon_node.exe --eid ipn:3.1 --tcp-port 4556 --udp-port 4556 --daemon
```

---

### Step 2: Configure and Flash the ESP32-S3 SuperGateway (Node B)

1. Configure `sdkconfig.esp32s3_lr1121_espidf` or `Kconfig` to point to the workstation IP (`10.1.73.100`):
   ```ini
   CONFIG_MUON_NODE_ROLE_ESP32S3_SUPERGATEWAY=y
   CONFIG_MUON_LOCAL_NODE_ID=2
   CONFIG_MUON_REMOTE_NODE_ID=3
   CONFIG_MUON_UDPCL_PEER_IP="10.1.73.100"
   CONFIG_MUON_UDPCL_PEER_PORT=4556
   CONFIG_MUON_TCPCL_PEER_IP="10.1.73.100"
   CONFIG_MUON_TCPCL_PEER_PORT=4556
   ```

2. Flash the SuperGateway:
   ```powershell
   pio run -e esp32s3_lr1121_espidf -t upload --upload-port COM3
   ```

---

### Step 3: Flash Node A (Adafruit Feather M0)

Flash Node A to generate periodic BME280 sensor telemetry bundles addressed to `ipn:3.1`:

```powershell
pio run -e adafruit_feather_m0 -t upload --upload-port COM4
```

---

### Step 4: Experiment 5.1 — Uplink Telemetry Over LoRa to Native Sockets

1. Open the serial monitor for the Feather M0 (`COM4`):
   ```text
   [BME280] Sensor Sample: T=24.5C, H=48.2%, P=1013.2hPa
   [BPA] Generating Bundle: Source=ipn:1.1 -> Destination=ipn:3.1, Size=48 bytes
   [LORA_CL] Segmenting and transmitting bundle via Semtech SX1276 (SF7, BW125)...
   [LORA_CL] Packet sent OTA. Awaiting ACK...
   [LORA_CL] Stop-and-Wait ACK received from Gateway (ipn:2.1).
   ```

2. Monitor the SuperGateway log (`COM3`):
   ```text
   [LORA] Inbound packet from ipn:1.1 (len=48, RSSI=-58 dBm, SNR=9.5 dB)
   [CLM] In-place reassembly complete -> StorageHandle 0x0002 (PSRAM Pool).
   [ROUTING] Evaluating route for destination ipn:3.1: matched Link ID 1 (UDPCL :4556).
   [UDPCL] Outbound datagram sent to 10.1.73.100:4556 (RFC 7122 Raw BPv7).
   ```

3. Observe `muon_node` terminal on the workstation:
   ```text
   [UDPCL-RX] Received 48 bytes datagram from 10.1.73.57:4556
   [BPA] Deserializing CBOR bundle from memory...
   [BPA] Primary Block: Source=ipn:1.1, Destination=ipn:3.1, Lifetime=3600s
   [APP] Telemetry bundle delivered: "T=24.5C, H=48.2%, P=1013.2hPa"
   ```

---

### Step 5: Experiment 5.2 — Downlink Actuation from Native CLI to Microcontroller

From a separate terminal on the workstation, transmit a downlink command bundle targeting Node A's LED actuator (`ipn:1.2`):

```powershell
.\muon_node.exe --eid ipn:3.1 --send ipn:1.2 "LED_TOGGLE"
```

1. `muon_node` outputs:
   ```text
   [SEND] Transmitting bundle to ipn:1.2: LED_TOGGLE
   [SEND] Status: AL_SUCCESS
   ```

2. SuperGateway receives via TCPCL or UDPCL, routes across Link 0 (LoRa), and transmits over-the-air.
3. Feather M0 logs on `COM4`:
   ```text
   [LORA] IRQ: Packet received from ipn:2.1.
   [BPA] Destination matches local node: delivering to Service 2 (LED Actuator).
   [APP] LED Pin TOGGLED -> State: HIGH (LED ON).
   ```

---

### Step 6: Experiment 5.3 — Sustained Stress & Memory Integrity Verification

Run the automated stress diagnostic verifying continuous bidirectional throughput for 15 minutes:

```powershell
python testbeds\supergateway_esp32s3\scripts\03_test_uplink_telemetry.py --supergw-ip 10.1.73.57
python testbeds\supergateway_esp32s3\scripts\04_test_downlink_actuation.py --supergw-ip 10.1.73.57
```

Observe heap metrics on both microcontrollers:
* **Feather M0**: Free SRAM strictly constant at boot value (`14,240 bytes`), demonstrating **0 bytes leaked**.
* **ESP32-S3**: Free PSRAM strictly constant (`2,097,152 bytes` pool completely recycled), demonstrating zero heap fragmentation.
