# muON-DTN Feature Availability & Hardware Platform Matrix
## Architectural Roadmap, Hardware Budgets, and Per-Platform Requirements

### Reference Paper & System Ground Truth
> **"Integrating LoRa nodes into global DTN networks"**  
> *Carlo Caini, Alberto Soncini, Samo Grasic (2026)*  
> Alma Mater Studiorum – Università di Bologna  
> *Architectural Specification*: [muON_Master_Blueprint.md](file:///d:/Programmazione/workspace_muON_refactoring/Specs/muON_Master_Blueprint.md)

---

## 1. Executive Summary & Purpose

This document provides an exhaustive, granular inventory of all protocol features, convergence layers, security engines, storage backends, and tooling across supported and candidate hardware platforms for **muON-DTN**.

The fundamental design tenet of muON-DTN is **deterministic zero-dynamic-allocation (Zero-Malloc)** on microcontroller architectures, while allowing scalable feature enrichment on higher-end SoC gateways and native POSIX systems. 

Where a target platform possesses the physical capabilities (CPU cycles, RAM, hardware peripherals) to host a given feature, but the project currently lacks the driver, binding, or runtime integration, that feature is strictly cataloged with an explicit **`[TODO]`** tag along with its implementation prerequisites.

---

## 2. Global Hardware Platform Matrix

| Category / Component | Feature Description | Adafruit Feather M0 (SAMD21G18A) | Waveshare ESP32-S3-LR1121 | POSIX / Windows Native | Nordic nRF52840 (Candidate) | RP2040 / Pico W (Candidate) |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: |
| **Compute Profile** | Architecture & CPU Clock | Cortex-M0+ @ 48 MHz | Xtensa Dual-Core LX7 @ 240 MHz | x86_64 / ARM64 @ GHz | Cortex-M4F @ 64 MHz | Dual Cortex-M0+ @ 133 MHz |
| | Primary RAM / SRAM | 32 KB | 512 KB SRAM + 2 MB PSRAM | Unlimited (GBs) | 256 KB SRAM | 264 KB SRAM |
| | Non-Volatile Storage | 256 KB Flash | 4 MB Quad SPI Flash | Unlimited (Filesystem) | 1 MB Flash | 2-16 MB QSPI Flash |
| **BPA Core Engine** | In-stream CBOR Serializer | **Supported** | **Supported** | **Supported** | `[TODO: Port]` | `[TODO: Port]` |
| | Zero-Malloc Ring Buffer | **Supported** | **Supported** | **Supported** | `[TODO: Port]` | `[TODO: Port]` |
| | O(1) Metadata & Custody Table | **Supported** | **Supported** | **Supported** | `[TODO: Port]` | `[TODO: Port]` |
| | Bundle Age Extension (RFC 9171) | **Supported** (DS3231) | **Supported** (RTC/SNTP) | **Supported** (POSIX Clock) | `[TODO: Port]` | `[TODO: Port]` |
| **Storage Backends** | Internal RAM Block Storage | **Supported** | **Supported** | **Supported** | `[TODO: Port]` | `[TODO: Port]` |
| | External PSRAM Pool | *N/A (No PSRAM)* | **Supported** (2 MB DMA) | *N/A (Uses Heap/FS)* | *N/A* | `[TODO: PSRAM on RP2350]` |
| | SPI NOR Flash (Winbond W25Qxx) | **Supported** | `[TODO: SPI Flash driver]` | *N/A (Mocked)* | `[TODO: QSPI Driver]` | `[TODO: Flash Partition]` |
| | Persistent Filesystem / SQLite | *N/A (RAM/Flash only)* | `[TODO: LittleFS partition]` | `[TODO: SQLite storage]`| *N/A* | `[TODO: LittleFS]` |
| **LoRa Convergence Layer** | Semtech SX1276 (RFM95W) | **Supported** (868 MHz) | *N/A (Uses LR1121)* | *N/A (Simulation only)* | `[TODO: SPI wiring]` | `[TODO: SPI wiring]` |
| | Semtech LR1121 Multi-Band | *N/A (No LR1121)* | **Supported** (Sub-GHz) | *N/A (Simulation only)* | `[TODO: SPI driver]` | `[TODO: SPI driver]` |
| | 1% Duty Cycle Token Bucket | **Supported** | **Supported** | *N/A* | `[TODO: Port]` | `[TODO: Port]` |
| | Stop-and-Wait ACK Protocol | **Supported** | **Supported** | **Supported** (Unit Test) | `[TODO: Port]` | `[TODO: Port]` |
| | LR-FHSS Satellite Modulation | *N/A (SX1276 cannot)* | `[TODO: Enable in LR1121]` | *N/A* | *N/A* | *N/A* |
| **Serial Convergence Layer**| UARTCL-COBS with CRC-16 CCITT | **Supported** | **Supported** | **Supported** (Host/Pipe) | `[TODO: UART DMA driver]`| `[TODO: PIO UART driver]`|
| | Unibo-BP UARTCLA Parity | **Supported** | **Supported** | **Supported** | `[TODO: IPC Bridge]` | `[TODO: IPC Bridge]` |
| | Hardware Flow Control (RTS/CTS)| *N/A (3-wire UART)* | `[TODO: GPIO RTS/CTS]` | **Supported** | `[TODO: Enable RTS/CTS]`| `[TODO: Enable RTS/CTS]`|
| **IP Convergence Layers** | UDPCL RFC 7122 (Raw BPv7) | *N/A (No MAC/PHY)* | **Supported** (Wi-Fi LwIP)| **Supported** (Sockets) | *N/A (No Wi-Fi)* | `[TODO: CYW43439 LwIP]` |
| | UDPCL Draft-04 (Framed UDP) | *N/A (No MAC/PHY)* | **Supported** (Wi-Fi LwIP)| **Supported** (Sockets) | *N/A (No Wi-Fi)* | `[TODO: CYW43439 LwIP]` |
| | UDPCL Auto-Peer Discovery | *N/A (No MAC/PHY)* | **Supported** | **Supported** | *N/A* | `[TODO: CYW43439 LwIP]` |
| | TCPCLv4 (RFC 9174) + SESS_INIT | *N/A (No MAC/PHY)* | **Supported** (Wi-Fi LwIP)| **Supported** (Sockets) | *N/A (No Wi-Fi)* | `[TODO: CYW43439 LwIP]` |
| | TCPCLv3 (RFC 7242 SDNV) | *N/A (No MAC/PHY)* | **Supported** (Wi-Fi LwIP)| **Supported** (Sockets) | *N/A (No Wi-Fi)* | `[TODO: CYW43439 LwIP]` |
| | Minimal TCP (mTCPCL / STCP) | *N/A (No MAC/PHY)* | **Supported** (Wi-Fi LwIP)| **Supported** (Sockets) | *N/A (No Wi-Fi)* | `[TODO: CYW43439 LwIP]` |
| | Stream Dialect Autonegotiation | *N/A (No MAC/PHY)* | **Supported** | **Supported** | *N/A* | `[TODO: CYW43439 LwIP]` |
| | Ethernet (W5500 / ENC28J60) | `[TODO: SPI Ethernet]` | `[TODO: SPI Ethernet]` | **Supported** (Native NIC) | `[TODO: SPI Ethernet]` | `[TODO: SPI Ethernet]` |
| **Security Extensions** | TLS 1.3 RFC 9174 Upgrade | *N/A (RAM < 32 KB)* | `[TODO: mbedTLS backend]` | **Supported** (OpenSSL) | `[TODO: CryptoCell-310]` | `[TODO: mbedTLS]` |
| | Mutual TLS (mTLS) Auth | *N/A (RAM < 32 KB)* | `[TODO: mbedTLS client]`| **Supported** (OpenSSL) | `[TODO: mbedTLS]` | `[TODO: mbedTLS]` |
| | DTLS Datagram Security | *N/A (RAM < 32 KB)* | `[TODO: mbedTLS DTLS]` | **Supported** (OpenSSL) | `[TODO: mbedTLS]` | `[TODO: mbedTLS]` |
| | BPSec (RFC 9172) BIB / BCB | `[TODO: ChaCha20-Poly1305]`| `[TODO: Hardware AES/SHA]`| `[TODO: OpenSSL EVP]` | `[TODO: CryptoCell-310]` | `[TODO: Hardware SHA]` |
| **Alternative Radio CLs** | Bluetooth Low Energy (BLECL) | *N/A (No Radio)* | `[TODO: NimBLE GATT CL]` | `[TODO: BlueZ socket]` | `[TODO: SoftDevice BLE]` | `[TODO: CYW43439 BLE]` |
| | Wi-Fi Direct / ESP-NOW CL | *N/A (No Wi-Fi)* | `[TODO: ESP-NOW CL]` | *N/A* | *N/A* | *N/A* |
| | 802.15.4 (Thread / Zigbee CL) | *N/A (No Radio)* | *N/A (ESP32-S3 has no 15.4)*| *N/A* | `[TODO: IEEE 802.15.4 CL]`| *N/A* |
| **Application Layer** | Unified API C Interface | `[TODO: Minimal C wrapper]`| `[TODO: FreeRTOS binding]`| **Supported** (POSIX/Win) | `[TODO: Minimal wrapper]`| `[TODO: Minimal wrapper]`|
| | muon-chat (matching dtnchat) | `[TODO: Serial CLI chat]` | `[TODO: Telnet/Web chat]` | **Supported** (CLI tool) | `[TODO: Serial CLI chat]`| `[TODO: Serial CLI chat]`|
| | muon-perf (matching dtnperf) | `[TODO: LoRa perf sink]` | **Supported** (Network) | **Supported** (CLI tool) | `[TODO: LoRa perf sink]` | `[TODO: Perf sink]` |
| | Standalone Router Daemon CLI | *N/A (Embedded firmware)*| *N/A (Firmware)* | **Supported** (`muon_node`)| *N/A (Firmware)* | *N/A (Firmware)* |

---

## 3. Platform-by-Platform Technical Specifications & TODO Backlog

### 3.1 Adafruit Feather M0 LoRa (Microchip SAMD21G18A)

```text
+----------------------------------------------------------------------------+
| SAMD21G18A Cortex-M0+ (48 MHz, 32 KB RAM, 256 KB Flash)                    |
| - Storage: Internal RAM / External SPI NOR Flash (Winbond W25Qxx)          |
| - RF: Semtech SX1276 RFM95W @ 868.1 MHz                                    |
| - Bus: Shared I2C (BME280 Telemetry, SSD1306 Display, DS3231 RTC)         |
+----------------------------------------------------------------------------+
```

#### Memory Footprint Budget
* **Flash Budget**: 256 KB total.
  * FreeRTOS Kernel & CMSIS Core: ~22 KB
  * GGG System Bus, Storage Abstraction, Hal Drivers: ~18 KB
  * muON BPA, CBOR Serializer, O(1) Tables: ~36 KB
  * RadioLib & SX1276 LoRa Driver: ~28 KB
  * I2C Plugins (BME280, SSD1306, DS3231): ~16 KB
  * *Available Headroom*: ~136 KB
* **SRAM Budget**: 32 KB total.
  * FreeRTOS System Heap / Task Stacks: 14 KB
  * RAM Storage Pool: 12 KB (Allocated strictly once at boot)
  * System Events & Static Tables: 4 KB
  * *Static Margin*: ~2 KB

#### Supported Features
1. **Zero-Malloc LoRa Convergence Layer**:
   - Transmits and receives bundles segmented over-the-air using the bitwise polymorphic header format.
   - Enforces European ETSI 1% duty cycle (36s/hr token bucket).
   - In-place stream reassembly directly into static storage handles.
2. **UARTCL-COBS Convergence Layer**:
   - Delivers packets to PC/Linux host running NASA/JPL IONe or Unibo-BP via USB Serial.
   - Consistent Overhead Byte Stuffing (COBS) eliminating `0x00` frame delimiters.
   - CRC-16 CCITT validation with atomic rollback on corruption.
3. **Hardware Sensor & Actuation Plugins**:
   - `sensor_bme280`: Periodic telemetry collection (temperature, humidity, pressure).
   - `oled_display`: Real-time OLED display of bundle counts, RSSI, SNR, and node status.
   - `rtc_ds3231`: Hardware millisecond-accurate timestamping for DTN bundle creation timestamps and Age extension.
   - `led_actuator`: Remote downlink bundle actuation (LED blinking/toggling).

#### TODO Backlog for Feather M0
* `[TODO: FEATHER-01]` **Hardware Sleep & Tickless Idle**: Implement FreeRTOS tickless idle (`vPortSuppressTicksAndSleep`) using the SAMD21 low-power standby mode and RTC periodic interrupt timer, reducing idle current from 15 mA to < 50 µA.
* `[TODO: FEATHER-02]` **SPI Ethernet Expansion (WIZnet W5500)**: Implement a lightweight W5500 SPI driver adapter for CLM, allowing Feather M0 nodes equipped with an Ethernet FeatherWing to run UDPCL and Minimal TCP without requiring on-chip Wi-Fi.
* `[TODO: FEATHER-03]` **Micro-BPSec (RFC 9172) with ChaCha20-Poly1305**: The SAMD21 lacks hardware crypto and cannot afford the memory overhead of TLS/X.509 cert chains. Implement an in-place ChaCha20-Poly1305 / AES-CCM bundle payload authentication block (BIB) using a pre-shared key (PSK).
* `[TODO: FEATHER-04]` **Serial CLI Chat Tool**: Adapt `muon-chat` into a minimal interactive serial shell running directly over the USB COM port on SAMD21.

---

### 3.2 Waveshare ESP32-S3-LR1121 (ESP32-S3FH4R2)

```text
+----------------------------------------------------------------------------+
| ESP32-S3FH4R2 Xtensa Dual-Core LX7 (240 MHz, 512 KB SRAM, 2 MB PSRAM)      |
| - Radio: Semtech LR1121 (Sub-GHz 868 MHz + 2.4 GHz ISM + LR-FHSS)          |
| - IP: 2.4 GHz 802.11 b/g/n Wi-Fi + LwIP Dual-Stack IPv4/IPv6               |
| - Hardware Acceleration: AES-128/256, SHA-2, RSA-4096, ECC, RNG           |
+----------------------------------------------------------------------------+
```

#### Memory Footprint Budget
* **Flash Budget**: 4 MB SPI Flash (app partition: 2 MB, storage: 1.5 MB, NVS: 512 KB).
* **RAM / PSRAM Budget**:
  * 512 KB Internal SRAM: System tasks, Wi-Fi MAC DMA buffers, FreeRTOS kernel.
  * 2 MB External Quad PSRAM: Dedicated zero-malloc storage pool (`RamStorage`) capable of buffering thousands of bundles simultaneously without heap fragmentation.

#### Supported Features
1. **Autonomous SuperGateway Multi-Link Routing**:
   - Bridges Sub-GHz LoRa (LR1121 @ 868 MHz) directly to standard IP networks.
   - Evaluates static/dynamic routing across Link 0 (LoRa), Link 1 (UDPCL), and Link 2 (TCPCL) concurrently.
2. **Dual-Core SMP FreeRTOS Architecture**:
   - Core 0: Dedicated to Wi-Fi MAC, interrupt service routines, and LwIP TCP/UDP stack.
   - Core 1: Dedicated to muON BPA state machine, LR1121 SPI polling, and storage transactions.
3. **UDP Convergence Layer (Dual-Dialect)**:
   - High-rate datagram streaming supporting RFC 7122 Raw BPv7 and IETF Draft-04 framed datagrams with auto-peer discovery.
4. **TCP Convergence Layer (Polymorphic Dialects)**:
   - Probing and session negotiation for RFC 9174 (TCPCLv4), RFC 7242 (TCPCLv3 SDNV), and mTCPCL / STCP.
5. **Wi-Fi Manager with Auto-Reconnect**:
   - Non-blocking station mode auto-connecting to designated laboratory AP / smartphone hotspots.

#### TODO Backlog for ESP32-S3
* `[TODO: ESP32S3-01]` **Hardware mbedTLS Backend Integration**: The native security layer (`lib/security/`) has been validated on OpenSSL. Implement the `mbedtls` wrapper within `TlsSocket.cpp` linking directly to ESP-IDF's hardware-accelerated AES/RSA engine to enable TLS 1.3 / mTLS on ESP32-S3 with negligible CPU overhead.
* `[TODO: ESP32S3-02]` **LR-FHSS Satellite Uplink Integration**: Enable Long Range Frequency Hopping Spread Spectrum (LR-FHSS) on the LR1121 transceiver to support direct-to-satellite (LEO constellation) DTN bundle uplinks over 868 MHz / 1.6 GHz / 2.4 GHz.
* `[TODO: ESP32S3-03]` **ESP-NOW Opportunistic Peer Discovery**: Implement an ad-hoc MAC-layer convergence layer using Espressif's ESP-NOW protocol, allowing multiple ESP32-S3 gateways to exchange bundles peer-to-peer at high speeds (up to 1 Mbps) without needing a central Wi-Fi Access Point.
* `[TODO: ESP32S3-04]` **Bluetooth Low Energy (BLECL)**: Implement a BLE convergence layer based on NimBLE, allowing smartphones and tablets to exchange bundles directly with the gateway over GATT or L2CAP.
* `[TODO: ESP32S3-05]` **LittleFS / Flash Storage Pool**: Provide an optional non-volatile partition on the on-board 4 MB SPI Flash using LittleFS, retaining bundles across complete power power-downs.

---

### 3.3 POSIX & Windows Native Platform (`native`)

```text
+----------------------------------------------------------------------------+
| Native POSIX / Windows Platform (x86_64 / ARM64, Linux, macOS, Windows)    |
| - Role: Developer workstation, high-rate DTN server, reference router      |
| - Runtime: Standalone C++17 binary (muon_node.exe / muon_node)             |
| - Security: OpenSSL 1.1.1 / 3.x with TLS 1.3, DTLS, and mTLS               |
| - API: Full Unibo Unified API (al_socket, al_bundle, dtnchat, dtnperf)     |
+----------------------------------------------------------------------------+
```

#### Supported Features
1. **Standalone Router Daemon & CLI (`muon_node`)**:
   - Executes as a system service or interactive command-line tool with rich CLI flags (`--eid`, `--tcp-port`, `--udp-port`, `--peer-tcp`, `--peer-udp`, `--tls`, `--mtls`, `--daemon`, `--send`, `--chat`, `--perf-server`, `--perf-client`).
2. **Universal Multi-Dialect Convergence Layers**:
   - Full autonegotiation engine for TCPCL (v4, v3, mTCP) and UDPCL (RFC 7122, Draft-04).
3. **Enterprise Cryptographic Security**:
   - TLS 1.3 session encryption, ALPN protocol negotiation (`tcpclv4`, `dtn`), and mandatory mTLS client certificate verification.
4. **Unified API & DTNsuite Tooling**:
   - Complete C-compatible registration and bundle dispatch API.
   - `muon-chat` for interactive peer-to-peer messaging.
   - `muon-perf` for microsecond-accurate bandwidth and packet loss measurement.
5. **Agnostic Testbed Suite (`run_universal_interop.py`)**:
   - Master test harness verifying complete multi-stack interoperability against 8 reference DTN stacks.

#### TODO Backlog for Native
* `[TODO: NATIVE-01]` **Contact Graph Routing (CGR) Engine**: Implement a dynamic CGR routing table parser adhering to CCSDS 734.3-B-1 (Schedule & Contact Plans), enabling deterministic predictive multi-hop forwarding.
* `[TODO: NATIVE-02]` **Persistent SQLite / RocksDB Storage Engine**: Add a pluggable database backend for `IStorage` capable of holding tens of gigabytes of bundles on disk with ACID crash recovery.
* `[TODO: NATIVE-03]` **TUN/TAP IP-Over-DTN Driver**: Implement a virtual network interface allowing standard IP applications (e.g. ping, SSH, HTTP) to tunnel transparently over muON-DTN overlays.

---

### 3.4 Candidate Future Microcontroller Platforms

#### Nordic Semiconductor nRF52840 (ARM Cortex-M4F)
* **Architecture**: Cortex-M4F @ 64 MHz, 256 KB RAM, 1 MB Flash.
* **Radios**: Multiprotocol 2.4 GHz transceiver (Bluetooth 5.0, IEEE 802.15.4, ANT).
* **Hardware Accelerators**: ARM TrustZone CryptoCell-310 (Hardware AES, SHA, ECC, RSA).
* `[TODO: NRF52-01]` **GGG HAL Driver for nRF5 SDK / Zephyr**: Port GPIO, SPI, and UART drivers to Nordic nRF52840.
* `[TODO: NRF52-02]` **IEEE 802.15.4 Convergence Layer (15.4-CL)**: Build a low-power mesh convergence layer utilizing raw 802.15.4 frames matching Thread/6LoWPAN MAC layers.
* `[TODO: NRF52-03]` **CryptoCell-310 Acceleration**: Bind the CryptoCell engine to muON's security layer for zero-cost AES-GCM bundle encryption.

#### Raspberry Pi RP2040 / RP2350 (Pico & Pico W)
* **Architecture**: Dual Cortex-M0+ / Cortex-M33 @ 133-150 MHz, 264-520 KB RAM, external QSPI Flash.
* **Radios (Pico W)**: Infineon CYW43439 (2.4 GHz 802.11 b/g/n Wi-Fi + Bluetooth 5.2).
* `[TODO: RP2040-01]` **Programmable I/O (PIO) Fast UART/Manchester CL**: Utilize the RP2040 state machine PIO blocks to decode and encode COBS frames and CRC-16 with zero CPU intervention.
* `[TODO: RP2040-02]` **CYW43439 Wi-Fi Integration for Pico W**: Port LwIP socket glue to enable UDPCL and TCPCL on the $6 Raspberry Pi Pico W.

---

## 4. Software Architectural Guidelines for Developers

When extending muON-DTN or porting to new platforms, developers MUST observe the following inviolable principles:
1. **Zero-Malloc on Microcontrollers**: Never use `malloc`, `free`, `new`, `delete`, or dynamic standard containers (`std::vector`, `std::string`) in the microcontroller runtime data path. Use static pools, `FixedVector`, and storage handles (`StorageHandle_t`).
2. **Kconfig Platform Gating**: All platform-dependent features must be wrapped in `Kconfig` options with accurate `depends on` statements ensuring firmware for memory-constrained chips cannot be misconfigured with heavyweight options.
3. **Clean Abstraction Interfaces**: Physical hardware peripherals must only be accessed through GGG HAL interfaces (`ISystemBus`, `IStorage`, `ISerialPort`, `ISocket`). Never call raw SDK functions inside BPA or CLM.
