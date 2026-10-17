# Heterogeneous DTN Testbed Reproduction Guide
## Interoperability: Adafruit Feather M0 (SAMD21 + SX1276) & Waveshare ESP32-S3 (LR1121)

---

## 1. System Topology & Heterogeneous Architecture

This guide describes the configuration and execution of the heterogeneous DTN testbed uniting two fundamentally different hardware architectures, microcontroller cores, and LoRa transceiver generations across standard DTN overlays:

```
+-------------------------------------------------------------------------------------------------+
|                                         DTN OVERLAY                                             |
|                                                                                                 |
|  [ Node A (1.1) ]           <====== LoRaCL (868MHz) ======>  [ Node B (2.1) ]  <=== UARTCL-COBS ===>  [ PC (3.1) ]
|  Adafruit Feather M0 LoRa                                     Waveshare ESP32-S3                    Linux IONe
|  SAMD21G18A (Cortex-M0+)                                      ESP32-S3 (Xtensa Dual)                POSIX FS / SDR
|  Semtech SX1276                                               Semtech LR1121 + TCXO                 Gateway Sink
+-------------------------------------------------------------------------------------------------+
```

### Node Profiles

| Node | Role | Hardware Platform | Endpoints | Physical Convergence Layers | Storage Backend | OS / Runtime |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **Node A** | Sensor Source & Actuator | **Adafruit Feather M0 LoRa** (ARM Cortex-M0+ @ 48 MHz) | `ipn:1.1` (BPA)<br>`ipn:1.2` (LED) | LoRa (Link 0: SX1276 @ 868 MHz) | Zero-Malloc RAM Storage (`RamStorage`) | FreeRTOS (Arduino) |
| **Node B** | DTN Gateway & Relay | **Waveshare ESP32-S3-LR1121-HF** (Xtensa LX7 Dual-Core @ 240 MHz) | `ipn:2.1` (BPA)<br>`ipn:2.2` (LED) | LoRa (Link 0: LR1121 @ 868 MHz)<br>UART-COBS (Link 1: 115200 baud) | 64 KB / 2 MB PSRAM Storage (`RamStorage`) | **ESP-IDF v5.3+ (FreeRTOS SMP Dual-Core)** |
| **Node C (PC)** | Mission Operations | Linux PC running `ione-uartcl-cobs` | `ipn:3.1` (Sink) | USB Serial CDC (`/dev/ttyACM0` or `/dev/ttyUSB0`) | POSIX File System / SDR | Linux OS |

---

## 2. Hardware Wiring & Peripheral Mapping

### 2.1 Node A: Adafruit Feather M0 LoRa
- **Microcontroller**: ATSAMD21G18A (32KB SRAM, 256KB Flash).
- **LoRa Transceiver**: Semtech SX1276 (RFM95W).
- **Wiring Caveat**: `DIO0` soldered to **Pin 3** (mandatory jumper on board underside).
- **Sensors**: BME280 on I2C (SDA Pin 20, SCL Pin 21), Pushbutton on Pin 5 (`INPUT_PULLUP`).

### 2.2 Node B: Waveshare ESP32-S3-LR1121-HF
- **Microcontroller**: ESP32-S3FH4R2 (512KB SRAM, 2MB Quad/Octal PSRAM, 4MB Flash).
- **LoRa Transceiver**: Semtech **LR1121** (Sub-GHz HF + 2.4GHz + Satellite S-Band).
- **Internal Dedicated Pinout**:
  - `RADIO_CS`   : **GPIO 42**
  - `RADIO_CLK`  : **GPIO 40** (SCK)
  - `RADIO_MOSI` : **GPIO 45**
  - `RADIO_MISO` : **GPIO 46**
  - `RADIO_RESET`: **GPIO 39** (NRESET)
  - `RADIO_BUSY` : **GPIO 41** (Hardware handshake)
  - `RADIO_IRQ`  : **GPIO 38** (DIO9)
  - `TCXO (Y2)`  : 32 MHz powered by LR1121 `VTCXO` pin at 3.0V.
  - `RF Switch`  : `RTC6603SP` driven by LR1121 `DIO5` and `DIO6`.
- **UART Gateway Port**:
  - `UART0 TX`   : **GPIO 43**
  - `UART0 RX`   : **GPIO 44**
  - Baudrate     : **115200 bps**

---

## 3. Dual-Core Multiprocessing Architecture (Node B)

On Node B (ESP32-S3), muON leverages FreeRTOS SMP to isolate the physical RF transceiver from storage and protocol processing:

```text
       CPU Core 0 (Protocol & Storage)                 CPU Core 1 (Physical RF Link)
  +---------------------------------------+       +------------------------------------+
  |  SystemBusTask (Priority 3)           |       |  ClmTickTask (Priority 2)          |
  |  - Event dispatching O(1)             |       |  - LoRaCL 10ms token bucket        |
  |  - BundleAgent (BPA RFC 9171)         |       |  - Duty cycle enforcement          |
  |  - CBOR Serializer                    |       |  - LR1121 command / busy polling   |
  |  - PSRAM Block Storage (2 MB Pool)    |       |  - Block-ACK retransmission timers |
  +---------------------------------------+       +------------------------------------+
                      \                               /
                       \===== SystemBus Event Queue =/
```

---

## 4. Compilation & Deployment

### Step 1: Compile & Flash Node A (Feather M0)
```bash
cd muON-DTN
cp testbeds/heterogeneous_feather_esp32s3/node_a_feather_m0.config .config
pio run -e adafruit_feather_m0 -t upload
```

### Step 2: Compile & Flash Node B (Waveshare ESP32-S3)
```bash
cd muON-DTN
cp testbeds/heterogeneous_feather_esp32s3/node_b_esp32s3_lr1121.config .config
pio run -e esp32s3_lr1121_espidf -t upload
```

### Step 3: Start Linux PC Gateway (Node C)
```bash
cd muON-DTN/testbeds/heterogeneous_feather_esp32s3/ione_gateway
./start_gateway.sh /dev/ttyUSB0
```

---

## 5. End-to-End Interoperability Verification

1. **Physical RF Bridge**:
   - Node A transmits 868 MHz LoRa packets using the SX1276 modem driver.
   - Node B receives and decodes the packet via the LR1121 driver, verifies header format, and acknowledges using LoRaCL Cumulative Block-ACK (`BDL_XFER_ACK`).
2. **Backhaul Streaming**:
   - Node B automatically forwards the received bundle across Link 1 to Node C via `EspUartStream` using COBS framing and CRC-16 CCITT-FALSE.
3. **IONe Ingress**:
   - `ione-uartcl-cobs` on the PC receives the frame, verifies CRC, and injects the bundle into the Linux ION SDR store (`ipn:3.1`).
