#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Sync an ESP-Shoal asset pack directly to a board's microSD card over serial."""

import argparse
import re
import struct
import sys
import time
import zlib
from pathlib import Path

ANSI = re.compile(r"\x1b\[[0-?]*[ -/]*[@-~]")


def open_device(port, baud=115200):
    try:
        import serial
    except ImportError as exc:
        raise RuntimeError("Install USB support with: python -m pip install pyserial") from exc

    ser = serial.Serial(baudrate=baud, timeout=0.05, write_timeout=5, exclusive=True)
    ser.port = port
    ser.dtr = ser.rts = False
    ser.open()
    return ser


def read_token(ser, prefixes, timeout=10, on_line=None):
    prefixes = (prefixes,) if isinstance(prefixes, str) else tuple(prefixes)
    deadline = time.monotonic() + timeout
    line = bytearray()
    while time.monotonic() < deadline:
        # Keep a coalesced ACK and SDPUT_OK available as separate replies.
        chunk = ser.read_until(b"\n", size=1024)
        line.extend(chunk)
        if chunk.endswith(b"\n"):
            raw = ANSI.sub("", line.decode("utf-8", errors="replace")).strip()
            line.clear()
            reply = raw.partition("shoal: ")[2] if "shoal: " in raw else raw
            if raw and on_line:
                on_line(raw)
            if reply.startswith(prefixes):
                return reply
        elif len(line) > 4096:
            line.clear()
    raise TimeoutError(f"Timed out waiting for {'/'.join(prefixes)}")


def send_blocks(ser, data, error_reply, on_line=None):
    """Retry only blocks explicitly rejected by the receiver."""
    for pos in range(0, len(data), 4096):
        block = data[pos:pos + 4096]
        payload = block + struct.pack("<I", zlib.crc32(block))
        for _ in range(4):
            ser.write(payload)
            ack = read_token(ser, ("ACK", "NAK", error_reply), on_line=on_line)
            if ack == "ACK":
                break
            if ack != "NAK":
                raise ValueError(f"Write failed at offset {pos}: {ack}")
        else:
            raise ValueError(f"Too many NAK retries at offset {pos}")


def sync_pack(port, baud, pack_dir: Path, reload_after=True, fast_baud=0):
    def included(path):
        rel = path.relative_to(pack_dir)
        return (path.is_file() and not path.is_symlink() and
                rel.parts[0].lower() not in ("save", ".shoal-sync") and
                path.name.lower() not in ("aquarium.sav", "aquarium.bak", "aquarium.tmp"))

    files = sorted((p for p in pack_dir.rglob("*") if included(p)),
                   key=lambda p: (p.relative_to(pack_dir).as_posix() == "pack.bin", p))
    for fp in files:
        rel = fp.relative_to(pack_dir).as_posix()
        if (len(rel) > 159 or not rel.isascii() or
                any(not (c.isalnum() or c in "-_./") for c in rel) or
                any(part.endswith(".") for part in rel.split("/"))):
            raise ValueError(f"Unsupported SD pack filename: {rel}")
    if not files:
        raise FileNotFoundError(f"No pack files found in {pack_dir}")
    total_bytes = sum(p.stat().st_size for p in files)
    print(f"Syncing {len(files)} files ({total_bytes / 1048576:.2f} MiB) to {port} @ {fast_baud or baud}...")

    with open_device(port, baud) as ser:
        ser.reset_input_buffer()
        # Drain any boot banner (including 1.5s SD pack load pause) until SHOAL_READY or quiet.
        t_quiet = time.monotonic()
        boot_deadline = t_quiet + 15
        while time.monotonic() < boot_deadline and time.monotonic() - t_quiet < 2.5:
            line = ser.readline().decode("utf-8", errors="ignore").strip()
            if line:
                t_quiet = time.monotonic()
                if "SHOAL_READY" in line:
                    time.sleep(0.15)
                    break
        ser.reset_input_buffer()
        if fast_baud and fast_baud != baud:
            ser.write(f"\nbaud {fast_baud}\n".encode("ascii"))
            ser.flush()
            resp = read_token(ser, ("BAUD_OK",), timeout=4.0)
            time.sleep(0.08)
            ser.baudrate = fast_baud
            ser.reset_input_buffer()
            print(f"Switched UART to {fast_baud} baud ({resp})")
        ser.write(b"\nsdinfo\n")
        ser.flush()
        time.sleep(0.2)
        sent_total = 0
        t_start = time.monotonic()

        try:
            for idx, fp in enumerate(files, 1):
                rel = fp.relative_to(pack_dir).as_posix()
                data = fp.read_bytes()
                crc = zlib.crc32(data) & 0xFFFFFFFF

                resp = None
                for _ in range(3):
                    ser.reset_input_buffer()
                    ser.write(f"\nsdstat {rel}\n".encode("ascii"))
                    ser.flush()
                    try:
                        resp = read_token(ser, ("SDSTAT ",), timeout=4.0)
                        break
                    except TimeoutError:
                        time.sleep(0.15)
                if resp is None:
                    raise TimeoutError(f"sdstat timeout on {rel}")
                parts = resp.split()
                if len(parts) == 2 and parts[1] != "MISSING":
                    raise RuntimeError(f"Cannot inspect {rel}: {resp}")
                if len(parts) == 3 and int(parts[1]) == len(data) and int(parts[2], 16) == crc:
                    sent_total += len(data)
                    print(f"  [{idx:2d}/{len(files)}] SKIP  {rel} ({len(data)/1024:.1f} KiB verified)")
                    continue

                ser.write(f"sdput {rel} {len(data)} {crc:08x}\n".encode("ascii"))
                ser.flush()
                resp = read_token(ser, ("SDPUT_READY", "SDPUT_ERR"), timeout=10.0)
                if not resp.startswith("SDPUT_READY"):
                    raise RuntimeError(f"Board rejected {rel}: {resp}")

                send_blocks(ser, data, "SDPUT_ERR")
                done = read_token(ser, ("SDPUT_OK", "SDPUT_ERR"), timeout=10.0)
                if done != "SDPUT_OK":
                    raise RuntimeError(f"Final verify failed for {rel}: {done}")
                sent_total += len(data)
                dt = max(0.01, time.monotonic() - t_start)
                print(
                    f"  [{idx:2d}/{len(files)}] SENT  {rel} ({len(data)/1024:.1f} KiB) "
                    f"[{sent_total*100/total_bytes:.1f}%, {sent_total/1024/dt:.0f} KiB/s]"
                )

            if reload_after:
                ser.write(b"sdreload\n")
                ser.flush()
                answer = read_token(ser, ("SDRELOAD ", "SD_PACK_READY ", "No pack found in "), timeout=30.0)
                if answer != "SDRELOAD OK" and not answer.startswith("SD_PACK_READY "):
                    raise RuntimeError(f"Pack could not be activated: {answer}")
                print("Pack activated.")
        finally:
            if fast_baud and fast_baud != baud:
                time.sleep(0.1)
                ser.write(f"\nbaud {baud}\n".encode("ascii"))
                ser.flush()
                time.sleep(0.15)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--port", required=True, help="Board serial port")
    p.add_argument("--baud", type=int, default=115200)
    p.add_argument("--fast-baud", type=int, default=0, help="Temporarily boost UART baud rate during sync")
    p.add_argument("--pack", type=Path, default=Path(__file__).resolve().parents[1] / "assets/pack")
    p.add_argument("--no-reload", action="store_true")
    args = p.parse_args()
    sync_pack(args.port, args.baud, args.pack.resolve(), reload_after=not args.no_reload, fast_baud=args.fast_baud)


if __name__ == "__main__":
    main()
