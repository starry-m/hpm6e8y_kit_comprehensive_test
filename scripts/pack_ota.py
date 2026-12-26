#!/usr/bin/env python3
"""Pack an HPM6E8Y KIT app binary into an hpm_ota full-firmware package.

The application ELF is linked at APP1 (0x80044000) with a 4 KB
.app_fw_header placed at the beginning of the binary. This script keeps the
application body (everything after the 4 KB placeholder header), generates the
hpm_app_header_t with magic/touchid/version/length/CRC32, and writes:

    [4 KB hpm_app_header_t][application body]

The resulting .upd package can be uploaded from the web UI (POST /api/ota) or
flashed directly at APP1/APP2.
"""
import argparse
import os
import struct
import sys
import time
import zlib

HEADER_SIZE = 0x1000
APP_SLOT_SIZE = 0xDE000
MAGIC = 0xBEAF5AA5
TOUCH_ID = 0xA5A55A5A
DEVICE_ID = 0x6E80
OTA_TYPE_NORMAL_FIRMWARE = 0
HASH_TYPE_CRC32 = 2


def build_header(body: bytes, version: int) -> bytes:
    hdr = bytearray(HEADER_SIZE)
    crc = zlib.crc32(body) & 0xFFFFFFFF
    # hpm_app_header_t (packed): magic, touchid, device, len, version,
    # type, hash_enable, pwr_hash, hash_type, start_addr, hash_data[64]
    struct.pack_into("<IIIII", hdr, 0, MAGIC, TOUCH_ID, DEVICE_ID, len(body), version)
    hdr[20] = OTA_TYPE_NORMAL_FIRMWARE
    hdr[21] = 1  # hash_enable
    hdr[22] = 1  # pwr_hash (verified at boot by bootloader)
    hdr[23] = HASH_TYPE_CRC32
    struct.pack_into("<I", hdr, 24, 0)  # start_addr (XIP type)
    struct.pack_into("<I", hdr, 28, crc)
    return bytes(hdr), crc


def main() -> int:
    ap = argparse.ArgumentParser(description="Pack HPM6E8Y KIT OTA full firmware package")
    ap.add_argument("input", help="app binary built with linker/app_flash_xip_ota.ld (e.g. flash_xip_debug/output/demo.bin)")
    ap.add_argument("-o", "--output", help="output package path (default: <input>.upd)")
    ap.add_argument("-v", "--version", type=int, default=None,
                    help="firmware version (default: current unix time, strictly increasing)")
    args = ap.parse_args()

    data = open(args.input, "rb").read()
    if len(data) <= HEADER_SIZE:
        print("ERROR: input too small", file=sys.stderr)
        return 1
    magic = struct.unpack_from("<I", data, 0)[0]
    if magic != MAGIC:
        print(f"ERROR: input does not start with .app_fw_header magic 0x{MAGIC:08x} (got 0x{magic:08x}). "
              "Make sure the app is linked with linker/app_flash_xip_ota.ld.", file=sys.stderr)
        return 1

    body = data[HEADER_SIZE:]
    max_body = APP_SLOT_SIZE - HEADER_SIZE
    if len(body) > max_body:
        print(f"ERROR: firmware body {len(body)} exceeds APP slot capacity {max_body}", file=sys.stderr)
        return 1

    version = args.version if args.version is not None else (int(time.time()) & 0x7FFFFFFF)
    if version <= 1:
        print("ERROR: version must be > 1 (initial debugger image uses version 1)", file=sys.stderr)
        return 1

    header, crc = build_header(body, version)
    output = args.output or (args.input + ".upd")
    with open(output, "wb") as f:
        f.write(header)
        f.write(body)

    print(f"input   : {args.input} ({len(data)} bytes)")
    print(f"body    : {len(body)} bytes (max {max_body})")
    print(f"version : {version}")
    print(f"crc32   : 0x{crc:08x}")
    print(f"output  : {output} ({HEADER_SIZE + len(body)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
