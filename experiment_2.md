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
   Node B configures `CONFIG_GGG_STORAGE_RAM_IN_PSRAM=y`. At startup, the storage block pool (64 KB to 2 MB) is allocated in the onboard 2 MB Quad PSRAM (ESP32-S3FH4R2) via `heap_caps_malloc(..., MALLOC_CAP_SPIRAM)`. Once initialized, no dynamic allocation occurs at runtime, preserving strict Zero-Malloc determinism.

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
|  USB_SERIAL_JTAG (Native) | <================ | VTCXO (Pin 3) -----> TCXO 32 MHz (Y2)
|  (or GPIO 43/44 UART0)    |                   | DIO5 / DIO6 -------> RF Switch RTC6603SP
+---------------------------+                   +--------------------+
          ||
          v
Linux PC USB-C (UARTCL-COBS @ 115200 / native USB)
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
| **USB_SERIAL_JTAG**| **Native USB-C** | - | In/Out (CDC Serial) | **Default Testbed Transport**: Direct single USB-C cable to PC (`/dev/ttyACM0` / `COM3`) |
| **UART0 TX/RX** | **GPIO 43 / 44** | - | In/Out (Hardware UART0) | Optional alternative for external USB-UART dongle |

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
8. **Inter-Core Dispatch & Timestamp Harmonization**: `SystemBusTask` on Core 0 captures `MUON_EVT_RX_READY`. `BundleAgent` inspects the ingress bundle, harmonizes the relative sensor timestamp into an absolute RFC 9171 DTN epoch timestamp using the network time synchronized from Node C, and consults `StaticRoutingEngine`. The route resolves destination `ipn:3.1` to Link 1 (UARTCL-COBS) and publishes `MUON_EVT_ROUTE_REQ`.
9. **COBS Streaming**: `UartCobsConvergenceLayer` streams the bundle from PSRAM through `EspUsbSerialJtagStream` (native USB-C port) or `EspUartStream`, computes CRC-16 CCITT-FALSE, applies Consistent Overhead Byte Stuffing, appends delimiter `0x00`, and transmits across the serial link.
10. **Delivery to IONe**: The `uartcl-cobs` CLA in Linux IONe deframes the COBS packet, verifies CRC-16, ingests the RFC 9171 bundle into the ION SDR store, and delivers it to `bpsink` on `ipn:3.1`.

---

### 4.2 Reverse Command Actuation Path (PC IONe $\to$ Node B $\to$ Node A Actuator)
1. **Command Generation**: Operator on Linux PC issues a command bundle to toggle Node A's LED (`ipn:1.2`):
   ```bash
   bpsendfile ipn:3.1 ipn:1.2 command.txt
   ```
2. **Ingress at Node B**: `EspUsbSerialJtagStream` (or `EspUartStream`) receives the binary frame. `UartCobsConvergenceLayer` decodes the packet on-the-fly directly into PSRAM storage, validates the CRC-16, and emits `MUON_EVT_RX_READY`.
3. **LoRa Forwarding**: `BundleAgent` inspects destination `ipn:1.2`. `StaticRoutingEngine` resolves Node 1 to Link 0 (`LoRaConvergenceLayer`). The LR1121 transmits the bundle over 868 MHz.
4. **Ingress at Node A**: Node A's SX1276 receives the LoRa frame into `RamStorage` and publishes `MUON_EVT_RX_READY`.
5. **Local Delivery**: Node A's `BundleAgent` matches destination `ipn:1.2` with local node number `1`. It publishes `MUON_EVT_BUNDLE_DELIVERED`.
6. **Actuation**: `LedActuatorPlugin` (Service ID 2) receives the event, toggles Pin 13 (`LED_BUILTIN`), and consumes the bundle from storage.

---

## 5. Firmware Configuration & Compilation Guide

### 5.1 The Heterogeneous Dual-Profile Architecture
In a heterogeneous DTN deployment, each physical node runs distinct hardware drivers, communication link adapters, RTOS kernels, and peripheral roles from a single unified codebase:
* **Node A Profile (`.config.adafruit_feather_m0`)**: Configured for the ARM Cortex-M0+ ATSAMD21G18A on Arduino/FreeRTOS. Enables the SX1276 modem driver, I2C Wire bus for BME280 sensor and DS3231 RTC, button debouncing on Pin 5, LED actuation on Pin 13, and volatile Zero-Malloc RAM storage.
* **Node B Profile (`.config.esp32s3_lr1121_espidf`)**: Configured for the Espressif Xtensa Dual-Core LX7 under native ESP-IDF v5. Enables the third-generation Semtech LR1121 transceiver driver (SPI2 Host, 32 MHz TCXO power, active RF switch), UARTCL-COBS adapter on the native USB-C port, FreeRTOS SMP core pinning, and 2 MB Quad PSRAM storage.

Pre-tested, pristine baseline profiles are maintained in:
* [node_a_feather_m0.config](file:///d:/Programmazione/workspace_muON_refactoring/muON-DTN/testbeds/heterogeneous_feather_esp32s3/node_a_feather_m0.config)
* [node_b_esp32s3_lr1121.config](file:///d:/Programmazione/workspace_muON_refactoring/muON-DTN/testbeds/heterogeneous_feather_esp32s3/node_b_esp32s3_lr1121.config)

Before compiling any node, the corresponding profile must be activated as the working `.config` at the root of `muON-DTN`. When PlatformIO builds the project, the pre-build script `apply_kconfig.py` automatically parses `.config`, discovers the active modules, injects the necessary include paths (`CPPPATH`) and library dependencies (`LIB_DEPS`), and generates the C++ macro headers `include/autoconf.h`.

---

### 5.2 Interactive Terminal Configuration via `menuconfig`
The heterogeneous testbed supports two distinct levels of interactive menu configuration:

#### Level 1: Application & Protocol Stack Menu (`Kconfig`)
Used to configure muON-DTN routing, node EIDs, RF modulation, Convergence Layers, and application plugins across any target platform.

To launch the interactive Kconfig menu:
```bash
cd d:/Programmazione/workspace_muON_refactoring/muON-DTN

# Launch menuconfig via Python kconfiglib (cross-platform on Windows/Linux)
python -m menuconfig Kconfig

# Alternatively, launch via PlatformIO custom target:
pio run -e adafruit_feather_m0 -t menuconfig
```

##### Key Navigation & Menu Structure:
1. **`muON Application Settings`**:
   - `Target Node Role`: Choose between `Adafruit Feather M0 (Node A)` and `ESP32-S3 Dual-Core Gateway (Node B)`.
   - `Local Node ID`: Node number in the `ipn:` scheme (`1` for Node A, `2` for Node B).
   - `Remote Node ID`: Destination peer node (`2` for Node A, `1` for Node B).
2. **`muON Network Layer`**:
   - `Bundle Protocol Agent (BPA)`: Configure default bundle lifetime (e.g. `3600` s) and maximum active bundles.
   - `Static Routing Table`: Configure routing entries (e.g. Node 1 $\to$ Link 0 LoRa, Node 3 $\to$ Link 1 UART).
3. **`muON Convergence Layers`**:
   - `LoRa Convergence Layer (LoRaCL)`:
     - Modem Selection: Choose `Semtech SX1276` (Node A) or `Semtech LR1121` (Node B).
     - RF Parameters: Carrier Frequency (`868.0` MHz), Spreading Factor (`SF9`), Bandwidth (`250` kHz), Coding Rate (`4/5`), Sync Word (`0x12`), TX Power (`14` dBm).
     - Transceiver Hardware Pins: CS, SCK, MOSI, MISO, RESET, BUSY, IRQ.
     - LR1121 Hardware Options: Enable 32 MHz TCXO (`CONFIG_MUON_LORA_LR1121_TCXO_ENABLED=y`) and RF switch control (`CONFIG_MUON_LORA_LR1121_RF_SWITCH_ENABLED=y`).
     - Protocol Timers: Reassembly timeout (`5000` ms), Block-ACK timeout (`3000` ms), Duty Cycle Token Bucket (`1%`).
   - `UART-COBS Convergence Layer (UARTCL-COBS)`:
     - Link ID (`1`), Baud Rate (`115200`), Time Synchronization (`y`).
     - Hardware Interface: Select `Onboard USB-C Port (USB_SERIAL_JTAG)` or `Hardware UART0 GPIO Pins`.
     - **`Silence Diagnostic Console Logs` (`CONFIG_MUON_UART_ESP_SILENCE_CONSOLE_LOGS`)**:
       - **Enabled (`y`)**: Mutes all ASCII diagnostic messages after startup, dedicating the USB port 100% to binary COBS frames for clean communication with IONe.
       - **Disabled (`n`)**: Emits human-readable trace logs for debugging.
4. **`muON Application Plugins`**:
   - `BME280 Plugin`: Set I2C address (`0x76`), destination EID (`ipn:3.1`), trigger event (`0x0100`, code `1`).
   - `LED Actuator Plugin`: Output Pin (`13`), Service ID (`2`).
   - `Button Plugin`: Pin (`5`), active-low pullup debouncing.

> [!TIP]
> After saving changes in `menuconfig`, the updated configuration is written to `.config`. To preserve your changes for future sessions, copy `.config` to the node's profile file (e.g. `cp .config testbeds/heterogeneous_feather_esp32s3/node_b_esp32s3_lr1121.config`).

#### Level 2: Native ESP-IDF System Layer Menu (Node B Only)
To configure the low-level silicon features of the ESP32-S3 (bootloader, flash mode, PSRAM, FreeRTOS kernel):
```bash
cd d:/Programmazione/workspace_muON_refactoring/muON-DTN

# Launch native ESP-IDF menuconfig for Node B
pio run -e esp32s3_lr1121_espidf -t menuconfig
```
Key ESP-IDF settings for the heterogeneous testbed:
- **`Component config -> Log output -> Default log verbosity`**: Set to `No output` (`CONFIG_LOG_DEFAULT_LEVEL_NONE=y`) for clean IONe backhauling, or `Info` for debugging.
- **`Bootloader config -> Bootloader log verbosity`**: Set to `No output` (`CONFIG_BOOTLOADER_LOG_LEVEL_NONE=y`).
- **`Component config -> ESP32S3-Specific -> Support for external, SPI-connected RAM`**: Ensure Quad PSRAM (`CONFIG_SPIRAM_MODE_QUAD=y`) at 80 MHz.

---

### 5.3 Step-by-Step: Compiling & Flashing Node A (Adafruit Feather M0)

#### 1. Activate Node A Configuration Profile
* **PowerShell (Windows)**:
  ```powershell
  cd d:/Programmazione/workspace_muON_refactoring/muON-DTN
  Copy-Item testbeds/heterogeneous_feather_esp32s3/node_a_feather_m0.config .config
  ```
* **Linux / Bash**:
  ```bash
  cd d:/Programmazione/workspace_muON_refactoring/muON-DTN
  cp testbeds/heterogeneous_feather_esp32s3/node_a_feather_m0.config .config
  ```

#### 2. Optional: Customize via `menuconfig`
```bash
python -m menuconfig Kconfig
```

#### 3. Compile and Upload Firmware
Connect Node A via Micro-USB, then build and flash:
```bash
pio run -e adafruit_feather_m0 --target upload
```

#### 4. Automated Remote Debugging Commands
Node A's serial debug console (115200 baud) supports remote control commands, eliminating the need to physically press Pin 5:
* **`'T'` or `'t'`**: Triggers immediate BME280 sampling, generates a BPv7 bundle to `ipn:3.1`, and sends it over LoRa.
* **`'C'` or `'c'`**: Clears the flash/RAM storage pool before running a new test sequence.
* **`'S'` or `'s'`**: Prints the number of committed bundles currently held in storage.

---

### 5.4 Step-by-Step: Compiling & Flashing Node B (Waveshare ESP32-S3)

#### 1. Activate Node B Configuration Profile
* **PowerShell (Windows)**:
  ```powershell
  cd d:/Programmazione/workspace_muON_refactoring/muON-DTN
  Copy-Item testbeds/heterogeneous_feather_esp32s3/node_b_esp32s3_lr1121.config .config
  ```
* **Linux / Bash**:
  ```bash
  cd d:/Programmazione/workspace_muON_refactoring/muON-DTN
  cp testbeds/heterogeneous_feather_esp32s3/node_b_esp32s3_lr1121.config .config
  ```

#### 2. Select Operating Mode: Production Backhaul vs. Diagnostic Debug
Node B supports two operational modes via configuration:
* **Mode A: Production Backhaul (for Node C / IONe Integration)**:
  - `CONFIG_MUON_UART_ESP_SILENCE_CONSOLE_LOGS=y` in `.config`.
  - In `platformio.ini`: `-D CONFIG_MUON_UART_ESP_SILENCE_CONSOLE_LOGS` without `-D CONFIG_MUON_DEBUG`.
  - In `sdkconfig.defaults`: `CONFIG_LOG_DEFAULT_LEVEL_NONE=y` and `CONFIG_BOOTLOADER_LOG_LEVEL_NONE=y`.
  - *Result*: The USB-C port is 100% dedicated to binary COBS frames. No boot banners or ASCII logs can corrupt IONe's packet stream.
* **Mode B: Diagnostic Debugging (for Standalone Troubleshooting)**:
  - `# CONFIG_MUON_UART_ESP_SILENCE_CONSOLE_LOGS is not set` in `.config`.
  - In `platformio.ini`: add `-D CONFIG_MUON_DEBUG`.
  - In `sdkconfig.defaults`: `CONFIG_LOG_DEFAULT_LEVEL_INFO=y`.
  - *Result*: Comprehensive human-readable logs for LR1121 events, LoRaCL reassembly, and BPA routing.

#### 3. Compile and Upload Firmware
Connect Node B via USB-C, then compile and flash using the native ESP-IDF toolchain:
```bash
pio run -e esp32s3_lr1121_espidf --target upload
```

> [!NOTE]
> If `esptool.py` fails to auto-reset the ESP32-S3 into the bootloader on Windows, hold down the onboard **BOOT** button (GPIO 0), tap the **RESET** button, and release BOOT before running the upload command.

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

### 7.1 Test 1: Forward Telemetry Flow

The forward telemetry flow can be tested in two distinct modes: **Local PC Sink** ($A \to B \to C$) and **Global IPNSIG Pilot Network** ($A \to B \to C \to \text{IPNSIG}$).

#### Understanding IONe Watch Indicators (`w 1`)
A common source of confusion during testing is the interpretation of ION's watch characters. According to official ION specifications (`bprc.pod`):
- **`'y'` (`WATCH_y`)**: **Bundle Accepted Upon Arrival** — The bundle arrived via induct (`uartcobscli`), passed COBS deframing and CRC-16 CCITT validation, was successfully parsed as BPv7 CBOR, and was catalogued in SDR storage. **The bundle is 100% valid and accepted.**
- **`'z'` (`WATCH_z`)**: **Bundle Queued for Local Delivery** — The bundle's destination EID matches an endpoint hosted locally on Node 3 (e.g. `ipn:3.1`). The bundle is placed on that endpoint's queue for consumption by a local application (`bpsink`).
- **`'a'` (`WATCH_a`)**: **Bundle Queued for Forwarding** — The bundle is not destined for this node and is handed over to `ipnfw`.
- **`'b'` (`WATCH_b`)**: **Bundle Queued for Transmission** — The bundle is enqueued on an outduct (e.g. `tcpclo` towards IPNSIG).
- **`'c'` (`WATCH_c`)**: **Bundle Transmitted** — The bundle was dequeued from the outduct and transmitted over the link.
- **`'~'` (`WATCH_abandon`)**: **Bundle Abandoned / Discarded** — Forwarding failed or no route existed.
- **`'!'` (`WATCH_expire`)**: **Bundle Expired** — Lifetime expired in storage.

> **Key Takeaway**: When ION outputs **`"yz"`**, it indicates that the bundle was **successfully accepted (`'y'`)** and **delivered to the local endpoint `ipn:3.1` (`'z'`)**. It does **NOT** mean "refused and discarded"! If the bundle was intended for IPNSIG, the output `"yz"` proves that the bundle reached Node C successfully, but was addressed to `ipn:3.1` (Node C itself) rather than the remote IPNSIG node (`ipn:268484800.6`), so Node C terminated the bundle locally instead of forwarding it across TCPCL.

---

#### 7.1.1 Mode A: Local Telemetry Flow ($A \to B \to C$, Destination `ipn:3.1`)
1. On the Linux PC (Node C), launch the DTN telemetry sink on endpoint `ipn:3.1`:
   ```bash
   bpsink ipn:3.1
   ```
2. On **Node A**, send the serial command **`'L'`** (or **`'T'`** if `CONFIG_MUON_BME280_DEST_NODE=3`):
   - Node A samples the BME280 sensor, formats JSON telemetry, and sends to `ipn:3.1`.
   - Node B receives via LoRa, harmonizes the timestamp, and forwards across UARTCL-COBS.
   - Node C's ION outputs watch characters **`"yz"`** (Accepted `'y'`, Local Delivery `'z'`).
   - `bpsink ipn:3.1` prints:
     ```json
     {"T":26.27,"H":48.66,"P":1016.07}
     ```

---

#### 7.1.2 Mode B: Global IPNSIG Forwarding Flow ($A \to B \to C \to \text{IPNSIG}$, Destination `ipn:268484800.6`)
1. Ensure the IONe Gateway on Node C is connected to the IPNSIG pilot network via TCPCL:
   ```text
   [i] tcpcli is running [0.0.0.0:4556].
   [i] Connected to TCP socket: 158.174.147.110:4557
   ```
   And verify `node_gateway.ipnrc` contains the egress plan:
   ```text
   a plan 268484800 tcp/158.174.147.110:4557
   ```
2. On **Node A**, send the serial command **`'I'`** (or press the button if configured in `.config`):
   ```text
   [Serial Cmd] 'I' received: Sampling BME280 & sending to IPNSIG (ipn:268484800.6)!
   [BME280] Sampled sensor: T=26.27 C, H=48.66 %, P=1016.07 hPa
   [BPA] sendLocalData: Dest=ipn:268484800.6, PayloadLen=33 B, Priority=1, Lifetime=3600s
   [LoRaCL] Sending segment 1/1 over LoRa...
   ```
3. **Execution Trace across the Chain**:
   - **Node B (ESP32-S3 Gateway)**: Ingests bundle over LoRa, harmonizes timestamp, matches route for node `268484800` (or default route `1`), and streams COBS frame over UARTCL to Node C.
   - **Node C (IONe Gateway)**: Ingests frame via `uartcobscli`. Because the destination is node `268484800` (not local node 3), IONe forwards the bundle across the TCPCL link to IPNSIG.
   - **ION Watch Output**:
     ```text
     yabc
     ```
     - `'y'`: Bundle accepted upon arrival from Node B.
     - `'a'`: Bundle queued for forwarding by `ipnfw`.
     - `'b'`: Bundle queued for transmission on TCPCL outduct.
     - `'c'`: Bundle transmitted over TCP to the IPNSIG remote node (`158.174.147.110:4557`).
   - **IPNSIG Pilot Network**: The telemetry appears live on the IPNSIG Bulletin Board as shown in Section VI.B of `muON_paper.pdf`!

---

### 7.2 Test 2: Reverse Command Actuation Flow (PC IONe $\to$ Node B $\to$ Node A Actuator)
1. On the Linux PC (Node C), create an actuation payload file:
   ```bash
   echo "TOGGLE" > cmd.txt
   ```
2. Transmit the command bundle to Node A's LED actuator endpoint (`ipn:1.2`):
   ```bash
   bpsendfile ipn:3.1 ipn:1.2 cmd.txt
   ```
3. **Execution Trace & Verified Results**:
   - **Node C (IONe `uartcobsclo`)**: Formats the bundle into a COBS-framed DATA packet (`0x10`) with CRC-16 CCITT and transmits it across `/dev/ttyNodeB`.
   - **Node B (ESP32-S3)**: Ingests the COBS frame, verifies CRC-16, evaluates routing (`Dest Node 1 -> Link ID 0 LoRa`), and transmits the bundle over the air using the LR1121.
   - **Node A (Feather M0)**: Receives the LoRa packet, reassembles the bundle, matches local endpoint `ipn:1.2`, dispatches `MUON_EVT_BUNDLE_DELIVERED` to `LedActuatorPlugin`, and toggles Pin 13 (`LED_BUILTIN` turns **ON**).
4. Send the command again:
   ```bash
   bpsendfile ipn:3.1 ipn:1.2 cmd.txt
   ```
   - Pin 13 `LED_BUILTIN` turns **OFF** (state toggled successfully across the heterogeneous DTN chain $C \to B \to A$).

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
| **COBS framing errors in IONe logs (`ion.log`)** | Stray serial ASCII prints / log messages on active stream | For testbed operations, enable `CONFIG_MUON_UART_ESP_SILENCE_CONSOLE_LOGS=y` in Kconfig. This automatically mutes `ESP_LOG` messages at runtime after startup, keeping the USB-Serial-JTAG stream 100% binary. For troubleshooting, disable this flag to view full logs. |
| **Permission denied on serial port in Linux** | User not in `dialout` group | Run `sudo usermod -a -G dialout $USER`, then log out and log back into Linux. |
| **ESP-IDF bootloader crash: `PSRAM ID read error: 0x00000000`** | Wrong PSRAM line mode (Octal vs. Quad) | The Waveshare ESP32-S3-LR1121 module uses the **ESP32-S3FH4R2** SoC (4 MB Flash + 2 MB Quad PSRAM). Ensure `board_build.psram_type = qio` and `board_build.flash_mode = dio` in `platformio.ini`, and `CONFIG_SPIRAM_MODE_QUAD=y` in `sdkconfig.defaults`. Octal mode (`opi`) is incompatible and causes panic. |
| **UART-COBS: Error opening specified port** in `ion.log` | 1. Colon truncation in `/dev/serial/by-id/...` with MAC colons (`1C:DB:D4...`)<br>2. Device connected to Windows host without WSL/VM passthrough, or port held open by another process (`pio device monitor`) | 1. Use the udev symlink `/dev/ttyNodeB` (Method B) or recompile IONe with the `strrchr` patch in `libuartcobs.c`.<br>2. Ensure exclusive port access: close any serial monitor on Windows before attaching to Linux/WSL (`usbipd wsl attach`). |
| **ETSI duty cycle rejection on LoRaCL** | Transmission exceeds 1% hourly limit (36s) | Allow the token bucket to replenish (1 ms every 100 ms) or temporarily set `CONFIG_MUON_LORA_DUTY_CYCLE_ENABLED=n` in testing. |
