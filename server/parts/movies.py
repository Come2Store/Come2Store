# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
"""Reading movies (.mp4, .mkv), subtitles and episode numbers."""

import os
import re
import struct


def read_mp4(path):
    """Length of a movie and whether the PS4 player accepts it: (seconds, reason or empty text)."""
    size = os.path.getsize(path)

    def boxes(buf, pos, end):
        while pos + 8 <= end:
            n, kind = struct.unpack_from(">I4s", buf, pos)
            head = 8
            if n == 1:
                n, head = struct.unpack_from(">Q", buf, pos + 8)[0], 16
            elif n == 0:
                n = end - pos
            if n < head:
                return
            yield kind, pos + head, min(pos + n, end)
            pos += n

    moov = None
    with open(path, "rb") as f:
        pos = 0
        while pos + 8 <= size:  # the top-level boxes: we jump from header to header
            f.seek(pos)
            h = f.read(16)
            n, kind = struct.unpack_from(">I4s", h, 0)
            if n == 1:
                n = struct.unpack_from(">Q", h, 8)[0]
            elif n == 0:
                n = size - pos
            if pos == 0 and kind not in (b"ftyp", b"moov", b"free", b"wide", b"mdat"):
                return 0, "This is not an MP4 file"
            if n < 8 or pos + n > size:
                return 0, "The file is incomplete (still copying, or only partly downloaded)"
            if kind == b"moov" and moov is None:
                if n > 64 << 20:
                    return 0, "The MP4 file is damaged"
                f.seek(pos)
                moov = f.read(n)
            pos += n
    if not moov or len(moov) < 16:
        return 0, "The file is incomplete (still copying, or only partly downloaded)"
    secs, video, why = 0, [], ""
    for kind, a, b in boxes(moov, 8, len(moov)):
        if kind == b"mvhd":
            scale, dur = (
                struct.unpack_from(">IQ", moov, a + 20)
                if moov[a]
                else struct.unpack_from(">II", moov, a + 12)
            )
            secs = dur / scale if scale else 0
        if kind != b"trak":
            continue
        for k2, a2, b2 in boxes(moov, a, b):
            if k2 != b"mdia":
                continue
            hdlr, stsd = b"", None
            for k3, a3, b3 in boxes(moov, a2, b2):
                if k3 == b"hdlr":
                    hdlr = moov[a3 + 8 : a3 + 12]
                elif k3 == b"minf":
                    for k4, a4, b4 in boxes(moov, a3, b3):
                        if k4 == b"stbl":
                            stsd = next(((x, y) for k5, x, y in boxes(moov, a4, b4) if k5 == b"stsd"), None)
            if not stsd:
                continue
            for codec, x, y in boxes(moov, stsd[0] + 8, stsd[1]):
                if hdlr == b"vide":
                    w, h = struct.unpack_from(">HH", moov, x + 24)
                    video.append((codec, w, h))
                break
    if not video:
        why = "This file has no video"
    else:
        codec, w, h = video[0]
        if codec == b"av01":
            why = "AV1 video, the PS4 can't play this format"
        elif w > 1920 or h > 1200:
            why = "The picture is too large, 1920x1080 at most"
    return secs, why


def read_mkv(path):
    """Length of MKV or WebM from the header: (seconds, reason or empty text)."""
    with open(path, "rb") as f:
        b = f.read(1 << 20)
    if b[:4] != b"\x1a\x45\xdf\xa3":
        return 0, "The file is incomplete or damaged"

    def number(pos, keep):
        first = b[pos]
        n = 9 - first.bit_length() if first else 9
        v = int.from_bytes(b[pos : pos + n], "big")
        return (v if keep else v & ((1 << 7 * n) - 1)), n

    def walk(pos, end):
        while pos < min(end, len(b) - 12):
            kind, n = number(pos, True)
            size, m = number(pos + n, False)
            start = pos + n + m
            if size == (1 << 7 * m) - 1:  # size unknown: to the end
                size = end - start
            yield kind, start, start + size
            pos = start + size

    secs, why = 0, ""
    for kind, a, z in walk(0, os.path.getsize(path)):
        if kind != 0x18538067:
            continue
        for k2, a2, z2 in walk(a, z):
            if k2 == 0x1549A966:
                scale, dur = 1000000, 0
                for k3, a3, z3 in walk(a2, z2):
                    if k3 == 0x2AD7B1:
                        scale = int.from_bytes(b[a3:z3], "big")
                    elif k3 == 0x4489 and z3 - a3 in (4, 8):
                        dur = struct.unpack(">f" if z3 - a3 == 4 else ">d", b[a3:z3])[0]
                secs = dur * scale / 1e9
            elif k2 == 0x1654AE6B and b"V_AV1" in b[a2:z2]:
                why = "AV1 video, the PS4 can't play this format"
            elif k2 == 0x1F43B675:
                break
        break
    return secs if 0 < secs < 1e6 else 0, why


SUB_EXT = (".srt", ".pl.srt", ".pol.srt", ".txt", ".sub")


def subtitles(film):
    """Subtitles lying next to the movie (SRT or MicroDVD), always as UTF-8. None when there are none."""
    base = os.path.splitext(film)[0]
    for ext in SUB_EXT:
        try:
            if os.path.getsize(base + ext) > 4 << 20:
                continue
            with open(base + ext, "rb") as f:
                raw = f.read()
        except OSError:
            continue
        if raw[:2] in (b"\xff\xfe", b"\xfe\xff"):
            text = raw.decode("utf-16", "replace")
        else:
            try:
                text = raw.decode("utf-8-sig")
            except UnicodeDecodeError:
                text = raw.decode("cp1250", "replace")
        if "-->" in text or re.match(r"\s*\{\d+\}\{\d+\}", text):
            return text.replace("\0", "").encode("utf-8")
    return None


def episode(title, folders):
    """Series, season and episode from the file name (S01E02, 1x02, odc. 2). None when it is an ordinary movie."""
    season = 1
    for f in list(folders):  # a "Season 2" folder only tells the season
        m = re.fullmatch(r"(?i)(?:season|sezon|s)[ ._-]*(\d{1,2})", f.strip())
        if m:
            season = int(m.group(1))
            folders = [x for x in folders if x != f]
    home = folders[-1].strip() if folders else ""
    for pattern in (
        r"(?i)^(.*?)[\s._\-\[(]*\bs(\d{1,2})[\s._-]*[eo](\d{1,3})(?!\d)",
        r"^(.*?)[\s._\-\[(]*(?<!\d)(\d{1,2})x(\d{2,3})(?!\d)",
        r"(?i)^(.*?)[\s._\-\[(]*\b(?:episode|ep|odcinek|odc)[\s._]*()(\d{1,3})(?!\d)",
    ):
        m = re.match(pattern, title)
        if m:
            name = m.group(1).strip(" -._[(") or home
            return (name, int(m.group(2) or season), int(m.group(3))) if name else None
    m = re.match(r"^(\d{1,3})(?:[\s._-]|$)", title)  # "05 Title" counts only in a series folder
    return (home, season, int(m.group(1))) if m and home else None
