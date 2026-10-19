"""
Common environment settings and helper routines for muON-DTN SuperGateway test suite.
"""

import os
import sys
import time
import subprocess
import threading
import ctypes
import ctypes.wintypes as w

# Add universal_interop path to sys.path
_cur_dir = os.path.dirname(os.path.abspath(__file__))
_interop_dir = os.path.abspath(os.path.join(_cur_dir, "..", "..", "universal_interop"))
if _interop_dir not in sys.path:
    sys.path.insert(0, _interop_dir)

try:
    from config_manager import get_testbed_config
    _cfg = get_testbed_config()
except Exception:
    _cfg = {
        "SUPERGW_IP": "10.1.73.57",
        "ZERAXA_IP": "10.0.0.20",
        "ZERAXA_SSH_PORT": 64246,
        "ZERAXA_SSH_USER": "alberto",
        "SUPERGW_UDP_PORT": 4556,
        "SUPERGW_TCP_PORT": 4556,
        "ZERAXA_UDP_PORT": 4556,
        "ZERAXA_TCP_PORT": 4557,
        "COM_SUPERGW": "COM3",
        "COM_NODE_A": "COM4",
        "BAUD_RATE": 115200
    }

SUPERGW_IP = _cfg.get("SUPERGW_IP", "10.1.73.57")
ZERAXA_IP = _cfg.get("ZERAXA_IP", "10.0.0.20")
ZERAXA_SSH_PORT = str(_cfg.get("ZERAXA_SSH_PORT", 64246))
ZERAXA_SSH_USER = _cfg.get("ZERAXA_SSH_USER", "alberto")
SUPERGW_UDP_PORT = int(_cfg.get("SUPERGW_UDP_PORT", 4556))
SUPERGW_TCP_PORT = int(_cfg.get("SUPERGW_TCP_PORT", 4556))
ZERAXA_UDP_PORT = int(_cfg.get("ZERAXA_UDP_PORT", 4556))
ZERAXA_TCP_PORT = int(_cfg.get("ZERAXA_TCP_PORT", 4557))

COM_SUPERGW = _cfg.get("COM_SUPERGW", "COM3")
COM_NODE_A = _cfg.get("COM_NODE_A", "COM4")
BAUD_RATE = int(_cfg.get("BAUD_RATE", 115200))

# ANSI Color codes for formatted terminal output
class Colors:
    HEADER = '\033[95m'
    BLUE = '\033[94m'
    CYAN = '\033[96m'
    GREEN = '\033[92m'
    YELLOW = '\033[93m'
    RED = '\033[91m'
    BOLD = '\033[1m'
    UNDERLINE = '\033[4m'
    ENDC = '\033[0m'

def log_info(msg):
    print(f"{Colors.BLUE}[INFO]{Colors.ENDC} {msg}", flush=True)

def log_success(msg):
    print(f"{Colors.GREEN}[PASS]{Colors.ENDC} {msg}", flush=True)

def log_warn(msg):
    print(f"{Colors.YELLOW}[WARN]{Colors.ENDC} {msg}", flush=True)

def log_error(msg):
    print(f"{Colors.RED}[FAIL]{Colors.ENDC} {msg}", flush=True)

def log_step(step_name):
    print(f"\n{Colors.BOLD}{Colors.CYAN}=== {step_name} ==={Colors.ENDC}", flush=True)

class NonResetSerial:
    """
    Opens a COM port on Windows via Win32 API without asserting DTR/RTS,
    preventing automatic reset of the ESP32-S3 microcontroller.
    """
    GENERIC_READ = 0x80000000
    GENERIC_WRITE = 0x40000000
    FILE_SHARE_READ = 0x00000001
    FILE_SHARE_WRITE = 0x00000002
    OPEN_EXISTING = 3

    class COMMTIMEOUTS(ctypes.Structure):
        _fields_ = [
            ('ReadIntervalTimeout', w.DWORD),
            ('ReadTotalTimeoutMultiplier', w.DWORD),
            ('ReadTotalTimeoutConstant', w.DWORD),
            ('WriteTotalTimeoutMultiplier', w.DWORD),
            ('WriteTotalTimeoutConstant', w.DWORD),
        ]

    def __init__(self, port_name=COM_SUPERGW):
        self.port_name = port_name
        self.handle = None

    def open(self):
        device_path = f"\\\\.\\{self.port_name}"
        share_mode = self.FILE_SHARE_READ | self.FILE_SHARE_WRITE
        self.handle = ctypes.windll.kernel32.CreateFileW(
            device_path,
            self.GENERIC_READ | self.GENERIC_WRITE,
            share_mode,
            None,
            self.OPEN_EXISTING,
            0,
            None
        )
        if self.handle == -1 or self.handle == 0xFFFFFFFF:
            self.handle = None
            raise IOError(f"Cannot open {self.port_name} via Win32 API.")

        timeouts = self.COMMTIMEOUTS(0xFFFFFFFF, 0, 50, 0, 50)
        ctypes.windll.kernel32.SetCommTimeouts(self.handle, ctypes.byref(timeouts))
        return self

    def read(self, max_bytes=2048):
        if not self.handle:
            return ""
        buf = ctypes.create_string_buffer(max_bytes)
        bytes_read = w.DWORD(0)
        res = ctypes.windll.kernel32.ReadFile(self.handle, buf, max_bytes, ctypes.byref(bytes_read), None)
        if bytes_read.value > 0:
            return buf.raw[:bytes_read.value].decode('utf-8', errors='replace')
        return ""

    def write(self, data):
        if not self.handle:
            return 0
        if isinstance(data, str):
            data = data.encode('utf-8')
        buf = ctypes.create_string_buffer(data)
        bytes_written = w.DWORD(0)
        res = ctypes.windll.kernel32.WriteFile(self.handle, buf, len(data), ctypes.byref(bytes_written), None)
        return bytes_written.value

    def close(self):
        if self.handle:
            ctypes.windll.kernel32.CloseHandle(self.handle)
            self.handle = None

    def __enter__(self):
        return self.open()

    def __exit__(self, exc_type, exc_val, exc_tb):
        self.close()

def open_serial_with_timeout(port_name, timeout_sec=1.5):
    """
    Attempts to open a COM port in a worker thread. If the driver is blocked in kernel,
    times out cleanly without blocking the caller.
    """
    import threading
    result = {"ser": None, "err": None}
    def worker():
        try:
            ser = NonResetSerial(port_name).open()
            result["ser"] = ser
        except Exception as e:
            result["err"] = str(e)
    
    t = threading.Thread(target=worker, daemon=True)
    t.start()
    t.join(timeout_sec)
    if t.is_alive():
        return None, f"Port {port_name} opening timed out after {timeout_sec}s (driver busy)"
    if result["ser"] is not None:
        return result["ser"], None
    return None, result["err"] or "Unknown error"

def run_ssh_command(cmd, timeout_sec=10):
    """
    Executes a shell command on zeraxa host via SSH.
    """
    ssh_cmd = [
        "ssh",
        "-p", ZERAXA_SSH_PORT,
        "-o", "ConnectTimeout=5",
        f"{ZERAXA_SSH_USER}@{ZERAXA_IP}",
        cmd
    ]
    try:
        res = subprocess.run(ssh_cmd, capture_output=True, text=True, timeout=timeout_sec)
        return res.returncode, res.stdout, res.stderr
    except subprocess.TimeoutExpired:
        return -1, "", f"SSH command timed out after {timeout_sec}s"
    except Exception as e:
        return -2, "", str(e)
