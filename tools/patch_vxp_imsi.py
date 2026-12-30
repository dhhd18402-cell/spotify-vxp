#!/usr/bin/env python3
"""Patch VXP IMSI tags using the VXPatch algorithm.

The online tool at https://vxpatch.luxferre.top/ does two things:
  * stores "9" + the 15-digit IMSI (no NUL terminator) in tag 0x12;
  * sets tag 0x02 (app ID) to 0xFFFFFFFF to bypass RSA verification.

It splices the tag in place, preserving the signing-key block and trailer.

Usage:
  python3 tools/patch_vxp_imsi.py [--no-backup] 001010123456789 file1.vxp [...]

Each file is patched in place. A .orig backup is created once unless
--no-backup is used.
"""

import os
import shutil
import struct
import sys

TAG_APP_ID = 0x02
TAG_IMSI = 0x12


def u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def put_u32(data, offset, value):
    struct.pack_into("<I", data, offset, value)


def find_tags(data):
    if len(data) < 16:
        raise ValueError("file too short")
    tags_pos = u32(data, len(data) - 12)
    if not (0 < tags_pos < len(data) - 12):
        raise ValueError("tag offset out of range: %#x" % tags_pos)

    pos = tags_pos
    found = {}
    while pos + 8 <= len(data):
        tag_id = u32(data, pos)
        tag_len = u32(data, pos + 4)
        pos += 8
        if tag_id == 0:
            return tags_pos, found, pos
        if pos + tag_len > len(data):
            raise ValueError("tag %#x overruns file" % tag_id)
        found[tag_id] = (pos, tag_len)
        pos += tag_len
    raise ValueError("tag table has no terminator")


def patch_file(path, imsi, no_backup=False):
    data = bytearray(open(path, "rb").read())
    original_size = len(data)
    tags_pos, tags, _ = find_tags(data)
    if TAG_IMSI not in tags:
        raise ValueError("%s: no IMSI tag" % path)
    if TAG_APP_ID not in tags:
        raise ValueError("%s: no app ID tag" % path)

    patched_imsi = ("9" + imsi).encode("ascii")
    if len(patched_imsi) != 16:
        raise ValueError("expected a 15-digit IMSI, got %r" % imsi)

    # Match the online tool: app ID = 0xFFFFFFFF.
    app_pos, app_len = tags[TAG_APP_ID]
    if app_len != 4:
        raise ValueError("%s: app ID tag is not 4 bytes" % path)
    data[app_pos:app_pos + 4] = b"\xff\xff\xff\xff"

    # Match the online tool: replace the IMSI payload in place.
    imsi_pos, imsi_len = tags[TAG_IMSI]
    put_u32(data, imsi_pos - 4, len(patched_imsi))
    data[imsi_pos:imsi_pos + imsi_len] = patched_imsi

    if not no_backup:
        backup = path + ".orig"
        if not os.path.exists(backup):
            shutil.copy2(path, backup)
    with open(path, "wb") as out:
        out.write(data)

    tags_pos2, tags2, _ = find_tags(data)
    imsi2_pos, imsi2_len = tags2[TAG_IMSI]
    app2_pos, app2_len = tags2[TAG_APP_ID]
    stored = bytes(data[imsi2_pos:imsi2_pos + imsi2_len]).decode("ascii")
    app_id = u32(data, app2_pos)
    print("%s: size %d -> %d, tags_pos %#x, imsi=%r, app_id=%#x" %
          (path, original_size, len(data), tags_pos2, stored, app_id))
    if tags_pos2 != tags_pos:
        raise ValueError("tag offset changed")
    if stored != patched_imsi.decode("ascii"):
        raise ValueError("IMSI verification failed")
    if app_id != 0xFFFFFFFF:
        raise ValueError("app ID verification failed")


def main():
    args = sys.argv[1:]
    no_backup = False
    if args and args[0] == "--no-backup":
        no_backup = True
        args = args[1:]
    if len(args) < 2:
        print("usage: patch_vxp_imsi.py [--no-backup] <15-digit IMSI> <file.vxp> [...]")
        return 2
    imsi = args[0]
    if len(imsi) != 15 or not imsi.isdigit():
        print("error: IMSI must be exactly 15 digits")
        return 2
    for path in args[1:]:
        patch_file(path, imsi, no_backup)
    return 0


if __name__ == "__main__":
    sys.exit(main())
