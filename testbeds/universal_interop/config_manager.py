"""
Universal Testbed Configuration Manager for muON-DTN.
Agnostic configuration provider with CLI arguments, JSON persistence,
and interactive prompts.
"""

import os
import sys
import json
import argparse

CONFIG_FILE_NAME = "testbed_config.json"

DEFAULT_CONFIG = {
    "SUPERGW_IP": "10.1.73.57",
    "SUPERGW_UDP_PORT": 4556,
    "SUPERGW_TCP_PORT": 4556,
    "COM_SUPERGW": "COM3",
    "COM_NODE_A": "COM4",
    "BAUD_RATE": 115200,
    "ZERAXA_IP": "10.0.0.20",
    "ZERAXA_SSH_PORT": 64246,
    "ZERAXA_SSH_USER": "alberto",
    "ZERAXA_UDP_PORT": 4556,
    "ZERAXA_TCP_PORT": 4557,
    "WIFI_SSID": "LAB_DTN_IOT",
    "WIFI_PASS": "muon_secure_pass_2026"
}

def load_stored_config(filepath=CONFIG_FILE_NAME):
    if os.path.exists(filepath):
        try:
            with open(filepath, "r", encoding="utf-8") as f:
                data = json.load(f)
                cfg = dict(DEFAULT_CONFIG)
                cfg.update(data)
                return cfg
        except Exception as e:
            print(f"[WARN] Failed to read {filepath}: {e}")
    return dict(DEFAULT_CONFIG)

def save_stored_config(cfg, filepath=CONFIG_FILE_NAME):
    try:
        with open(filepath, "w", encoding="utf-8") as f:
            json.dump(cfg, f, indent=4)
        print(f"[INFO] Configuration successfully saved to {filepath}")
    except Exception as e:
        print(f"[WARN] Failed to save {filepath}: {e}")

def prompt_user_for_value(key, default_val):
    prompt_str = f"Enter {key} [{default_val}]: "
    try:
        val = input(prompt_str).strip()
        if not val:
            return default_val
        if isinstance(default_val, int):
            return int(val)
        return val
    except (EOFError, KeyboardInterrupt):
        return default_val

def get_testbed_config(interactive_prompt=False, parse_cli=True):
    cfg = load_stored_config()

    if parse_cli:
        parser = argparse.ArgumentParser(description="muON-DTN Universal Testbed Configuration", add_help=False)
        parser.add_argument("--supergw-ip", dest="SUPERGW_IP", help="SuperGateway IPv4 address")
        parser.add_argument("--supergw-tcp-port", dest="SUPERGW_TCP_PORT", type=int, help="SuperGateway TCPCL port")
        parser.add_argument("--supergw-udp-port", dest="SUPERGW_UDP_PORT", type=int, help="SuperGateway UDPCL port")
        parser.add_argument("--com-supergw", dest="COM_SUPERGW", help="SuperGateway COM / tty port")
        parser.add_argument("--com-node-a", dest="COM_NODE_A", help="Node A (Feather M0) COM / tty port")
        parser.add_argument("--baud", dest="BAUD_RATE", type=int, help="Serial baud rate")
        parser.add_argument("--zeraxa-ip", dest="ZERAXA_IP", help="Remote Linux host IP")
        parser.add_argument("--wifi-ssid", dest="WIFI_SSID", help="WiFi SSID")
        parser.add_argument("--wifi-pass", dest="WIFI_PASS", help="WiFi Password")
        parser.add_argument("--interactive", action="store_true", help="Interactively prompt for missing options")
        parser.add_argument("--save-config", action="store_true", help="Save current configuration to JSON file")

        # Parse known args without stopping if extra script args exist
        args, _ = parser.parse_known_args()

        for k, v in vars(args).items():
            if v is not None and k in cfg:
                cfg[k] = v

        if getattr(args, "interactive", False) or interactive_prompt:
            print("\n=== Interactively Configuring Testbed Parameters ===")
            print("Press ENTER to keep the current/default value.\n")
            for k in DEFAULT_CONFIG.keys():
                cfg[k] = prompt_user_for_value(k, cfg[k])
            save_stored_config(cfg)
        elif getattr(args, "save_config", False):
            save_stored_config(cfg)

def prompt_for_config():
    return get_testbed_config(interactive_prompt=True, parse_cli=False)

save_testbed_config = save_stored_config

if __name__ == "__main__":
    c = get_testbed_config(interactive_prompt=True)
    print("\nEffective Configuration:")
    print(json.dumps(c, indent=2))
