# muON-DTN Heterogeneous Testbed Experiment Reproduction Guide
## Interoperability: Adafruit Feather M0 (SAMD21 + SX1276) & Waveshare ESP32-S3 (LR1121)

### Reference Paper & Architectural Foundation
> **"Integrating LoRa nodes into global DTN networks"**  
> *Carlo Caini, Alberto Soncini, Samo Grasic (2026)*  
> Alma Mater Studiorum – University of Bologna  
> *Companion Guide for the Homogeneous Feather M0 Testbed:* [experiment.md](file:///d:/Programmazione/workspace_muON_refactoring/experiment.md)

---

## 1. System Topology & Heterogeneous Architecture

This guide provides end-to-end instructions to physically wire, compile, configure, and execute the **heterogeneous DTN experiment**. The testbed bridges two completely different microcontroller architectures (ARM Cortex-M0+ vs. Espressif Xtensa LX7 Dual-Core) and two distinct generations of Semtech LoRa transceivers (first-generation **SX1276** vs. third-generation **LR1121** with integrated TCXO and RF switch) across standard DTN overlays:

```text
+-------------------------------------------------------------------------------------------------------------+
|                                                DTN OVERLAY                                                  |
|                                                                                                             |
|  [ Node A (1.1) ]             <====== LoRaCL (868MHz) ======>  [ Node B (2.1) ]    <=== UARTCL-COBS ===>    [ PC (3.1) ]
|  Sensor Source & Actuator                                       DTN Gateway & Relay                          Linux PC IONe
|  Adafruit Feather M0 LoRa                                       Waveshare ESP32-S3                           PWG / IPNSIG
|  SAMD21G18A (Cortex-M0+)                                        ESP32-S3FH4R2 (Dual-Core)                    POSIX SDR / FS
|  Semtech SX1276 (RFM95W)                                        Semtech LR1121 + TCXO                        Telemetry Sink
+-------------------------------------------------------------------------------------------------------------+
```

### 1.1 Node Hardware & Role Profiles

| Node Profile | Role in Topology | Microcontroller & Clock | LoRa Transceiver Hardware | Physical Interfaces | Storage Subsystem | Operating System / Toolchain |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **Node A** (`ipn:1.1`, `ipn:1.2`) | Sensor Source & LED Actuator | Microchip ATSAMD21G18A (ARM Cortex-M0+ 32-bit @ 48 MHz) | Semtech SX1276 (RFM95W module, 868 MHz) | LoRa (Link 0: SX1276)<br>I2C Bus (BME280 + DS3231) | 4 KB Zero-Malloc Static RAM Pool (`RamStorage`) | FreeRTOS (Arduino Framework) |
| **Node B** (`ipn:2.1`, `ipn:2.2`) | DTN Relay & Protocol Gateway | Espressif ESP32-S3FH4R2 (Xtensa 32-bit Dual-Core LX7 @ 240 MHz) | Semtech **LR1121** (Sub-GHz HF + 32MHz TCXO + RTC6603SP RF switch) | LoRa (Link 0: LR1121)<br>UART0 (Link 1: 115200 baud) | 64 KB / 2 MB External PSRAM Pool (`RamStorage`) | **ESP-IDF v5.3+ (FreeRTOS SMP Dual-Core)** |
| **Node C** (`ipn:3.1`) | Operations Center / Telemetry Sink | Linux PC (x86_64 or Raspberry Pi 5) | None (Wired Serial Backhaul) | USB Serial CDC (`/dev/ttyACM0` or `/dev/ttyUSB0`) | POSIX File System / ION SDR Data Store | Native Linux POSIX (`ione-uartcl-cobs`) |

---

## 2. Hardware Wiring, Pinout & Hardware Caveats

### 2.1 Critical Hardware Caveats

#### Caveats for Node A (Adafruit Feather M0 LoRa)
1. **LoRa DIO0 Jumper (Mandatory)**:  
   On standard Adafruit Feather M0 LoRa boards, the SX1276 `DIO0` interrupt line is **not connected** to the microcontroller by default. You **must solder a jumper wire or solder bridge** between the `DIO0` pad and **GPIO Pin 3** on the bottom of the board. Without this jumper, packet reception interrupts will never trigger.
2. **LoRa Reset Line on Pin 4**:  
   Pin 4 is hardwired to the SX1276 LoRa `RESET` line. Do not attach any external sensors or actuators to Pin 4.

#### Caveats for Node B (Waveshare ESP32-S3-LR1121-HF)
1. **Asynchronous SPI Protocol & `RADIO_BUSY` Line (GPIO 41)**:  
   Unlike register-based modems (SX1276), the LR1121 operates on a command-response state machine. The MCU **must verify** that `RADIO_BUSY` (GPIO 41) is logic LOW before pulling `RADIO_CS` (GPIO 42) LOW, and must wait for `BUSY` to deassert after transmitting each command. Violating this timing causes command loss and radio freeze.
2. **Onboard 32 MHz TCXO Powering (`VTCXO` Pin 3)**:  
   The high-stability 32 MHz temperature-compensated crystal oscillator (`Y2`) is powered through the regulated `VTCXO` output of the LR1121. The driver must execute `SetTcxoMode(0x06, delay)` at boot to supply 3.0V. Without this command, the oscillator remains unpowered and the radio PLL fails to lock.
3. **RF Front-End Switch `RTC6603SP` (U4)**:  
   The antenna path is switched by an active RF switch controlled by the LR1121's `DIO5` and `DIO6` pins. The driver executes `SetDioRfSwitchConfig` to map Sub-GHz HF (868 MHz) to `DIO6=HIGH, DIO5=LOW` automatically during transmission and reception.
4. **Zero-Malloc PSRAM Storage Allocation**:  
   Node B configures `CONFIG_GGG_STORAGE_RAM_IN_PSRAM=y`. At startup, the storage block pool (64 KB to 2 MB) is allocated in the onboard Octal PSRAM via `heap_caps_malloc(..., MALLOC_CAP_SPIRAM)`. Once initialized, no dynamic allocation occurs at runtime, preserving strict Zero-Malloc determinism.

---

### 2.2 Node A Wiring Diagram (Sensor Source)
*Microcontroller: Adafruit Feather M0 LoRa (ATSAMD21G18A)*

```text
                  Adafruit Feather M0 LoRa
               +----------------------------+
               | [USB]                      |
               |                            |
  GND ---------| GND                     3V |--------- VCC (3.3V)
               |                            |          |
  Button ------| Pin 5                 Pin 21|-- (SCL) -+-- SCL (BME280 & DS3231)
  (to GND)     |                            |          |
               |                       Pin 20|-- (SDA) -+-- SDA (BME280 & DS3231)
  Builtin LED -| Pin 13                     |
               |                            |
               | DIO0 Pad (Underside)       |
               |    |                       |
               |    +---> Jumper to Pin 3   |
               +----------------------------+
```

| Component | Component Pin | Feather M0 Pin | Electrical Characteristic | Notes |
| :--- | :--- | :--- | :--- | :--- |
| **SX1276 LoRa** | DIO0 Pad | **Pin 3** | Digital Input (Interrupt) | **Mandatory solder bridge** on underside of board |
| **Pushbutton** | Leg 1 | **Pin 5** | Digital Input with Pullup | Configured with internal `INPUT_PULLUP`; pressed = GND |
| | Leg 2 | **GND** | Ground | Common system ground |
| **BME280 Sensor** | VCC | **3.3V (3V)** | Power Supply | 3.3V logic level |
| | GND | **GND** | Ground | Common ground |
| | SCL | **SCL (Pin 21)**| I2C Clock | Shared hardware Wire I2C bus (400 kHz) |
| | SDA | **SDA (Pin 20)**| I2C Data | Shared hardware Wire I2C data |
| | SDO | **GND** | Address Select | Selects standard I2C address `0x76` |
| **DS3231 RTC** | VCC | **3.3V (3V)** | Power Supply | Backup coin battery (CR1220) installed |
| | GND | **GND** | Ground | Common ground |
| | SCL | **SCL (Pin 21)**| I2C Clock | Shared hardware Wire I2C bus |
| | SDA | **SDA (Pin 20)**| I2C Data | Shared hardware Wire I2C bus (Address `0x68`) |
| **Builtin LED** | Anode | **Pin 13** | Digital Output | Built-in green LED (`LED_BUILTIN`), actuated on `ipn:1.2` |

---

### 2.3 Node B Pinout & Interface Mapping (Waveshare ESP32-S3-LR1121-HF)
*Microcontroller: Waveshare ESP32-S3-LR1121-HF (ESP32-S3FH4R2)*

All connections between the ESP32-S3 MCU, the Semtech LR1121 transceiver, the TCXO, and the RF switch are pre-routed on the PCB:

```text
       ESP32-S3 (MCU)                               Semtech LR1121
+---------------------------+                   +--------------------+
|  GPIO 42 (RADIO_CS)       | ----------------->| NSS (CS)           |
|  GPIO 40 (RADIO_CLK)      | ----------------->| SCK (CLK)          |
|  GPIO 45 (RADIO_MOSI)     | ----------------->| MOSI               |
|  GPIO 46 (RADIO_MISO)     | <-----------------| MISO               |
|  GPIO 39 (RADIO_RESET)    | ----------------->| NRESET             |
|  GPIO 41 (RADIO_BUSY)     | <-----------------| BUSY (Handshake)   |
|  GPIO 38 (RADIO_IRQ)      | <-----------------| DIO9 (IRQ)         |
+---------------------------+                   |                    |
|  GPIO 43 (UART0 TX)       | ----+             | VTCXO (Pin 3) -----> TCXO 32 MHz (Y2)
|  GPIO 44 (UART0 RX)       | <---+             | DIO5 / DIO6 -------> RF Switch RTC6603SP
+---------------------------+     |             +--------------------+
                                  |
                                  v
                     Linux PC USB (UARTCL-COBS @ 115200)
```

| Signal / Net | ESP32-S3 GPIO | LR1121 Transceiver Pin | Function / Direction | Configuration Detail |
| :--- | :--- | :--- | :--- | :--- |
| **RADIO_CS** | **GPIO 42** | NSS | Output (Manual GPIO) | Active LOW. Asserted only when `BUSY == 0` |
| **RADIO_CLK** | **GPIO 40** | SCK | Output (SPI2 Host) | 8 MHz SPI Mode 0 (CPOL=0, CPHA=0) |
| **RADIO_MOSI**| **GPIO 45** | MOSI | Output (SPI2 Host) | Master Out Slave In |
| **RADIO_MISO**| **GPIO 46** | MISO | Input (SPI2 Host) | Master In Slave Out |
| **RADIO_RESET**| **GPIO 39**| NRESET | Output (Manual GPIO) | Active LOW hardware reset pulse (10 ms) |
| **RADIO_BUSY**| **GPIO 41** | BUSY | Input (Manual GPIO) | Logic HIGH during command execution. Poll before CS |
| **RADIO_IRQ** | **GPIO 38** | DIO9 | Input (Interrupt ISR) | Rising edge (`GPIO_INTR_POSEDGE`) triggers `handleInterrupt()` |
| **VTCXO** | Internal | Pin 3 | Analog Power Out | 3.0V regulated output powering 32 MHz TCXO |
| **RF_SW_DIO5**| Internal | DIO5 | Control Out | Active LOW during 868 MHz Sub-GHz HF operations |
| **RF_SW_DIO6**| Internal | DIO6 | Control Out | Active HIGH during 868 MHz Sub-GHz HF operations |
| **UART0 TX** | **GPIO 43** | - | Output (UART0) | Dedicated binary COBS frame transmission to PC (115200 baud) |
| **UART0 RX** | **GPIO 44** | - | Input (UART0) | Dedicated binary COBS frame reception from PC (115200 baud) |

---

## 3. Dual-Core Multiprocessing Architecture (Node B)

Node B executes under **native ESP-IDF v5** on FreeRTOS SMP. Rather than competing for CPU time on a single core, tasks are pinned to dedicated physical silicon cores:

```text
       CPU Core 0 (Protocol & Storage)                 CPU Core 1 (Physical RF Link)
  +---------------------------------------+       +------------------------------------+
  |  SystemBusTask (Priorità 3, Alta)     |       |  ClmTickTask (Priorità 2 @ 100 Hz) |
  |  - Dispatching eventi O(1)            |       |  - Token bucket LoRaCL (10ms step) |
  |  - BundleAgent (BPA RFC 9171)         |       |  - Enforcing Duty Cycle ETSI 1%    |
  |  - CBOR Stream Serializer / Parser    |       |  - Handshake BUSY & Polling LR1121 |
  |  - Storage in blocco su PSRAM (2 MB)  |       |  - Timer ritrasmissione Block-ACK  |
  +---------------------------------------+       +------------------------------------+
                      \                               /
                       \===== SystemBus Event Queue =/
```

### Benefits of Core Segregation:
1. **Zero RF Jitter**: The physical LoRa layer on Core 1 executes time-critical CAD (Channel Activity Detection), LBT, and SPI transfers without being delayed by bundle generation, routing lookups, or storage writes on Core 0.
2. **Deterministic Duty Cycle Enforcement**: The ETSI 1% token bucket increments deterministically every 10 ms on Core 1.
3. **High Throughput Backhauling**: Full-duplex COBS decoding over UART streams data directly into PSRAM with zero memory fragmentation.

---

## 4. End-to-End Bidirectional Data Path Mechanics

### 4.1 Forward Telemetry Path (Node A $\to$ Node B $\to$ Node C PC IONe)
1. **Physical Trigger**: Operator presses the pushbutton on Node A (Pin 5).
2. **Integral Debounce**: `ButtonPlugin` on Node A samples Pin 5 every 5 ms. Upon validating 6 consecutive low samples, it publishes `GGG_EVT_APP_TRIGGER` (`0x0100`) to the `SystemBus`.
3. **Sampling**: `Bme280Plugin` triggers forced-mode sampling on the BME280 sensor and formats telemetry into standard JSON:
   ```json
   {"node":1,"t":23.4,"p":1012.8,"h":48.2}
   ```
4. **Bundle Generation**: `Bme280Plugin` calls `BundleAgent::sendLocalData()` with destination `ipn:3.1`, priority `1` (Normal), and lifetime `3600` s. The bundle is serialized via `CBORSerializer` into `RamStorage`, registered in `BundleMetadataTable`, and triggers `MUON_EVT_ROUTE_REQ`.
5. **LoRa Transmission (Link 0)**: `ConvergenceLayerManager` routes the bundle to `LoRaConvergenceLayer`. The SX1276 modem modulates the frame at 868.0 MHz (SF9, BW 250 kHz, CR 4/5, Preamble 8, Sync Word `0x12`).
6. **Heterogeneous Reception (Node B LR1121)**: Node B's LR1121 detects the preamble, validates header and CRC, raises `RADIO_IRQ` (GPIO 38). The ISR invokes `handleInterrupt()` on Core 1.
7. **Stream-to-Storage & Block-ACK**: `LoRaConvergenceLayer` on Node B reads the payload via SPI DMA into PSRAM storage (`RamStorage::writeDataAt`). It transmits a 2-byte Cumulative Block-ACK (`BDL_XFER_ACK`) back to Node A and publishes `MUON_EVT_RX_READY`.
8. **Inter-Core Dispatch**: `SystemBusTask` on Core 0 captures `MUON_EVT_RX_READY`. `StaticRoutingEngine` resolves destination `ipn:3.1` to Link 1 (UARTCL-COBS) and publishes `MUON_EVT_ROUTE_REQ`.
9. **COBS Streaming**: `UartCobsConvergenceLayer` streams the bundle from PSRAM through `EspUartStream`, computes CRC-16 CCITT-FALSE, applies Consistent Overhead Byte Stuffing, appends delimiter `0x00`, and transmits across GPIO 43 (UART0 TX).
10. **Delivery to IONe**: The `uartcl-cobs` CLA in Linux IONe unescapes the COBS frame, verifies CRC-16, ingests the RFC 9171 bundle into the ION SDR store, and delivers it to `bpsink` on `ipn:3.1`.

---

### 4.2 Reverse Command Actuation Path (PC IONe $\to$ Node B $\to$ Node A Actuator)
1. **Command Generation**: Operator on Linux PC issues a command bundle to toggle Node A's LED (`ipn:1.2`):
   ```bash
   bpsendfile ipn:3.1 ipn:1.2 command.txt
   ```
2. **Ingress at Node B**: `EspUartStream` receives the binary frame on GPIO 44 (UART0 RX). `UartCobsConvergenceLayer` decodes the packet on-the-fly directly into PSRAM storage, validates the CRC-16, and emits `MUON_EVT_RX_READY`.
3. **LoRa Forwarding**: `BundleAgent` inspects destination `ipn:1.2`. `StaticRoutingEngine` resolves Node 1 to Link 0 (`LoRaConvergenceLayer`). The LR1121 transmits the bundle over 868 MHz.
4. **Ingress at Node A**: Node A's SX1276 receives the LoRa frame into `RamStorage` and publishes `MUON_EVT_RX_READY`.
5. **Local Delivery**: Node A's `BundleAgent` matches destination `ipn:1.2` with local node number `1`. It publishes `MUON_EVT_BUNDLE_DELIVERED`.
6. **Actuation**: `LedActuatorPlugin` (Service ID 2) receives the event, toggles Pin 13 (`LED_BUILTIN`), and consumes the bundle from storage.

---

## 5. Compilation & Flashing Instructions (Zero-to-Hero)

### Prerequisites
1. **PlatformIO Core (CLI)** installed:
   ```bash
   python -m pip install -U platformio
   ```
2. **Git** installed and repository cloned.
3. Node A connected via USB (Micro-USB on Feather M0).
4. Node B connected via USB (USB Type-C on Waveshare ESP32-S3).

---

### 5.1 Flashing Node A: Adafruit Feather M0 LoRa
```bash
cd d:/Programmazione/workspace_muON_refactoring/muON-DTN

# 1. Apply Node A configuration profile
cp testbeds/heterogeneous_feather_esp32s3/node_a_feather_m0.config .config

# 2. Build and upload firmware via PlatformIO
pio run -e adafruit_feather_m0 --target upload
```

---

### 5.2 Flashing Node B: Waveshare ESP32-S3-LR1121-HF
```bash
cd d:/Programmazione/workspace_muON_refactoring/muON-DTN

# 1. Apply Node B ESP32-S3 configuration profile
cp testbeds/heterogeneous_feather_esp32s3/node_b_esp32s3_lr1121.config .config

# 2. Build and upload firmware using native ESP-IDF toolchain
pio run -e esp32s3_lr1121_espidf --target upload
```

> [!TIP]
> If PlatformIO prompts for flashing permissions on Windows, verify that the Silicon Labs / CH343 / Espressif USB-JTAG driver is correctly bound to a COM port in Device Manager.

---

## 6. Linux PC IONe Gateway Setup

### 6.1 Compilation and Installation of IONe
On the Linux PC (Ubuntu, Debian, or Raspberry Pi OS):
```bash
cd d:/Programmazione/workspace_muON_refactoring/ione-uartcl-cobs
git checkout uartcl-cobs

# Compile and install
./configure
make -j$(nproc)
sudo make install
sudo ldconfig
```

---

### 6.2 Persistent Serial Device Configuration (Solving Device Name Flapping)
To prevent USB port renaming (e.g., `/dev/ttyUSB0` changing to `/dev/ttyUSB1` after an MCU reset), use one of the following methods:

#### Method A: By-ID Symlink (Recommended - No root configuration needed)
Linux automatically maintains persistent symlinks based on USB serial numbers:
```bash
ls -l /dev/serial/by-id/
# Example output for ESP32-S3:
# usb-Espressif_USB_JTAG_serial_debug_unit_... -> ../../ttyACM0
# or usb-WCH.CN_USB_Single_Serial_... -> ../../ttyUSB0
```
Pass this path directly to the gateway startup script:
```bash
./start_gateway.sh /dev/serial/by-id/usb-Espressif* 115200
```

#### Method B: Custom `udev` Rule (`/dev/ttyNodeB`)
1. Create a permanent udev rule for the Espressif / WCH device:
   ```bash
   sudo bash -c 'cat <<EOF > /etc/udev/rules.d/99-muon-esp32s3.rules
   SUBSYSTEM=="tty", ATTRS{idVendor}=="303a", SYMLINK+="ttyNodeB", MODE="0666", GROUP="dialout"
   SUBSYSTEM=="tty", ATTRS{idVendor}=="1a86", SYMLINK+="ttyNodeB", MODE="0666", GROUP="dialout"
   EOF'
   ```
2. Reload udev rules:
   ```bash
   sudo udevadm control --reload-rules && sudo udevadm trigger
   ```
3. Verify persistent device creation:
   ```bash
   ls -l /dev/ttyNodeB
   # lrwxrwxrwx 1 root root 7 ... /dev/ttyNodeB -> ttyACM0
   ```
4. Ensure your Linux user belongs to the `dialout` group:
   ```bash
   sudo usermod -a -G dialout $USER
   ```

---

### 6.3 Launching the IONe Gateway
Pre-configured scripts are located in `muON-DTN/testbeds/heterogeneous_feather_esp32s3/ione_gateway/`:
```bash
cd d:/Programmazione/workspace_muON_refactoring/muON-DTN/testbeds/heterogeneous_feather_esp32s3/ione_gateway

# Make scripts executable
chmod +x *.sh

# Start IONe daemon bound to persistent Node B port
./start_gateway.sh /dev/ttyNodeB 115200
```

The gateway script automatically initializes:
- `node_gateway.ionconfig`: 20 MB SDR memory pool.
- `node_gateway.ionrc`: Node 3 initialization and clock synchronization.
- `node_gateway.ipnrc`: IPN routing tables.
- `node_gateway.bprc`: Starts the `uartcl-cobs` CLA on `/dev/ttyNodeB` at 115200 baud.

---

## 7. Step-by-Step Testbed Execution

### 7.1 Test 1: Forward Telemetry Flow (Node A $\to$ Node B $\to$ PC IONe)
1. On the Linux PC, open a terminal and launch the DTN telemetry sink on endpoint `ipn:3.1`:
   ```bash
   bpsink ipn:3.1
   ```
2. Press the pushbutton on **Node A** (connected to Pin 5).
3. **Expected Results**:
   - **Node A**: Pin 13 LED flashes briefly upon bundle generation and LoRa transmission.
   - **Node B (ESP32-S3 Serial Monitor)**:
     ```text
     [I] [LR1121] Packet received (Length: 58 bytes, RSSI: -68 dBm, SNR: +9.2 dB)
     [I] [LoRaCL] Out-of-order segment 0/1 committed to PSRAM storage handle 0x0201
     [I] [LoRaCL] Transmitted Cumulative Block-ACK (BDL_XFER_ACK) to Node 1
     [I] [BPA] Ingress bundle delivered to CLM for forwarding -> Link 1 (UARTCL)
     [I] [UARTCL] Streamed 58 bytes COBS frame to PC IONe
     ```
   - **Linux PC (`bpsink`)**: Outputs the received JSON payload:
     ```json
     {"node":1,"t":23.4,"p":1012.8,"h":48.2}
     ```

---

### 7.2 Test 2: Reverse Command Actuation Flow (PC IONe $\to$ Node B $\to$ Node A)
1. On the Linux PC, create a command payload:
   ```bash
   echo "TOGGLE" > cmd.txt
   ```
2. Transmit the bundle to Node A's LED actuator endpoint (`ipn:1.2`):
   ```bash
   bpsendfile ipn:3.1 ipn:1.2 cmd.txt
   ```
3. **Expected Results**:
   - **Node B**: Receives COBS frame over UART, validates CRC-16, forwards across LoRa Link 0 using the LR1121.
   - **Node A**: Pin 13 `LED_BUILTIN` turns **ON**.
4. Repeat the command:
   ```bash
   bpsendfile ipn:3.1 ipn:1.2 cmd.txt
   ```
   - **Node A**: Pin 13 `LED_BUILTIN` turns **OFF** (toggled).

---

### 7.3 Stopping the IONe Gateway
To gracefully shut down the IONe background daemons:
```bash
cd d:/Programmazione/workspace_muON_refactoring/muON-DTN/testbeds/heterogeneous_feather_esp32s3/ione_gateway
./stop_gateway.sh
```

---

## 8. Diagnostic & Troubleshooting Guide

| Symptom / Observation | Root Cause | Corrective Action |
| :--- | :--- | :--- |
| **LR1121 fails to transmit or receive (`waitOnBusy timeout`)** | `BUSY` line held HIGH due to unpowered TCXO | Ensure `CONFIG_MUON_LORA_LR1121_TCXO_ENABLED=y`. The 32 MHz TCXO must be initialized with 3.0V supply (`0x06`) before radio commands. |
| **Node A transmits, but Node B never receives** | Incompatible LoRa sync word or RF front-end switch | 1. Verify `CONFIG_MUON_LORA_SYNC_WORD=0x12` on both nodes.<br>2. Verify `SetDioRfSwitchConfig` sets `DIO6=HIGH, DIO5=LOW` for Sub-GHz HF 868 MHz. |
| **Node A never receives packets from Node B** | Missing `DIO0` hardware jumper on Feather M0 | Solder bridge between pad `DIO0` and `Pin 3` on the bottom of the Feather M0 board. |
| **COBS framing errors in IONe logs (`ion.log`)** | Baudrate mismatch or stray serial prints on UART0 | Ensure baudrate is exactly 115200. Debug logs on Node B must not contaminate UART0 if used for binary COBS framing. |
| **Permission denied on serial port in Linux** | User not in `dialout` group | Run `sudo usermod -a -G dialout $USER`, then log out and log back into Linux. |
| **ESP-IDF build fails: PSRAM symbol missing** | Missing PSRAM build flags in PlatformIO | Ensure `board_build.psram_type = opi` and `CONFIG_ESP32S3_SPIRAM_SUPPORT=y` in `sdkconfig.defaults`. |
| **ETSI duty cycle rejection on LoRaCL** | Transmission exceeds 1% hourly limit (36s) | Allow the token bucket to replenish (1 ms every 100 ms) or temporarily set `CONFIG_MUON_LORA_DUTY_CYCLE_ENABLED=n` in testing. |
