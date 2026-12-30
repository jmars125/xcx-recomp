"""Writes made-up event scripts (SB version 2) for the save generator's tests. No game data: the names and values are
the caller's.

    script(blocks, scrambled=False) -> bytes of a script whose one function tests `blocks`, each a list of
        (kind, id, value): evt_cond.begin(), one evt_cond.state(kind, id, value) per entry, evt_cond.exec()
    program({name: [(native, args...) or ('call', name, args...) or ('if', [condition's calls], [calls])]},
        {entry number: name}) -> bytes of a script with these functions, and a _main_ that switches from the
        entry number to one of them; the argument ARG is the function's own first one. More a body can hold:
        ('return', value), ('answer', {what the player picks: [calls]}[, a value to go by instead]),
        ('set', local, value or LOCAL + n), ('while', [condition's calls], [calls]), ('push', values...), ('op', an
        operation[, its operand]; JMP_SELF, JPF_SELF: a jump to itself) and ('until', [calls that end with a
        condition]), which no game script has.
        locals: {name: [what its locals start with]}
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'tools' / 'savegen'))
from sbv2dis import OPS  # noqa: E402

CODE, IDS, INTS, FIXEDS, STRINGS, FUNCTIONS, PLUGINS = range(7)
LOCALS = 10
SECTIONS = 14
ARG = object()
LOCAL = 1 << 40      # LOCAL + n: the function's local n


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


class Script:
    """The code and the pools of one script: op() adds an instruction, native() a call of the game's own functions."""

    def __init__(self):
        self.ids, self.ints, self.strings, self.natives = [], [], [], []
        self.code, self.functions, self.locals = bytearray(), [], []

    @staticmethod
    def pool(values, v):
        if v not in values:
            values.append(v)
        return values.index(v)

    def op(self, name, arg=None):
        self.code.append(OPS.index(name))
        if arg is not None:
            self.code += arg.to_bytes(2 if name.endswith('_W') else 1, 'big')

    def push(self, v):
        if v is ARG:
            self.op('LD_ARG_0')
        elif v is False or v is True:
            self.op('LD_TRUE' if v else 'LD_FALSE')
        elif isinstance(v, str):
            k = self.pool(self.strings, v)
            self.op('POOL_STR' if k < 256 else 'POOL_STR_W', k)
        elif v >= LOCAL:
            self.op('LD', v - LOCAL)
        elif -128 <= v < 0:
            self.op('CONST_I', v & 255)
        elif v < 0:
            self.op('POOL_INT', self.pool(self.ints, v & 0xFFFFFFFF))
        elif v <= 4:
            self.op('CONST_%d' % v)
        elif v < 128:       # its byte has a sign
            self.op('CONST_I', v)
        else:
            self.op('POOL_INT', self.pool(self.ints, v))

    def native(self, name, *args):
        for v in args:
            self.push(v)
        self.push(len(args) | (256 if name.endswith('.result') else 0))      # results << 8 | arguments
        self.op('PLUGIN', self.pool(self.natives, tuple(self.pool(self.ids, n) for n in name.split('.'))))

    def end(self, name, start, local=()):
        """The function `name` is the code from `start` on; `local`: what its locals start with."""
        self.op('RET')
        entry = len(self.locals) if any(local) else 0xFFFF        # without one they start as 0
        if any(local):
            self.locals.append(struct.pack('<II', 8, len(local)) + b''.join(struct.pack('<Ii', 3, v) for v in local))
        self.functions.append((self.pool(self.ids, name), 0, 0, len(local), entry, 0, start, len(self.code) - 1))

    def file(self, scrambled=False):
        entries = {
            CODE: (bytes(self.code), 1, len(self.code)),
            IDS: names(self.ids, scrambled),
            # no entry size, as in the game's
            INTS: (struct.pack('<%dI' % len(self.ints), *self.ints), len(self.ints), 0),
            STRINGS: names(self.strings, scrambled),
            FUNCTIONS: (b''.join(struct.pack('<HHHHHHII', *f) for f in self.functions),
                        len(self.functions), 20),
            PLUGINS: (b''.join(struct.pack('<2H', *n) for n in self.natives), len(self.natives), 4),
        }
        starts = [2 * len(self.locals) + sum(map(len, self.locals[:k])) for k in range(len(self.locals))]
        entries[LOCALS] = (struct.pack('<%dH' % len(starts), *starts) + b''.join(self.locals), len(starts), 2)
        at, body = 8 + 4 * SECTIONS, b''
        offs = []
        for k in range(SECTIONS):
            data, n, size = entries.get(k, (b'', 0, 4))
            offs.append(at + len(body))
            # a name table has to start on a word, and its section to end at the next one
            body += struct.pack('<3I', 12, n, size) + data + b'\0' * (-len(data) % 4)
        return b'SB  ' + bytes((2, 0, 2 if scrambled else 0, 0)) + struct.pack('<14I', *offs) + body


def script(blocks, scrambled=False):
    s = Script()
    for block in blocks:
        s.native('evt_cond.begin')
        for kind, i, value in block:
            s.native('evt_cond.state', value, i, kind)
        s.native('evt_cond.exec')
    s.end('main', 0)
    return s.file(scrambled)


def program(functions, entries=None, locals=None):
    s, order = Script(), [*functions, '_main_']

    def add(body):
        for what, *args in body:
            if what == 'if':
                add(args[0])
                at = len(s.code)
                s.op('JPF')
                s.code += bytes(2)
                add(args[1])
                s.code[at + 1:at + 3] = struct.pack('>h', len(s.code) - at)
            elif what == 'return':
                s.push(args[0])
                s.op('RET')
            elif what == 'push':
                for v in args:
                    s.push(v)
            elif what == 'op' and args[0].endswith('_SELF'):
                s.op(args[0][:3])
                s.code += bytes(2)
            elif what == 'op':
                s.op(*args)
            elif what == 'until':
                top = len(s.code)
                add(args[0])
                s.op('JPF')
                s.code += struct.pack('>h', top - len(s.code) + 1)
            elif what == 'set':
                s.push(args[1])
                s.op('ST', args[0])
            elif what == 'while':
                top = len(s.code)
                add(args[0])
                at = len(s.code)
                s.op('JPF')
                s.code += bytes(2)
                add(args[1])
                s.op('JMP')
                s.code += struct.pack('>h', top - len(s.code) + 1)
                s.code[at + 1:at + 3] = struct.pack('>h', len(s.code) - at)
            elif what == 'answer':
                if args[1:]:
                    s.push(args[1])
                else:
                    s.native('evt_sel.result')
                at, leave = len(s.code), []
                s.op('SWITCH', len(args[0]))
                s.code += bytes(4 + 8 * len(args[0]))
                for k, (v, then) in enumerate(args[0].items()):
                    s.code[at + 6 + 8 * k:at + 14 + 8 * k] = struct.pack('>ii', v, len(s.code) - at)
                    add(then)
                    leave.append(len(s.code))
                    s.op('JMP')
                    s.code += bytes(2)
                s.code[at + 2:at + 6] = struct.pack('>i', len(s.code) - at)
                for x in leave:
                    s.code[x + 1:x + 3] = struct.pack('>h', len(s.code) - x)
            elif what == 'call':
                for v in args[1:]:
                    s.push(v)
                s.push(len(args) - 1)
                s.op('CALL', order.index(args[0]))
            else:
                s.native(what, *args)
    for name, body in functions.items():
        start = len(s.code)
        add(body)
        s.end(name, start, (locals or {}).get(name, ()))
    if entries:
        start = len(s.code)
        s.native('fld_text.get_start_id')
        at, size = len(s.code), 6 + 8 * len(entries)
        s.op('SWITCH', len(entries))
        s.code += struct.pack('>i', size + 4 * len(entries))        # default: the RET at the end
        for k, number in enumerate(entries):
            s.code += struct.pack('>ii', number, size + 4 * k)
        assert len(s.code) == at + size
        for fn in entries.values():
            s.push(0)
            s.op('CALL', order.index(fn))
            s.op('RET')
        s.end('_main_', start)
    return s.file()
