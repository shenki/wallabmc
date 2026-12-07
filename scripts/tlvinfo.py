#!/usr/bin/env python3
# SPDX-FileCopyrightText: © 2026 Tenstorrent USA, Inc.
# SPDX-License-Identifier: Apache-2.0

"""Encode and decode ONIE TlvInfo EEPROM images.

  tlvinfo.py encode board.toml --set serial-number=... -o image.bin
  tlvinfo.py encode board.toml --csv boards.csv --outdir out/
  tlvinfo.py decode image.bin
  tlvinfo.py check image.bin

The description is TOML. Its keys are the cell names of the Linux
"onie,tlv-layout" nvmem layout. See README.md.
"""

import argparse
import binascii
import copy
import csv
import datetime
import json
import struct
import subprocess
import sys
import tomllib
from pathlib import Path

SIGNATURE = b"TlvInfo\0"
VERSION = 1
HEADER = struct.Struct(">8sBH")
MAX_LEN = 2048          # header to the end of the CRC entry
MAX_VALUE = 255
CODE_VENDOR_EXT = 0xFD
CODE_CRC = 0xFE
CRC_ENTRY = 6
DATE_FORMAT = "%m/%d/%Y %H:%M:%S"

# name: (type code, kind), in the order entries are written
FIELDS = {
    "product-name":     (0x21, "text"),
    "part-number":      (0x22, "text"),
    "serial-number":    (0x23, "text"),
    "mac-address":      (0x24, "mac"),
    "manufacture-date": (0x25, "date"),
    "device-version":   (0x26, "u8"),
    "label-revision":   (0x27, "text"),
    "platform-name":    (0x28, "text"),
    "onie-version":     (0x29, "text"),
    "num-macs":         (0x2A, "u16"),
    "manufacturer":     (0x2B, "text"),
    "country-code":     (0x2C, "country"),
    "vendor":           (0x2D, "text"),
    "diag-version":     (0x2E, "text"),
    "service-tag":      (0x2F, "text"),
}
NAMES = {code: name for name, (code, _) in FIELDS.items()}
REQUIRED = ("serial-number", "mac-address", "manufacture-date")

# Tenstorrent has no IANA enterprise number yet. 32473 is the one RFC 5612
# reserves for documentation.
ENTERPRISE = 32473
RECORD_BOARD_IDENTITY = 0x01
RECORD_VERSION = 0x01
# enterprise, record type, record version, board ID, PCB, BOM, variant, reserved
BOARD_IDENTITY = struct.Struct(">IBBHBBBB")
BOARD_IDENTITY_KEYS = ("board-id", "pcb-revision", "bom-revision", "variant")


class Error(Exception):
    pass


def to_int(name, value, lo, hi):
    if isinstance(value, str):
        try:
            value = int(value, 0)
        except ValueError:
            raise Error(f"{name}: {value!r} is not a number") from None
    if isinstance(value, bool) or not isinstance(value, int):
        raise Error(f"{name}: {value!r} is not a number")
    if not lo <= value <= hi:
        raise Error(f"{name}: {value} is not in the range {lo} to {hi}")
    return value


def printable(raw):
    return all(0x20 <= b <= 0x7E for b in raw)


def text_to_bytes(name, value):
    if not isinstance(value, str):
        raise Error(f"{name}: {value!r} is not a string")
    try:
        raw = value.encode("ascii")
    except UnicodeEncodeError:
        raise Error(f"{name}: {value!r} is not ASCII") from None
    if not printable(raw):
        raise Error(f"{name}: {value!r} has control characters")
    if len(raw) > MAX_VALUE:
        raise Error(f"{name}: {len(raw)} bytes, the limit is {MAX_VALUE}")
    return raw


def mac_to_bytes(name, value):
    parts = value.split(":") if isinstance(value, str) else []
    if len(parts) != 6 or any(len(p) != 2 for p in parts):
        raise Error(f"{name}: {value!r} is not of the form 20:8C:47:00:01:00")
    try:
        return bytes.fromhex("".join(parts))
    except ValueError:
        raise Error(f"{name}: {value!r} is not of the form 20:8C:47:00:01:00") from None


def to_datetime(name, value):
    if isinstance(value, datetime.datetime):
        return value
    if isinstance(value, datetime.date):
        return datetime.datetime.combine(value, datetime.time())
    if value == "now":
        return datetime.datetime.now()
    if isinstance(value, str):
        try:
            return datetime.datetime.fromisoformat(value)
        except ValueError:
            pass
    raise Error(f"{name}: {value!r} is not an ISO 8601 date and time, or 'now'")


def to_bytes(name, value):
    """Encode the value of a standard field."""
    kind = FIELDS[name][1]
    if kind == "text":
        return text_to_bytes(name, value)
    if kind == "country":
        raw = text_to_bytes(name, value)
        if len(raw) != 2:
            raise Error(f"{name}: {value!r} is not a two letter country code")
        return raw
    if kind == "mac":
        return mac_to_bytes(name, value)
    if kind == "u8":
        return struct.pack(">B", to_int(name, value, 0, 0xFF))
    if kind == "u16":
        return struct.pack(">H", to_int(name, value, 1, 0xFFFF))
    if kind == "date":
        return to_datetime(name, value).strftime(DATE_FORMAT).encode("ascii")
    raise AssertionError(kind)


def from_bytes(name, raw):
    """Decode the value of a standard field. ValueError if it is not well
    formed, or would not encode back to the same bytes."""
    kind = FIELDS[name][1]
    if kind in ("text", "country"):
        if not printable(raw) or (kind == "country" and len(raw) != 2):
            raise ValueError
        return raw.decode("ascii")
    if kind == "mac":
        if len(raw) != 6:
            raise ValueError
        return raw.hex(":").upper()
    if kind == "u8":
        if len(raw) != 1:
            raise ValueError
        return raw[0]
    if kind == "u16":
        if len(raw) != 2 or raw == b"\0\0":
            raise ValueError
        return struct.unpack(">H", raw)[0]
    if kind == "date":
        value = datetime.datetime.strptime(raw.decode("ascii"), DATE_FORMAT)
        if value.strftime(DATE_FORMAT).encode("ascii") != raw:
            raise ValueError
        return value
    raise AssertionError(kind)


def pack_board_identity(table):
    if not isinstance(table, dict) or set(table) != set(BOARD_IDENTITY_KEYS):
        raise Error("board-identity: needs exactly " + ", ".join(BOARD_IDENTITY_KEYS))
    return BOARD_IDENTITY.pack(
        ENTERPRISE, RECORD_BOARD_IDENTITY, RECORD_VERSION,
        to_int("board-identity.board-id", table["board-id"], 0, 0xFFFF),
        to_int("board-identity.pcb-revision", table["pcb-revision"], 0, 0xFF),
        to_int("board-identity.bom-revision", table["bom-revision"], 0, 0xFF),
        to_int("board-identity.variant", table["variant"], 0, 0xFF),
        0)


def unpack_board_identity(raw):
    """The [board-identity] table for a vendor extension value, or None."""
    if len(raw) != BOARD_IDENTITY.size:
        return None
    enterprise, record, version, *values, reserved = BOARD_IDENTITY.unpack(raw)
    if (enterprise, record, version, reserved) != (
            ENTERPRISE, RECORD_BOARD_IDENTITY, RECORD_VERSION, 0):
        return None
    return dict(zip(BOARD_IDENTITY_KEYS, values))


def unknown_to_entry(item):
    if not isinstance(item, dict) or set(item) != {"type", "hex"}:
        raise Error("unknown: each entry needs exactly type and hex")
    code = to_int("unknown.type", item["type"], 0x01, 0xFD)
    try:
        return code, bytes.fromhex(item["hex"])
    except (TypeError, ValueError):
        raise Error(f"unknown: {item['hex']!r} is not hex") from None


def encode(desc):
    """Build a TlvInfo image from a description."""
    extra = set(desc) - set(FIELDS) - {"board-identity", "unknown"}
    if extra:
        raise Error("unknown key: " + ", ".join(sorted(extra)))
    missing = [name for name in REQUIRED if name not in desc]
    if missing:
        raise Error("missing: " + ", ".join(missing))

    entries = [(code, to_bytes(name, desc[name]))
               for name, (code, _) in FIELDS.items() if name in desc]
    if "board-identity" in desc:
        entries.append((CODE_VENDOR_EXT, pack_board_identity(desc["board-identity"])))
    unknown = desc.get("unknown", [])
    if not isinstance(unknown, list):
        raise Error("unknown: must be an array of tables")
    entries += [unknown_to_entry(item) for item in unknown]

    body = bytearray()
    for code, value in entries:
        if len(value) > MAX_VALUE:
            raise Error(f"type 0x{code:02x}: {len(value)} bytes, the limit is {MAX_VALUE}")
        body += bytes((code, len(value))) + value
    total = len(body) + CRC_ENTRY
    if HEADER.size + total > MAX_LEN:
        raise Error(f"image is {HEADER.size + total} bytes, the limit is {MAX_LEN}")
    data = HEADER.pack(SIGNATURE, VERSION, total) + body + bytes((CODE_CRC, 4))
    return data + struct.pack(">I", binascii.crc32(data))


def decode(data):
    """Check a TlvInfo image and return its description."""
    if len(data) < HEADER.size:
        raise Error("image is shorter than the header")
    signature, version, total = HEADER.unpack_from(data)
    if signature != SIGNATURE:
        raise Error("no TlvInfo signature")
    if version != VERSION:
        raise Error(f"version is {version}, expected {VERSION}")
    end = HEADER.size + total
    if end > MAX_LEN:
        raise Error(f"length {total} is over the {MAX_LEN} byte limit")
    if end > len(data):
        raise Error(f"length is {total}, but only {len(data) - HEADER.size} bytes follow the header")
    if total < CRC_ENTRY:
        raise Error("no CRC entry")

    desc = {}
    unknown = []
    pos = HEADER.size
    crc_pos = end - CRC_ENTRY
    while pos < crc_pos:
        if pos + 2 > crc_pos:
            raise Error(f"entry at offset {pos} is cut short")
        code, length = data[pos], data[pos + 1]
        value = data[pos + 2:pos + 2 + length]
        if pos + 2 + length > crc_pos:
            raise Error(f"entry at offset {pos} runs into the CRC entry")
        pos += 2 + length

        name = NAMES.get(code)
        if name and name not in desc and not unknown:
            try:
                desc[name] = from_bytes(name, value)
                continue
            except ValueError:
                pass
        if code == CODE_VENDOR_EXT and "board-identity" not in desc and not unknown:
            table = unpack_board_identity(value)
            if table:
                desc["board-identity"] = table
                continue
        unknown.append({"type": code, "hex": value.hex()})

    if data[crc_pos] != CODE_CRC or data[crc_pos + 1] != 4:
        raise Error("the last entry is not a CRC")
    stored = struct.unpack_from(">I", data, crc_pos + 2)[0]
    calculated = binascii.crc32(data[:crc_pos + 2])
    if stored != calculated:
        raise Error(f"CRC is 0x{stored:08x}, calculated 0x{calculated:08x}")
    if unknown:
        desc["unknown"] = unknown
    return desc


def to_toml(desc):
    """Format a description, as returned by decode(), as TOML."""
    lines = []
    for name in FIELDS:
        if name not in desc:
            continue
        value = desc[name]
        if isinstance(value, str):
            value = json.dumps(value)
        elif isinstance(value, datetime.datetime):
            value = value.isoformat()
        lines.append(f"{name} = {value}")
    if "board-identity" in desc:
        lines += ["", "[board-identity]"]
        lines += [f"{key} = {value}" for key, value in desc["board-identity"].items()]
    for item in desc.get("unknown", []):
        lines += ["", "[[unknown]]", f"type = 0x{item['type']:02x}", f"hex = \"{item['hex']}\""]
    return "\n".join(lines) + "\n"


def apply(desc, key, value):
    """Set key to value. A dotted key sets a key of a table."""
    table, dot, sub = key.partition(".")
    if not dot:
        desc[key] = value
        return
    if not isinstance(desc.setdefault(table, {}), dict):
        raise Error(f"{key}: {table} is not a table")
    desc[table][sub] = value


def parse_set(arg):
    key, eq, value = arg.partition("=")
    if not eq or not key:
        raise Error(f"--set {arg}: expected key=value")
    return key, value


def load(path):
    try:
        with open(path, "rb") as f:
            return tomllib.load(f)
    except tomllib.TOMLDecodeError as e:
        raise Error(f"{path}: {e}") from None


def cmd_encode(args):
    base = load(args.description)
    sets = [parse_set(arg) for arg in args.set]

    if args.csv is None:
        if not args.output:
            raise Error("encode needs -o, or --csv and --outdir")
        for key, value in sets:
            apply(base, key, value)
        Path(args.output).write_bytes(encode(base))
        return 0

    if not args.outdir:
        raise Error("--csv needs --outdir")
    images = {}
    macs = {}
    with open(args.csv, newline="") as f:
        reader = csv.DictReader(f)
        for row in reader:
            where = f"{args.csv} line {reader.line_num}"
            desc = copy.deepcopy(base)
            if None in row:
                raise Error(f"{where}: more values than columns")
            for key, value in row.items():
                if value:
                    apply(desc, key, value)
            for key, value in sets:
                apply(desc, key, value)
            try:
                image = encode(desc)
            except Error as e:
                raise Error(f"{where}: {e}") from None
            serial = desc["serial-number"]
            mac = to_bytes("mac-address", desc["mac-address"])
            if serial in images:
                raise Error(f"{where}: serial number {serial} is used twice")
            if mac in macs:
                raise Error(f"{where}: MAC address {desc['mac-address']} is used twice")
            if "/" in serial or serial.startswith("."):
                raise Error(f"{where}: cannot name a file after serial number {serial!r}")
            images[serial] = image
            macs[mac] = serial
    outdir = Path(args.outdir)
    outdir.mkdir(parents=True, exist_ok=True)
    for serial, image in images.items():
        (outdir / f"{serial}.bin").write_bytes(image)
    return 0


def cmd_decode(args):
    sys.stdout.write(to_toml(decode(Path(args.image).read_bytes())))
    return 0


def cmd_check(args):
    """Run the image through the vendored Linux and U-Boot parsers."""
    check = Path(__file__).resolve().parent / "check"
    subprocess.run(["make", "-s", "-C", str(check)], check=True)
    status = 0
    for prog in ("linux-check", "uboot-check"):
        print(f"== {prog}")
        sys.stdout.flush()
        if subprocess.run([str(check / prog), args.image]).returncode:
            print(f"{prog}: image rejected")
            status = 1
    return status


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command", required=True)

    p = sub.add_parser("encode", help="build an image from a description")
    p.add_argument("description", help="TOML description")
    p.add_argument("--set", action="append", default=[], metavar="KEY=VALUE",
                   help="set or override a field, e.g. serial-number=ATL0001")
    p.add_argument("-o", "--output", help="image file to write")
    p.add_argument("--csv", help="write one image for each row of this file")
    p.add_argument("--outdir", help="directory for the images of --csv")
    p.set_defaults(func=cmd_encode)

    p = sub.add_parser("decode", help="check an image and print it as TOML")
    p.add_argument("image")
    p.set_defaults(func=cmd_decode)

    p = sub.add_parser("check", help="run an image through the Linux and U-Boot parsers")
    p.add_argument("image")
    p.set_defaults(func=cmd_check)

    args = ap.parse_args()
    try:
        return args.func(args)
    except (Error, OSError) as e:
        print(f"tlvinfo: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
