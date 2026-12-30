#!/usr/bin/env python3
"""Validate a packed MRE VXP against its manifest.json.

Checks:
  * the file starts with an ELF header;
  * the tag trailer points at a sane tag offset;
  * required tags exist and match manifest.json;
  * the trailer is well formed.

This is a PC-side packaging check only. It does not prove the app runs on a
phone.

Usage: python3 tools/check_vxp.py PocketLiberty.vxp
"""

import json
import struct
import sys

TAG_VENDOR = 0x01
TAG_NAME = 0x04
TAG_VERSION = 0x05
TAG_REQUIRED_RAM = 0x0F
TAG_IMSI = 0x12
TAG_DESCRIPTION = 0x17
TAG_BACKGROUND = 0x18
TAG_NAME_ARRAY = 0x19


def u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def decode_utf16(payload):
    return payload.decode("utf-16-le", errors="replace").rstrip("\x00")


def decode_ascii(payload):
    return payload.decode("ascii", errors="replace").rstrip("\x00")


def parse_tags(data):
    if len(data) < 16:
        raise ValueError("file too short")
    tags_pos = u32(data, len(data) - 12)
    if not (0 < tags_pos < len(data) - 12):
        raise ValueError("tag offset out of range: %#x" % tags_pos)

    pos = tags_pos
    tags = {}
    while pos + 8 <= len(data):
        tag_id = u32(data, pos)
        tag_len = u32(data, pos + 4)
        pos += 8
        if tag_id == 0:
            break
        if pos + tag_len > len(data):
            raise ValueError("tag %#x overruns file" % tag_id)
        tags[tag_id] = data[pos:pos + tag_len]
        pos += tag_len

    return tags, tags_pos


def main():
    if len(sys.argv) != 2:
        print("usage: check_vxp.py <file.vxp>")
        return 2

    path = sys.argv[1]
    with open(path, "rb") as vxp_file:
        data = vxp_file.read()

    if data[:4] != b"\x7fELF":
        print("FAIL: not an ELF/VXP file")
        return 1

    with open("manifest.json", "r", encoding="utf-8") as manifest_file:
        manifest = json.load(manifest_file)

    tags, tags_pos = parse_tags(data)

    expected = {
        TAG_VENDOR: ("vendor", decode_utf16),
        TAG_NAME: ("name", decode_utf16),
        TAG_VERSION: ("version", lambda p: u32(p, 0)),
        TAG_REQUIRED_RAM: ("required_ram", lambda p: u32(p, 0)),
        TAG_IMSI: ("imsi", decode_ascii),
        TAG_DESCRIPTION: ("description", decode_utf16),
        TAG_BACKGROUND: ("run_in_background", lambda p: u32(p, 0)),
    }

    errors = []
    for tag_id, (key, decoder) in expected.items():
        if tag_id not in tags:
            errors.append("missing tag %#x (%s)" % (tag_id, key))
            continue
        actual = decoder(tags[tag_id])
        wanted = manifest[key]
        # Nokia S30+ expects the VXP IMSI tag to be "9" + the 15-digit IMSI
        # (the VXPatch workaround).  The manifest keeps the real IMSI.
        if key == "imsi" and actual == "9" + wanted:
            continue
        if actual != wanted:
            errors.append("%s: VXP=%r manifest=%r" % (key, actual, wanted))

    if TAG_NAME_ARRAY not in tags:
        errors.append("missing tag 0x19 (app_name_multilang)")

    if u32(data, len(data) - 8) != 0 or u32(data, len(data) - 4) != 0:
        errors.append("trailer reserved bytes are not zero")

    print("file       : %s" % path)
    print("size       : %d bytes" % len(data))
    print("tag offset : %#x" % tags_pos)
    print("name       : %r" % decode_utf16(tags.get(TAG_NAME, b"")))
    print("vendor     : %r" % decode_utf16(tags.get(TAG_VENDOR, b"")))
    print("version    : %r" % u32(tags.get(TAG_VERSION, b"\0\0\0\0"), 0))
    print("required_ram: %r KB" %
          u32(tags.get(TAG_REQUIRED_RAM, b"\0\0\0\0"), 0))
    print("tag count  : %d" % len(tags))

    if errors:
        for error in errors:
            print("FAIL: %s" % error)
        return 1

    print("VXP validation OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
