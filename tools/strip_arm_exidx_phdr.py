#!/usr/bin/env python3
"""Remove the PT_ARM_EXIDX program header from a linked MRE VXP/ELF.

GNU ld emits an additional PT_ARM_EXIDX ("LOPROC+0x1") program header when
libgcc's unwind tables are present (for example, when 64-bit division pulls in
__udivmoddi4).  The working MRE SDK reference app has four program headers and
no PT_ARM_EXIDX.  Keep the ELF section itself (it is harmless) and only
normalise the program-header table so the file matches the loader-tested
layout.

This operates on the post-objcopy VXP before tags are appended.

Usage: python3 tools/strip_arm_exidx_phdr.py build/PocketLiberty.vxp
"""

import struct
import sys

ELF_HDR_PHOFF = 0x1C
ELF_HDR_PHENTSIZE = 0x2A
ELF_HDR_PHNUM = 0x2C
PT_PHDR = 6
PT_ARM_EXIDX = 0x70000001
PHDR_SIZE = 32


def main(path):
    with open(path, "rb") as f:
        data = bytearray(f.read())

    if len(data) < 52 or data[:4] != b"\x7fELF":
        print("not an ELF file: %s" % path)
        return 1
    if data[4] != 1 or data[5] != 1:
        print("expected a 32-bit little-endian ELF: %s" % path)
        return 1

    phoff = struct.unpack_from("<I", data, ELF_HDR_PHOFF)[0]
    phentsize = struct.unpack_from("<H", data, ELF_HDR_PHENTSIZE)[0]
    phnum = struct.unpack_from("<H", data, ELF_HDR_PHNUM)[0]

    if phentsize != PHDR_SIZE:
        print("unexpected program-header size: %d" % phentsize)
        return 1
    if phoff + phentsize * phnum > len(data):
        print("program-header table is outside the file")
        return 1

    entries = []
    removed = 0
    for i in range(phnum):
        off = phoff + i * PHDR_SIZE
        p_type = struct.unpack_from("<I", data, off)[0]
        if p_type == PT_ARM_EXIDX:
            removed += 1
            continue
        entries.append(bytes(data[off:off + PHDR_SIZE]))

    if removed == 0:
        print("no PT_ARM_EXIDX header in %s" % path)
        return 0

    new_phnum = len(entries)
    struct.pack_into("<H", data, ELF_HDR_PHNUM, new_phnum)

    for i, entry in enumerate(entries):
        off = phoff + i * PHDR_SIZE
        data[off:off + PHDR_SIZE] = entry

    # Clear the vacated slots so no loader can accidentally see a stale entry.
    for i in range(new_phnum, phnum):
        off = phoff + i * PHDR_SIZE
        data[off:off + PHDR_SIZE] = b"\x00" * PHDR_SIZE

    # Keep PT_PHDR consistent with the compacted table.
    for i in range(new_phnum):
        off = phoff + i * PHDR_SIZE
        if struct.unpack_from("<I", data, off)[0] == PT_PHDR:
            struct.pack_into("<I", data, off + 16, new_phnum * PHDR_SIZE)
            struct.pack_into("<I", data, off + 20, new_phnum * PHDR_SIZE)
            break

    with open(path, "wb") as f:
        f.write(data)

    print("removed %d PT_ARM_EXIDX header(s); program headers: %d -> %d" %
          (removed, phnum, new_phnum))
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("usage: strip_arm_exidx_phdr.py <vxp>")
        sys.exit(2)
    sys.exit(main(sys.argv[1]))
