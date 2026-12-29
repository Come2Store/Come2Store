# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
"""Reading PS4 packages (.pkg): title, version, icon."""

import os
import re
import struct

from .common import OWN_ID, Problem


def parse_sfo(blob):
    if blob[:4] != b"\x00PSF":
        return {}
    keys, data, count = struct.unpack_from("<III", blob, 8)
    out = {}
    for i in range(count):
        key_off, fmt, length, _max, data_off = struct.unpack_from("<HHIII", blob, 20 + i * 16)
        start = keys + key_off
        key = blob[start : blob.index(b"\0", start)].decode("ascii", "replace")
        raw = blob[data + data_off : data + data_off + length]
        out[key] = (
            struct.unpack("<I", raw[:4])[0]
            if fmt == 0x0404
            else raw.split(b"\0")[0].decode("utf-8", "replace")
        )
    return out


def read_pkg(path):
    """Data from param.sfo and the PNG icon (or None)."""
    size = os.path.getsize(path)
    with open(path, "rb") as f:
        head = f.read(0x1000)
        if len(head) < 0x1000 or head[:4] != b"\x7fCNT":
            raise Problem("This is not a PS4 package")
        declared = struct.unpack_from(">Q", head, 0x430)[0]
        if declared > size:
            raise Problem("The file is incomplete (still copying, or only partly downloaded)")
        count = struct.unpack_from(">I", head, 0x10)[0]
        table = struct.unpack_from(">I", head, 0x18)[0]
        blobs = {}
        if 0 < count < 4096:
            f.seek(table)
            entries = f.read(32 * count)
            for i in range(len(entries) // 32):
                eid, _n, _f1, _f2, off, length = struct.unpack_from(">6I", entries, i * 32)
                if eid in (0x1000, 0x1200) and off + length <= size and length < 16 << 20:
                    f.seek(off)
                    blobs[eid] = f.read(length)
    try:
        meta = parse_sfo(blobs.get(0x1000, b""))
    except (struct.error, ValueError):
        meta = {}
    if not meta.get("TITLE_ID"):
        meta["TITLE_ID"] = head[0x40:0x64].decode("ascii", "ignore")[7:16]
    icon = blobs.get(0x1200)
    return meta, icon if icon and icon[:8] == b"\x89PNG\r\n\x1a\n" else None


def describe(path):
    """A package -> a dict, or Problem if it is not fit for the store."""
    meta, icon = read_pkg(path)
    kind = str(meta.get("CATEGORY", "")).lower()
    if kind.startswith("gp"):
        raise Problem("This is a game update. Install it with Package Installer in GoldHEN.")
    if kind.startswith("ac"):
        raise Problem("This is game DLC. Install it with Package Installer in GoldHEN.")
    tid = re.sub(r"[^A-Za-z0-9_-]", "", str(meta.get("TITLE_ID", "")))
    if not tid:
        raise Problem("The package has no app ID")
    if tid == OWN_ID:
        raise Problem("This is Come2Store itself. Drop it on this page and the PS4 will get the new version.")
    fw = meta.get("SYSTEM_VER") or 0
    fw = fw if isinstance(fw, int) else 0
    return {
        "id": tid,
        "title": str(meta.get("TITLE") or os.path.splitext(os.path.basename(path))[0]),
        "version": str(meta.get("APP_VER") or meta.get("VERSION") or "1.00"),
        "fw": "%x.%02x+" % (fw >> 24 & 0xFF, fw >> 16 & 0xFF) if fw else "",
        "icon": icon,
    }
