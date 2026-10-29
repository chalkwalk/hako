# SPDX-License-Identifier: MIT
"""LZ4 blocks (the block format of lz4.org, no frame), our own: apps are kept on the unit's
small disk compressed (LZ4, not deflate: sdk/lz4.h decodes it in a few lines). Standard blocks,
so `lz4` itself reads what this writes, given a frame.

compress(): greedy, a hash of 4 bytes with a short chain of earlier places, 64 KB back, the
format's rules kept (the last 5 bytes literals, no match starting in the last 12).
pack_app(), unpack_app(): an APP.BIN between format 1 (as the flashed loader reads it, and as a
RAM-run over SysEx sends it) and format 2 (the block as LZ4: the launcher unpacks it).
"""
import struct
import sys
import zlib

MIN_MATCH = 4
WINDOW = 65535
CHAIN = 16


def _lengths(n):
    out = bytearray()
    while n >= 255:
        out.append(255)
        n -= 255
    out.append(n)
    return out


def compress(d):
    d = bytes(d)
    n = len(d)
    out = bytearray()
    head = {}                               # 4 bytes -> the places they were seen, newest last
    i = anchor = 0
    limit = n - 12                          # no match starts after this
    while i < limit:
        key = d[i:i + 4]
        best_len = best_off = 0
        cands = head.get(key)
        if cands:
            for j in reversed(cands):
                if i - j > WINDOW:
                    break
                m = 4
                end = n - 5                 # a match ends before the last 5 bytes
                while i + m < end and d[j + m] == d[i + m]:
                    m += 1
                if m > best_len:
                    best_len, best_off = m, i - j
            cands.append(i)
            if len(cands) > CHAIN:
                del cands[0]
        else:
            head[key] = [i]
        if best_len < MIN_MATCH:
            i += 1
            continue
        lit = i - anchor
        ml = best_len - MIN_MATCH
        out.append((min(lit, 15) << 4) | min(ml, 15))
        if lit >= 15:
            out += _lengths(lit - 15)
        out += d[anchor:i]
        out += struct.pack("<H", best_off)
        if ml >= 15:
            out += _lengths(ml - 15)
        for p in range(i + 1, min(i + best_len, limit)):    # what the match covered, for later
            k = d[p:p + 4]
            c = head.setdefault(k, [])
            c.append(p)
            if len(c) > CHAIN:
                del c[0]
        i += best_len
        anchor = i
    lit = n - anchor                        # the last sequence: literals only
    out.append(min(lit, 15) << 4)
    if lit >= 15:
        out += _lengths(lit - 15)
    out += d[anchor:]
    return bytes(out)


def decompress(s, cap=1 << 30):
    """The same checks as sdk/lz4.h: anything malformed raises ValueError."""
    out = bytearray()
    i, n = 0, len(s)
    while i < n:
        t = s[i]
        i += 1
        lit = t >> 4
        if lit == 15:
            while True:
                if i >= n:
                    raise ValueError("cut off in a length")
                b = s[i]
                i += 1
                lit += b
                if b != 255:
                    break
        if lit > n - i or len(out) + lit > cap:
            raise ValueError("literals past the end")
        out += s[i:i + lit]
        i += lit
        if i == n:
            return bytes(out)
        if n - i < 2:
            raise ValueError("cut off in an offset")
        off = s[i] | s[i + 1] << 8
        i += 2
        if off == 0 or off > len(out):
            raise ValueError("an offset before the start")
        m = (t & 15) + MIN_MATCH
        if t & 15 == 15:
            while True:
                if i >= n:
                    raise ValueError("cut off in a length")
                b = s[i]
                i += 1
                m += b
                if b != 255:
                    break
        if len(out) + m > cap:
            raise ValueError("a match past the end")
        for _ in range(m):
            out.append(out[-off])
    raise ValueError("ends without its last literals")


def pack_app(data):
    """An APP.BIN (format 1) as format 2: the block as LZ4, its length at +0x18."""
    magic, fmt, addr, size, entry, crc = struct.unpack_from("<4s5I", data)
    if magic != b"eapp" or fmt != 1 or len(data) != 32 + size:
        raise ValueError("not an APP.BIN of format 1 (hako pack)")
    z = compress(data[32:])
    if decompress(z, size) != data[32:]:
        raise ValueError("lz4: the block does not come back as it went in")
    return struct.pack("<4s6I4x", magic, 2, addr, size, entry, crc, len(z)) + z


def unpack_app(data):
    magic, fmt, addr, size, entry, crc, packed = struct.unpack_from("<4s6I", data)
    if magic != b"eapp" or fmt == 1:
        return data
    block = decompress(data[32:32 + packed], size)
    if len(block) != size or zlib.crc32(block) & 0xFFFFFFFF != crc:
        raise ValueError("an app that does not unpack to its CRC")
    return struct.pack("<4s5I8x", magic, 1, addr, size, entry, crc) + block
