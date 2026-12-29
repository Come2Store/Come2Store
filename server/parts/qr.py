# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
"""The QR code with the address of the remote."""

import re

from .common import Problem


def qr_code(text):
    """A QR code as a list of rows of zeros and ones (byte mode, correction M, versions 1-4: up to 62 characters)."""
    data = text.encode("utf-8")
    # version: (data bytes in a block, blocks, correction bytes in a block)
    version, (size, blocks, ecc) = next(
        (
            (v, k)
            for v, k in ((1, (16, 1, 10)), (2, (28, 1, 16)), (3, (44, 1, 26)), (4, (32, 2, 18)))
            if len(data) + 2 <= k[0] * k[1]
        ),
        (0, (0, 0, 0)),
    )
    if not version:
        raise Problem("The address is too long for a QR code", 500)
    total, n = size * blocks, 17 + 4 * version

    # 1. data: mode, length, content, padding
    bits = "0100" + format(len(data), "08b") + "".join(format(b, "08b") for b in data) + "0000"
    bits = bits[: total * 8].ljust(-(-min(len(bits), total * 8) // 8) * 8, "0")
    words = [int(bits[i : i + 8], 2) for i in range(0, len(bits), 8)]
    words += [(0xEC, 0x11)[i % 2] for i in range(total - len(words))]

    # 2. error correction: the remainder of dividing polynomials in GF(256)
    exp, log = [0] * 512, [0] * 256
    x = 1
    for i in range(255):
        exp[i], log[x] = x, i
        x = x << 1 ^ (0x11D if x & 0x80 else 0)
    exp[255:510] = exp[:255]
    mul = lambda a, b: exp[log[a] + log[b]] if a and b else 0
    gen = [1]
    for i in range(ecc):
        gen = [a ^ mul(b, exp[i]) for a, b in zip(gen + [0], [0] + gen)]
    parts, checks = [words[i * size : (i + 1) * size] for i in range(blocks)], []
    for part in parts:
        rest = part + [0] * ecc
        for i in range(size):
            k = rest[i]
            for j, g in enumerate(gen):
                rest[i + j] ^= mul(g, k)
        checks.append(rest[size:])
    stream = [w for group in (parts, checks) for row in zip(*group) for w in row]
    bits = "".join(format(w, "08b") for w in stream)

    # 3. fixed patterns: three eyes, rulers, the small eye, room for the format description
    grid = [[None] * n for _ in range(n)]
    for r0, c0 in ((0, 0), (0, n - 7), (n - 7, 0)):
        for r in range(-1, 8):
            for c in range(-1, 8):
                if 0 <= r0 + r < n and 0 <= c0 + c < n:
                    ring = max(abs(r - 3), abs(c - 3))
                    grid[r0 + r][c0 + c] = int(ring != 2 and ring != 4)
    for i in range(8, n - 8):
        grid[6][i] = grid[i][6] = (i + 1) % 2
    if version > 1:
        for r in range(-2, 3):
            for c in range(-2, 3):
                grid[n - 7 + r][n - 7 + c] = int(max(abs(r), abs(c)) != 1)
    spots = (
        [(8, i) for i in (0, 1, 2, 3, 4, 5, 7, 8)] + [(i, 8) for i in (7, 5, 4, 3, 2, 1, 0)],
        [(n - 1 - i, 8) for i in range(7)] + [(8, n - 8 + i) for i in range(8)],
    )
    for r, c in spots[0] + spots[1]:
        grid[r][c] = 0
    grid[n - 8][8] = 1

    # 4. data in a snake from the bottom right corner
    free, c = [], n - 1
    up = True
    while c > 0:
        c -= c == 6
        for r in range(n - 1, -1, -1) if up else range(n):
            free += [(r, k) for k in (c, c - 1) if grid[r][k] is None]
        up, c = not up, c - 2
    for (r, c), b in zip(free, bits.ljust(len(free), "0")):
        grid[r][c] = int(b)

    # 5. the mask that makes the code easiest to read
    masks = (
        lambda r, c: (r + c) % 2,
        lambda r, c: r % 2,
        lambda r, c: c % 3,
        lambda r, c: (r + c) % 3,
        lambda r, c: (r // 2 + c // 3) % 2,
        lambda r, c: r * c % 2 + r * c % 3,
        lambda r, c: (r * c % 2 + r * c % 3) % 2,
        lambda r, c: ((r + c) % 2 + r * c % 3) % 2,
    )
    best = None
    for number, mask in enumerate(masks):
        g = [row[:] for row in grid]
        for r, c in free:
            g[r][c] ^= int(mask(r, c) == 0)
        code = number << 10  # correction M is 00, then three bits of the mask and ten check bits
        for i in range(4, -1, -1):
            code ^= (0x537 << i) if code >> (i + 10) & 1 else 0
        code = (number << 10 | code) ^ 0x5412
        for spot in spots:
            for i, (r, c) in enumerate(spot):
                g[r][c] = code >> (14 - i) & 1
        lines = ["".join(map(str, row)) for row in g] + ["".join(map(str, col)) for col in zip(*g)]
        score = sum(len(m.group()) - 2 for line in lines for m in re.finditer(r"0{5,}|1{5,}", line))
        score += sum(40 for line in lines for p in ("10111010000", "00001011101") if p in line)
        score += sum(
            3
            for r in range(n - 1)
            for c in range(n - 1)
            if g[r][c] == g[r][c + 1] == g[r + 1][c] == g[r + 1][c + 1]
        )
        score += abs(sum(map(sum, g)) * 20 // (n * n) - 10) * 10
        if best is None or score < best[0]:
            best = (score, g)
    return best[1]
