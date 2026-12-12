#!/usr/bin/env python3
"""Set the Classic Mac Finder kHasBundle (0x2000) flag on Retro68 build outputs.

Retro68's Rez emits the BNDL/FREF/icon resources cleanly but leaves fdFlags=0x0000.
Mac OS 8.1 Finder only loads custom BNDL icons when kHasBundle (0x2000) is set
and kHasBeenInited (0x0100) is clear.
"""

import os
import struct
import sys


def macbinary_crc(data: bytes) -> int:
    crc = 0
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def patch_macbinary(path: str) -> None:
    if not os.path.exists(path):
        return
    with open(path, "r+b") as f:
        hdr = bytearray(f.read(128))
        if len(hdr) < 128 or hdr[65:73] != b"APPLSCIM":
            raise RuntimeError(f"{path}: unexpected MacBinary type/creator {bytes(hdr[65:73])!r}")
        # Byte 73 is high byte of fdFlags: bit 5 (0x20) = kHasBundle, bit 0 (0x01) = kHasBeenInited
        hdr[73] = (hdr[73] | 0x20) & ~0x01
        # Mark as valid MacBinary II (version 129, min version 129) so classic Mac
        # decoders (IE 3.01, StuffIt) honor the extended header & CRC cleanly.
        hdr[122] = 129
        hdr[123] = 129
        crc = macbinary_crc(bytes(hdr[:124]))
        hdr[124:126] = struct.pack(">H", crc)
        f.seek(0)
        f.write(hdr)


def patch_hfs_dsk(path: str) -> None:
    if not os.path.exists(path):
        return
    with open(path, "r+b") as f:
        data = bytearray(f.read())
        idx = data.find(b"APPLSCIM")
        if idx == -1:
            raise RuntimeError(f"{path}: could not locate APPLSCIM FInfo record")
        # HFS FInfo: fdType (4) + fdCreator (4) + fdFlags (2)
        fd_flags = struct.unpack(">H", data[idx + 8:idx + 10])[0]
        fd_flags = (fd_flags | 0x2000) & ~0x0100
        data[idx + 8:idx + 10] = struct.pack(">H", fd_flags)
        f.seek(0)
        f.write(data)


def patch_appledouble(path: str) -> None:
    if not os.path.exists(path):
        return
    with open(path, "r+b") as f:
        data = bytearray(f.read())
        if len(data) < 26 or struct.unpack(">I", data[:4])[0] != 0x00051607:
            return
        num_entries = struct.unpack(">H", data[24:26])[0]
        for i in range(num_entries):
            pos = 26 + i * 12
            entry_id, offset, length = struct.unpack(">III", data[pos:pos + 12])
            if entry_id == 9 and length >= 10 and data[offset:offset + 8] == b"APPLSCIM":
                fd_flags = struct.unpack(">H", data[offset + 8:offset + 10])[0]
                fd_flags = (fd_flags | 0x2000) & ~0x0100
                data[offset + 8:offset + 10] = struct.pack(">H", fd_flags)
                f.seek(0)
                f.write(data)
                return


def main() -> None:
    build_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "..", "build"
    )
    patch_macbinary(os.path.join(build_dir, "ScimitarHarness.bin"))
    patch_hfs_dsk(os.path.join(build_dir, "ScimitarHarness.dsk"))
    patch_appledouble(os.path.join(build_dir, "%ScimitarHarness.ad"))


if __name__ == "__main__":
    main()
