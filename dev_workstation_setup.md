# Complete Developer Workstation Setup Guide: Arch Linux & Hardware-in-the-Loop Testbed
## From Vanilla Arch Linux to Autonomous AI-Assisted DTN Firmware Engineering

---

## 1. System Context & Starting Assumptions

This guide walks a developer through building an end-to-end development, debugging, and verification workstation for **muON-DTN** on **Arch Linux**.

### Developer Starting Kit:
* **Host Laptop**: Clean installation of **Arch Linux** with `systemd`, `pacman`, and vanilla **Visual Studio Code** (no extensions installed yet).
* **Hardware Inventory**:
  * 1x **Adafruit Feather M0 LoRa** (Microchip SAMD21G18A, 868 MHz Semtech SX1276) configured for **Node A** (with I2C BME280 sensor, SSD1306 OLED, DS3231 RTC, and actuator LED).
  * 1x **Waveshare ESP32-S3-LR1121-HF** (ESP32-S3FH4R2 with dual-band Semtech LR1121 + Sub-GHz antenna).
  * 2x **High-Quality USB Data Cables** (Ensure they are real 4-wire data cables, *not* charge-only cables).
  * 1x **Smartphone** configured with a Portable Wi-Fi Hotspot (acting as the wireless router and DHCP server for the testbench).
* **Target Objective**:
  * Enable full embedded compilation for SAMD21, ESP32-S3, and POSIX Native.
  * Configure **Google Antigravity IDE / VS Code Extension** so that the autonomous AI agent can directly flash firmware, execute test scripts, read serial telemetry, and troubleshoot hardware.

---

## 2. Step 1: Base Arch Linux Packages & Embedded Toolchains

Open a terminal on your Arch Linux laptop and update package databases:

```bash
sudo pacman -Syu --needed \
    base-devel \
    git \
    git-lfs \
    curl \
    wget \
    cmake \
    ninja \
    gcc \
    clang \
    gdb \
    python \
    python-pip \
    python-virtualenv \
    openssl \
    libusb \
    minicom \
    screen \
    usbutils \
    networkmanager
```

### Install PlatformIO Core CLI
PlatformIO manages embedded compilers, SDKs (ESP-IDF, Arduino Core SAMD), and flashing tools:

```bash
# Install PlatformIO Core via pip in user space or global
pip install --user -U platformio

# Add user pip binaries to PATH in ~/.bashrc or ~/.zshrc
echo 'export PATH="$HOME/.local/bin:$PATH"' >> ~/.bashrc
source ~/.bashrc

# Verify PlatformIO installation
pio --version
```

---

## 3. Step 2: Linux Hardware Permissions & Udev Rules

On Arch Linux, serial ports (`/dev/ttyACM*` and `/dev/ttyUSB*`) belong to the `uucp` and `lock` groups. Without granting your user membership, neither PlatformIO nor the Antigravity agent will have permission to read/write to the microcontrollers.

### 2.1 Add User to Hardware Communication Groups
```bash
sudo usermod -aG uucp,lock,dialout $USER
```
*(Log out and log back in, or run `newgrp uucp` for changes to take effect immediately).*

### 2.2 Install PlatformIO & OpenOCD Udev Rules
```bash
sudo curl -fsSL https://raw.githubusercontent.com/platformio/platformio-core/develop/platformio/assets/system/99-platformio-udev.rules \
    -o /etc/udev/rules.d/99-platformio-udev.rules

# Reload udev engine
sudo udevadm control --reload-rules
sudo udevadm trigger
```

### 2.3 Verify Board Connection
Plug both boards into the laptop's USB ports:
* **Adafruit Feather M0**: Shows up as a USB CDC device (e.g. `239a:800b Adafruit Industries Feather M0`).
* **Waveshare ESP32-S3**: Shows up with dual ports (USB JTAG/serial and UART, e.g. `303a:1001 Espressif USB JTAG/serial debug unit`).

Check with:
```bash
ls -l /dev/serial/by-id/
```
You should see persistent symbolic links such as:
* `usb-Adafruit_Feather_M0_... -> ../../ttyACM0`
* `usb-Espressif_USB_JTAG_serial_debug_unit_... -> ../../ttyACM1`

---

## 4. Step 3: Networking Setup (Smartphone Hotspot)

The workbench topology requires the ESP32-S3 SuperGateway and the developer laptop to reside on the same Wi-Fi subnet.

1. **Activate Smartphone Hotspot**:
   * Set SSID: `LAB_DTN_IOT` (or your preferred name).
   * Set Security: WPA2/WPA3 Personal, Password: `muon_secure_pass_2026`.
   * Enable 2.4 GHz broadcast (ESP32-S3 Wi-Fi requires 2.4 GHz).

2. **Connect Arch Linux to Hotspot**:
   ```bash
   nmcli dev wifi connect "LAB_DTN_IOT" password "muon_secure_pass_2026"
   ```

3. **Verify Host IP and Subnet**:
   ```bash
   ip -4 addr show
   ```
   Note your laptop's IP address (e.g., `192.168.43.100` or `10.1.73.100`).

---

## 5. Step 4: Workspace Replication

Clone or copy the workspace onto your Arch Linux filesystem (e.g., in `~/workspace_muON_refactoring`):

```bash
mkdir -p ~/workspace_muON_refactoring
cd ~/workspace_muON_refactoring

# Clone repositories
git clone https://github.com/albertos642/muON-DTN.git muON-DTN
git clone https://git.hyperuranium.net/FyreDraygg/ggg.git ggg
git clone https://github.com/albertos642/ione-uartcl-cobs.git ione-uartcl-cobs
git clone https://git.hyperuranium.net/FyreDraygg/unibo-bp.git interoperability-references/unibo-bp
```

---

## 6. Step 5: Visual Studio Code & Antigravity IDE Configuration

### 5.1 Launch VS Code in the Workspace Root
```bash
code ~/workspace_muON_refactoring
```

### 5.2 Install Recommended Extensions
Inside VS Code Quick Open (`Ctrl+P`), execute:
* `ext install ms-vscode.cpptools` (C/C++ Language Support)
* `ext install ms-vscode.cmake-tools` (CMake Tools)
* `ext install ms-python.python` (Python Extension)
* `ext install platformio.platformio-ide` (PlatformIO Embedded IDE)
* Install the **Google Antigravity** extension (`.vsix` provided in your environment or via marketplace).

### 5.3 Configure Antigravity System Rules
Ensure the `.agents/rules/` directory exists in the workspace root with [`muon-basic-rules.md`](file:///d:/Programmazione/workspace_muON_refactoring/.agents/rules/muon-basic-rules.md):

```markdown
**RUOLO E DIRETTIVE DI SISTEMA**
Sei un Senior Embedded Software Architect incaricato di perfezionare e arricchire muON-DTN, una implementazione leggera del BPv7 per microcontrollori.
La tua directory di lavoro (workspace root) contiene tre cartelle principali:
- ggg/: Il repository per il framework IoT di base agnostico e modulare (GPLv3).
- muON-DTN/: Il repository per lo stack DTN applicativo.
- ione-uartcl-cobs: Il repository del software IONe per riferimento.
È inoltre presente una cartella Specs/ contenente documenti di specifica tecnica e architetturale.
IL TUO FLUSSO DI LAVORO: Prima di scrivere qualsiasi codice, DEVI sempre leggere i documenti architetturali pertinenti presenti nella cartella Specs/.
```

### 5.4 Granting the AI Agent Terminal & Tool Privileges
Antigravity executes terminal commands on your system on your behalf. Under Arch Linux:
1. Ensure the default shell in VS Code is `bash` or `zsh`:
   `Ctrl+Shift+P` -> `Terminal: Select Default Profile` -> `bash`.
2. Antigravity can directly run:
   * `pio run -e adafruit_feather_m0 -t upload`
   * `pio run -e esp32s3_lr1121_espidf -t upload`
   * `python testbeds/universal_interop/run_universal_interop.py`
   * `minicom -D /dev/ttyACM0 -b 115200`

---

## 7. Step 6: Hardware-in-the-Loop Flashing & Verification

### 7.1 Verify PlatformIO Toolchain Initialization
```bash
cd ~/workspace_muON_refactoring/muON-DTN
pio test -e native
```
All 10 test suites (85 test cases) will build and execute natively under Linux.

### 7.2 Compile and Flash Node A (Adafruit Feather M0)
```bash
pio run -e adafruit_feather_m0 -t upload --upload-port /dev/ttyACM0
```
Open serial monitor:
```bash
pio device monitor -p /dev/ttyACM0 -b 115200
```
Verify the startup banner:
```text
[SYS] muON-DTN Firmware Starting...
[ROLE] Initialized as Node A: Sensor Source (EID: ipn:1.1)
[LORA] SX1276 initialized @ 868.1 MHz (SF7, BW125)
[BME280] Sensor initialized. Periodic telemetry scheduled.
```

### 7.3 Compile and Flash the ESP32-S3 SuperGateway
Update your Wi-Fi credentials in `sdkconfig.esp32s3_lr1121_espidf`:
```ini
CONFIG_MUON_WIFI_SSID="LAB_DTN_IOT"
CONFIG_MUON_WIFI_PASSWORD="muon_secure_pass_2026"
```
Flash the board:
```bash
pio run -e esp32s3_lr1121_espidf -t upload --upload-port /dev/ttyACM1
```
Open serial monitor:
```bash
pio device monitor -p /dev/ttyACM1 -b 115200
```
Verify the Wi-Fi connection and gateway initialization:
```text
[WIFI] Connected to LAB_DTN_IOT. IP: 192.168.43.57
[LR1121] Transceiver initialized @ 868.1 MHz.
[GATEWAY] SuperGateway operational on Link 0 (LoRa), Link 1 (UDPCL :4556), Link 2 (TCPCL :4556).
```

### 7.4 Compile the Standalone Native Router (`muon_node`) on Linux
```bash
g++ -std=c++17 -Wall -Wextra -D TARGET_NATIVE -D GGG_TARGET_NATIVE -D MUON_ENABLE_TLS \
    -I include -I ../ggg/include -I ../ggg/lib/system_bus/include -I ../ggg/lib/hal_ram_storage/include \
    -I lib/bpa/include -I lib/clm/include -I lib/net_socket/include -I lib/routing/include \
    -I lib/security/include -I lib/tcpcl/include -I lib/udpcl/include -I lib/unified_api/include \
    -I src/tools src/tools/muon_node.cpp lib/bpa/src/*.cpp lib/clm/src/*.cpp lib/net_socket/src/*.cpp \
    lib/routing/src/*.cpp lib/security/src/*.cpp lib/tcpcl/src/*.cpp lib/udpcl/src/*.cpp \
    lib/unified_api/src/*.cpp ../ggg/lib/system_bus/src/*.cpp ../ggg/lib/hal_ram_storage/src/*.cpp \
    -lpthread -lssl -lcrypto -o muon_node
```

### 7.5 Execute the Master Diagnostic Suite
```bash
python testbeds/universal_interop/run_universal_interop.py --all
```

---

## 8. Troubleshooting Guide for Developers & AI Agents

| Symptom | Probable Cause | Corrective Action |
| :--- | :--- | :--- |
| `Permission denied: '/dev/ttyACM0'` | User not in `uucp` group | Run `sudo usermod -aG uucp $USER` and reload shell. |
| Board disconnects during flashing | Insufficient USB cable current | Use a dedicated USB 3.0 port with high-gauge power wires. |
| ESP32-S3 boot loop (`rst:0x1 (POWERON)`) | Insufficient RF decoupling capacitor | Plug ESP32-S3 directly into the laptop port, avoid unpowered hubs. |
| Wi-Fi connection fails on ESP32-S3 | Hotspot operating in 5 GHz only | Configure smartphone hotspot to broadcast in 2.4 GHz mode. |
| SAMD21 serial monitor empty | Serial buffer not flushed | Ensure `while(!Serial);` is handled cleanly in `src/main.cpp`. |
