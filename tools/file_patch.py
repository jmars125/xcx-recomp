"""File patches for mods (docs/file-patches.md): change a file of the game's archive without shipping it.

    python tools/file_patch.py make GAME_COPY CHANGED OUT.xpatch   the patch that turns GAME_COPY into CHANGED
    python tools/file_patch.py apply GAME_COPY PATCH OUT          the file a patch makes (what the game will read)
    python tools/file_patch.py check GAME_COPY PATCH              that it applies, and that it holds none of the game's
                                                                  content (no run of its added bytes is in GAME_COPY)

A patch copies runs of the game's bytes by offset and adds only bytes the game's copy doesn't have: `make` copies
every run of MIN_COPY bytes or more that the game's copy has anywhere, so what it adds holds no run that long from
the game's file. The runtime (runtime/file_patch.c) reads the same layout:
  0 "XPAT", 4 u32 version 1, 8 u32 size and 12 u64 FNV-1a of the game's copy, 20 u32 size and 24 u64 FNV-1a of the
  result, then operations: 1 = copy (u32 offset, u32 length), 2 = add (u32 length, the bytes).
"""
import struct
import sys
from array import array

MIN_COPY = 8
HEAD = 32


def fnv64(d):
    h = 0xcbf29ce484222325
    for b in d:
        h = ((h ^ b) * 0x100000001b3) & 0xffffffffffffffff
    return h


NONE = 0xffffffff
CHAIN = 64          # places of one 8-byte run looked at (long runs of one byte have many)
SEQUENTIAL = 32     # a match this long right after the last copy is taken without looking elsewhere


def _index(src):
    """For each 8-byte run of src: its last offset (a dict) and, per offset, the previous one with the same run."""
    head, chain = {}, array('I', [NONE]) * max(len(src) - MIN_COPY + 1, 0)
    for i in range(len(src) - MIN_COPY + 1):
        w = src[i:i + MIN_COPY]
        prev = head.get(w)
        if prev is not None:
            chain[i] = prev
        head[w] = i
    return head, chain


def _extend(src, dst, off, i, n):
    """How far src[off:] and dst[i:] agree, given that the first n bytes do: slice compares of growing length."""
    lim, step = min(len(src) - off, len(dst) - i), 64
    while n < lim:
        s = min(step, lim - n)
        if src[off + n:off + n + s] == dst[i + n:i + n + s]:
            n += s
            step *= 2
        elif s == 1:
            break
        else:
            step = s // 2
    return n


def _ops(src, dst):
    head, chain = _index(src)
    ops, add, i, after = [], bytearray(), 0, -1
    while i < len(dst):
        w = dst[i:i + MIN_COPY]
        best_off, best_len = -1, 0
        if 0 <= after and src[after:after + MIN_COPY] == w:   # the game's bytes going on from the last copy
            best_off, best_len = after, _extend(src, dst, after, i, MIN_COPY)
        off = head.get(w) if best_len < SEQUENTIAL and len(w) == MIN_COPY else None
        for _ in range(CHAIN):
            if off is None or off == NONE or i + best_len == len(dst):
                break
            if off != best_off:
                n = _extend(src, dst, off, i, MIN_COPY)
                if n > best_len:
                    best_off, best_len = off, n
            off = chain[off]
        if best_len >= MIN_COPY:
            if add:
                ops.append((2, bytes(add)))
                add = bytearray()
            ops.append((1, best_off, best_len))
            i += best_len
            after = best_off + best_len
        else:
            add.append(dst[i])
            i += 1
            after = -1
    if add:
        ops.append((2, bytes(add)))
    return ops


def _join(ops, src_n, src_hash, dst_n, dst_hash):
    out = bytearray(b'XPAT' + struct.pack('<IIQIQ', 1, src_n, src_hash, dst_n, dst_hash))
    for op in ops:
        out += struct.pack('<BII', 1, op[1], op[2]) if op[0] == 1 else struct.pack('<BI', 2, len(op[1])) + op[1]
    return bytes(out)


def _rebuilt(src, ops):
    return b''.join(src[op[1]:op[1] + op[2]] if op[0] == 1 else op[1] for op in ops)


def make(src, dst):
    """The patch that turns src into dst. Every 8-byte run of dst that src has anywhere is copied by offset, so the
    bytes it adds hold no such run of src."""
    ops = _ops(src, dst)
    if _rebuilt(src, ops) != dst:   # the operations themselves, without hashing the result a second time
        raise AssertionError('the patch does not make the changed copy')
    return _join(ops, len(src), fnv64(src), len(dst), fnv64(dst))


OUT_MAX = (1 << 30) - 1   # the largest result the runtime makes (runtime/file_patch.c)


def ops_of(patch):
    """The operations of a patch; ValueError for one the runtime refuses (a cut-off operation, an unknown one)."""
    if len(patch) < HEAD or patch[:4] != b'XPAT' or struct.unpack_from('<I', patch, 4)[0] != 1:
        raise ValueError('not a file patch of version 1')
    at, ops = HEAD, []
    while at < len(patch):
        if patch[at] == 1 and len(patch) - at >= 9:
            ops.append((1,) + struct.unpack_from('<II', patch, at + 1))
            at += 9
        elif patch[at] == 2 and len(patch) - at >= 5:
            n = struct.unpack_from('<I', patch, at + 1)[0]
            if n > len(patch) - at - 5:
                raise ValueError("damaged (its operations don't make the file it names)")
            ops.append((2, patch[at + 5:at + 5 + n]))
            at += 5 + n
        else:
            raise ValueError("damaged (its operations don't make the file it names)")
    return ops


def apply(src, patch):
    """The file a patch makes from src, refusing exactly what the runtime's file_patch_apply refuses."""
    ops = ops_of(patch)
    ssize, sh, dsize, dh = struct.unpack_from('<IQIQ', patch, 8)
    if ssize != len(src) or sh != fnv64(src):
        raise ValueError('made from another copy of the file')
    if dsize > OUT_MAX:
        raise ValueError('damaged (a result of %d bytes)' % dsize)
    out = bytearray()
    for op in ops:
        piece = op[1] if op[0] == 2 else None
        n = len(piece) if piece is not None else op[2]
        if (op[0] == 1 and op[1] + op[2] > len(src)) or n > dsize - len(out):
            raise ValueError("damaged (its operations don't make the file it names)")
        out += piece if piece is not None else src[op[1]:op[1] + op[2]]
    if len(out) != dsize or fnv64(out) != dh:
        raise ValueError("damaged (its operations don't make the file it names)")
    return bytes(out)


def longest_game_run(src, patch):
    """The longest run of the patch's added bytes that the game's copy also has, counted up to MIN_COPY (MIN_COPY
    means that long or longer). Looks runs of one length up in a set of the game's runs of that length."""
    added = [op[1] for op in ops_of(patch) if op[0] == 2]
    best = 0
    while best < MIN_COPY:
        n = best + 1
        if not any(len(d) >= n for d in added):
            break
        runs = {src[i:i + n] for i in range(len(src) - n + 1)}
        if not any(d[i:i + n] in runs for d in added for i in range(len(d) - n + 1)):
            break
        best = n
    return best


def main(argv):
    try:
        return run(argv)
    except ValueError as e:   # a patch the runtime would refuse: its reason, as the game's log gives it
        print('refused: %s' % e)
        return 1


def run(argv):
    if len(argv) == 4 and argv[0] == 'make':
        src, dst = open(argv[1], 'rb').read(), open(argv[2], 'rb').read()
        p = make(src, dst)   # checks that its operations make the changed copy
        open(argv[3], 'wb').write(p)
        added = sum(len(o[1]) for o in ops_of(p) if o[0] == 2)
        print('%s: %d bytes (%d of them the mod\'s own, the rest offsets into the game\'s copy)' % (argv[3], len(p), added))
    elif len(argv) == 4 and argv[0] == 'apply':
        open(argv[3], 'wb').write(apply(open(argv[1], 'rb').read(), open(argv[2], 'rb').read()))
    elif len(argv) == 3 and argv[0] == 'check':
        src, p = open(argv[1], 'rb').read(), open(argv[2], 'rb').read()
        apply(src, p)
        run = longest_game_run(src, p)
        print('applies; the longest run of added bytes the game\'s copy has: %s (must be under %d)' %
              (run if run < MIN_COPY else '%d or more' % run, MIN_COPY))
        return 0 if run < MIN_COPY else 1
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
