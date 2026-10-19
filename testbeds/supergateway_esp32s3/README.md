# muON-DTN SuperGateway Testbed (ESP32-S3-LR1121)

This directory contains the configurations, scripts, and execution artifacts for the **muON-DTN SuperGateway** testbed, bridging Sub-GHz LoRa (LR1121) with standard Internet RFC Convergence Layers (**UDPCL RFC 7122** and **TCPCLv4 RFC 9174**) interconnected with NASA/JPL IONe.

---

## Directory Structure

```text
supergateway_esp32s3/
├── configs/
│   ├── .config.esp32s3_lr1121_espidf   # Kconfig profile for ESP32-S3 SuperGateway
│   ├── node_gateway.bprc              # IONe BP configuration (UDPCL & TCPCL inducts/outducts)
│   ├── node_gateway.ionrc             # IONe SDR & memory management configuration
│   └── node_gateway.ipnrc             # IPN routing table forwarding to SuperGateway
├── scripts/
│   ├── test_env.py                    # Environment variables, NonResetSerial Win32 wrapper, SSH executor
│   ├── 01_test_network_ping.py        # ICMP reachability verification (zeraxa <-> SuperGateway)
│   ├── 02_test_services_open.py       # TCP port 4556 & IONe convergence daemon health check
│   ├── 03_test_uplink_telemetry.py    # Uplink test: Node A LoRa -> SuperGateway -> UDPCL -> bpsink
│   ├── 04_test_downlink_actuation.py  # Downlink test: bpsendfile -> UDPCL -> LoRa -> Node A LED
│   ├── 05_test_tcpcl_handshake.py     # RFC 9174 Contact Header & SESS_INIT session negotiation
│   ├── 06_test_native_unit_tests.py   # Desktop Unity test suite (72/72 tests)
│   └── run_supergateway_suite.py      # Master interactive CLI runner & automated pipeline
└── README.md                          # This documentation file
```

---

## Quick Start: Running the Master Test Suite

### 1. Interactive Mode
Run the master runner to access the interactive diagnostic menu:
```bash
python muON-DTN/testbeds/supergateway_esp32s3/scripts/run_supergateway_suite.py
```

### 2. Automated Non-Interactive Execution
Run the full 6-step test pipeline sequentially:
```bash
python muON-DTN/testbeds/supergateway_esp32s3/scripts/run_supergateway_suite.py --all
```

### 3. Run a Single Test
Run any specific test directly by number:
```bash
python muON-DTN/testbeds/supergateway_esp32s3/scripts/run_supergateway_suite.py --test 03
```
or run the individual script directly:
```bash
python muON-DTN/testbeds/supergateway_esp32s3/scripts/03_test_uplink_telemetry.py
```

---

## Environment Prerequisites

- **Python 3.10+** with `pyserial` and `paramiko` installed.
- **Node A**: Adafruit Feather M0 LoRa plugged in (default port: `COM4`).
- **SuperGateway**: Waveshare ESP32-S3-LR1121 plugged in (default port: `COM3`).
- **Remote Host**: Linux server (`zeraxa`, `10.0.0.20`) with SSH access on port `64246` and IONe running in `tmux` session `ion_gateway`.
