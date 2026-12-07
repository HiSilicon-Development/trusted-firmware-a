#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Prepare explicitly supplied C51 firmware and the CV200 warm-reset bridge."""

import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile

C51_SHA256 = "1ae4b66809f09bce59469c71bcba649856c66f9bcd24366cf0f5b741697959e0"
C51_BYTES = 21468
HERE = Path(__file__).resolve().parent


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--c51-firmware", type=Path, required=True)
    p.add_argument("--output", type=Path, required=True)
    a = p.parse_args()
    firmware = a.c51_firmware.read_bytes()
    if len(firmware) != C51_BYTES or hashlib.sha256(firmware).hexdigest() != C51_SHA256:
        p.error("requires the exact DVB-IP CV200 C51 firmware (21468 bytes, SHA-256 " + C51_SHA256 + ")")
    with tempfile.TemporaryDirectory(prefix="dvbip1006-cvpm-") as temp:
        obj, elf, binary = (Path(temp) / f"cvpm-wake32.{ext}" for ext in ("o", "elf", "bin"))
        subprocess.run(["clang", "--target=armv7a-linux-gnueabi", "-c", "-o", obj,
                        HERE / "cvpm-wake32.S"], check=True)
        subprocess.run(["ld.lld", "-m", "armelf_linux_eabi", "--build-id=none", "-Ttext=0",
                        "-e", "_start", "-o", elf, obj], check=True)
        subprocess.run(["llvm-objcopy", "-O", "binary", elf, binary], check=True)
        bridge = binary.read_bytes()
    if not 0 < len(bridge) <= 256:
        p.error("CV200 wake bridge exceeds its reviewed size bound")
    words = struct.unpack(f"<{C51_BYTES // 4}I", firmware)
    a.output.mkdir(parents=True, exist_ok=False)
    (a.output / "cvpm-c51.inc").write_text("".join(
        ",".join(f"0x{v:08x}" for v in words[i:i + 8]) + ",\n"
        for i in range(0, len(words), 8)))
    (a.output / "cvpm-wake32.inc").write_text("".join(
        ".byte " + ",".join(f"0x{v:02x}" for v in bridge[i:i + 16]) + "\n"
        for i in range(0, len(bridge), 16)))


if __name__ == "__main__":
    main()
