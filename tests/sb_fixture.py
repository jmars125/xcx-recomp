"""Writes made-up event scripts (SB version 2) for the save generator's tests. No game data: the names and values are
the caller's.

    script(blocks, scrambled=False) -> bytes of a script whose one function tests `blocks`, each a list of
        (kind, id, value): evt_cond.begin(), one evt_cond.state(kind, id, value) per entry, evt_cond.exec()
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'tools' / 'savegen'))
from sbv2dis import OPS  # noqa: E402

CODE, IDS, INTS, FIXEDS, STRINGS, FUNCTIONS, PLUGINS = range(7)
SECTIONS = 14


def names(texts, scrambled):
    """A name section: 16-bit offsets from the table, then the texts, padded to four bytes and scrambled if asked."""
    table = 2 * len(texts)
    gap = -table % 4
    offs, body = [], b''
    for t in texts:
        offs.append(table + gap + len(body))
        body += t.encode('latin1') + b'\0'
    raw = b'\0' * gap + body
    raw += b'\0' * (-len(raw) % 4)
    if scrambled:       # the reader turns each big-endian word right by two bits from the end of the table
        raw = b''.join(struct.pack('>I', (v << 2 | v >> 30) & 0xFFFFFFFF) for v, in struct.iter_unpack('>I', raw))
    return struct.pack('<%dH' % len(offs), *offs) + raw, len(texts), 2


def script(blocks, scrambled=False):
    ids = ['main', 'evt_cond', 'begin', 'state', 'exec']
    ints, strings, code = [], [], bytearray()

    def op(name, arg=None):
        code.append(OPS.index(name))
        if arg is not None:
            code.append(arg)

    def pool(values, v):
        if v not in values:
            values.append(v)
        return values.index(v)

    def push(v):
        if v is False or v is True:
            op('LD_TRUE' if v else 'LD_FALSE')
        elif v <= 4:
            op('CONST_%d' % v)
        elif v < 256:
            op('CONST_I', v)
        else:
            op('POOL_INT', pool(ints, v))
    for block in blocks:
        op('CONST_0')
        op('PLUGIN', 0)
        for kind, i, value in block:
            push(value)
            push(i)
            op('POOL_STR', pool(strings, kind))
            op('CONST_3')
            op('PLUGIN', 1)
        op('CONST_0')
        op('PLUGIN', 2)
    op('RET')
    entries = {
        CODE: (bytes(code), 1, len(code)),
        IDS: names(ids, scrambled),
        INTS: (struct.pack('<%dI' % len(ints), *ints), len(ints), 0),       # no entry size, as in the game's
        STRINGS: names(strings, scrambled),
        FUNCTIONS: (struct.pack('<HHHHHHII', 0, 0, 0, 0, 0, 0, 0, len(code) - 1), 1, 20),
        PLUGINS: (struct.pack('<6H', 1, 2, 1, 3, 1, 4), 3, 4),
    }
    at, body = 8 + 4 * SECTIONS, b''
    offs = []
    for k in range(SECTIONS):
        data, n, size = entries.get(k, (b'', 0, 4))
        offs.append(at + len(body))
        # a name table has to start on a word, and its section to end at the next one
        body += struct.pack('<3I', 12, n, size) + data + b'\0' * (-len(data) % 4)
    return b'SB  ' + bytes((2, 0, 2 if scrambled else 0, 0)) + struct.pack('<14I', *offs) + body
