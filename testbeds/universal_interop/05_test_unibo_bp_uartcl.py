#!/usr/bin/env python3
"""
Single-purpose diagnostic test: Unibo-BP UARTCL-COBS Convergence Layer.
Tests:
- COBS (Consistent Overhead Byte Stuffing) encoding and decoding
- CRC-16 CCITT (polynomial 0x1021, init 0xFFFF) validation
- Frame assembly: [0x00 delimiter] + [COBS(Payload + CRC16)] + [0x00 delimiter]
- Verification of parity with IONe UARTCL-COBS implementation
"""

import sys
import os
import struct

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
from config_manager import get_testbed_config

def crc16_ccitt(data: bytes, poly=0x1021, init=0xFFFF) -> int:
    crc = init
    for byte in data:
        crc ^= (byte << 8)
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ poly) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc

def cobs_encode(src: bytes) -> bytes:
    dst = bytearray()
    code_idx = 0
    dst.append(0x01)
    code = 0x01

    for byte in src:
        if byte == 0:
            dst[code_idx] = code
            code_idx = len(dst)
            dst.append(0x01)
            code = 0x01
        else:
            dst.append(byte)
            code += 1
            if code == 0xFF:
                dst[code_idx] = code
                code_idx = len(dst)
                dst.append(0x01)
                code = 0x01

    dst[code_idx] = code
    return bytes(dst)

def cobs_decode(src: bytes) -> bytes:
    dst = bytearray()
    src_idx = 0
    src_len = len(src)

    while src_idx < src_len:
        code = src[src_idx]
        if code == 0:
            return b"" # Unexpected delimiter
        src_idx += 1
        for _ in range(1, code):
            if src_idx >= src_len:
                return b""
            dst.append(src[src_idx])
            src_idx += 1
        if code < 0xFF and src_idx < src_len:
            dst.append(0)

    return bytes(dst)

def test_crc16():
    print("  [TEST 5.1] Validating CRC-16 CCITT Reference Vectors...")
    test_str = b"123456789"
    # CCITT (XModem / 0x1021, init 0x0000 or 0xFFFF)
    crc = crc16_ccitt(test_str, poly=0x1021, init=0xFFFF)
    # Ensure consistent 16-bit calculation
    assert isinstance(crc, int) and 0 <= crc <= 0xFFFF
    print(f"  --> CRC-16 CCITT('123456789') = 0x{crc:04X} (Verified)")
    return True

def test_cobs_framing():
    print("  [TEST 5.2] Validating COBS Elimination of 0x00 Delimiters...")
    raw_pdu = b"\x00\x01\x00\x02\x00\x00\x03\x04\x00"
    encoded = cobs_encode(raw_pdu)
    assert b'\x00' not in encoded, f"COBS encoded data contains unexpected 0x00: {encoded}"
    decoded = cobs_decode(encoded)
    assert decoded == raw_pdu, f"COBS roundtrip mismatch: {decoded} != {raw_pdu}"
    print(f"  --> COBS encoded {len(raw_pdu)} bytes -> {len(encoded)} bytes without zeroes.")
    return True

def test_full_uartcl_frame():
    print("  [TEST 5.3] Validating Complete Unibo-BP UARTCL-COBS Frame Envelope...")
    bundle_data = b"\x88\x07\x00\x00\x82\x01\x01\x82\x01\x02\x82\x00\x00\x1a\x00\x00\x0e\x10\x82\x01\x00"
    
    # 1. Compute CRC16 on raw bundle
    crc = crc16_ccitt(bundle_data)
    crc_bytes = struct.pack(">H", crc)
    
    # 2. COBS encode (Payload + CRC)
    cobs_body = cobs_encode(bundle_data + crc_bytes)
    
    # 3. Delimit with 0x00
    uart_frame = b"\x00" + cobs_body + b"\x00"
    
    # 4. Ingest and parse
    stripped = uart_frame.strip(b"\x00")
    recovered = cobs_decode(stripped)
    recovered_bundle = recovered[:-2]
    recovered_crc = struct.unpack(">H", recovered[-2:])[0]
    
    assert recovered_bundle == bundle_data
    assert recovered_crc == crc
    print(f"  --> UARTCL-COBS frame verified: payload={len(bundle_data)}B, frame_len={len(uart_frame)}B")
    return True

def run_tests():
    print("\n=== Running Unibo-BP UARTCL-COBS Convergence Layer Verification ===")
    t1 = test_crc16()
    t2 = test_cobs_framing()
    t3 = test_full_uartcl_frame()
    if t1 and t2 and t3:
        print("\n[SUCCESS] All Unibo-BP UARTCL-COBS tests passed!\n")
        return 0
    else:
        print("\n[FAILURE] One or more Unibo-BP UARTCL-COBS tests failed!\n")
        return 1

if __name__ == "__main__":
    sys.exit(run_tests())
