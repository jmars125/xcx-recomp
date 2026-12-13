""".nup game files (installer/nup.py): the base game, its update and add-on content read in place, with no keys. The
packages here are synthetic, written by the small packer below from SPEC.md of github.com/a55uka/nup. No game data.

Run: python tests/installer_nup_test.py   (needs the installer's packages: tools/requirements-installer.txt)
"""
import hashlib
import os
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT), str(ROOT / 'tools')]
from installer import extracted, game_files, nup  # noqa: E402
from installer.guilogic import Form  # noqa: E402
from installer.runner import InstallError  # noqa: E402
from installer.steps import aoc_index  # noqa: E402
from romfs_files import path_key  # noqa: E402

APP = 0x0100453019AA8000
try:
    import compression.zstd as zstd
except ImportError:   # before Python 3.14: the members are stored raw
    zstd = None


def nest(flat):
    """{'a/b': data} as {'a': {'b': data}}."""
    out = {}
    for path, data in flat.items():
        *dirs, name = path.split('/')
        node = out
        for d in dirs:
            node = node.setdefault(d, {})
        node[name] = data
    return out


def pack(packages, compress=False):
    """A .nup of packages [(title id, kind, version, {'exefs': {...}, 'romfs': {...}})], as SPEC.md lays it out."""
    dirs, files = [], []   # dirs: [name, [('d', index) or ('f', index)]]; files: (name, data)

    def add_dir(name, tree):
        index = len(dirs)
        dirs.append([name, []])
        for key in sorted(tree, key=str.encode):
            value = tree[key]
            if isinstance(value, dict):
                dirs[index][1].append(('d', add_dir(key, value)))
            else:
                files.append((key, value))
                dirs[index][1].append(('f', len(files) - 1))
        return index

    records = []
    for title_id, kind, version, content in packages:
        root = add_dir('', {name: nest(tree) if name == 'romfs' else tree for name, tree in content.items()})
        named = {dirs[i][0]: i for t, i in dirs[root][1] if t == 'd'}
        records.append((title_id, root, named.get('exefs', nup.NO_DIR), named.get('romfs', nup.NO_DIR), version,
                        kind))
    pool, where = b'', {}
    for name in [d[0] for d in dirs] + [f[0] for f in files]:
        raw = name.encode()
        if raw not in where:
            where[raw] = len(pool)
            pool += raw
    children = []
    firsts = []
    for _, kids in dirs:
        firsts.append(len(children))
        children += [i if t == 'd' else len(dirs) + i for t, i in kids]
    head = 0x30 + 0x40 * len(records) + 0x18 * len(dirs) + 0x50 * len(files)
    pool_off = head + 4 * len(children)
    toc_size = pool_off + len(pool)
    blob_offset = -(-(0x80 + toc_size) // 16) * 16
    blob, extents = bytearray(), []
    for _, data in files:
        stored, codec = data, nup.RAW
        if compress and zstd and data:
            stored, codec = zstd.compress(data), nup.ZSTD
        blob += bytes(-len(blob) % 16)
        extents.append((blob_offset + len(blob) if data else 0, len(stored) if data else 0, codec))
        blob += stored
    toc = bytearray(struct.pack('<4sIQQQQQ', b'TOC\x01', len(records), len(dirs), len(files), pool_off, len(pool), 0))
    for title_id, root, exefs, romfs, version, kind in records:
        toc += struct.pack('<QIIIIBBHIQI20s', title_id, root, exefs, romfs, version, kind, 0, 0, 0, 0, 0, b'')
    for (name, kids), first in zip(dirs, firsts):
        toc += struct.pack('<IIIIQ', where[name.encode()], len(name.encode()), first, len(kids), 0)
    for (name, data), (offset, size, codec) in zip(files, extents):
        toc += struct.pack('<IIQQQ32sBBH12s', where[name.encode()], len(name.encode()), len(data), offset, size,
                           hashlib.sha256(data).digest(), codec, 0, 0, b'')
    toc += struct.pack(f'<{len(children)}I', *children) + pool
    assert len(toc) == toc_size
    file_size = blob_offset + len(blob)
    head = struct.pack('<4sHHQQ32sQQII16s32s', b'NUP\x01', 0x80, 1, 0x80, toc_size, hashlib.sha256(toc).digest(),
                       blob_offset, file_size, len(records), 0, b'', b'')
    return head + bytes(toc) + bytes(blob_offset - 0x80 - toc_size) + bytes(blob)


BASE_ROMFS = {'a/b.dat': os.urandom(3000), 'c.bin': b'base c', 'd/e/f.x': b''}
UPDATE_ROMFS = {'c.bin': b'updated c', 'g/new.dat': os.urandom(70000)}
DLC_ROMFS = {'dlc/one.bin': b'add-on'}


def full_game(compress=False):
    return pack([
        (APP, nup.BASE, 0, {'exefs': {'main': b'base main', 'main.npdm': b'npdm'}, 'romfs': BASE_ROMFS}),
        (APP + 0x800, nup.UPDATE, 0x20000, {'exefs': {'main': b'2.0 main', 'main.npdm': b'npdm'},
                                            'romfs': UPDATE_ROMFS}),
        (APP + 0x1001, nup.ADDON, 0, {'romfs': DLC_ROMFS}),
        (0x0100000000010000, nup.ADDON, 0, {'romfs': {'other.bin': b'another game'}}),
    ], compress)


def read(member):
    with member.open('rb') as f:
        out = b''
        while piece := f.read(1000):
            out += piece
        return out


class NupTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, data, name='game.nup'):
        path = self.dir / name
        path.write_bytes(data)
        return path

    def test_recognised_by_its_contents(self):
        self.assertTrue(nup.is_nup(self.write(full_game(), 'renamed.bin')))
        self.assertFalse(nup.is_nup(self.write(b'PFS0' + bytes(60), 'x.nup')))
        self.assertFalse(nup.is_nup(self.dir))

    def test_update_over_base_and_add_on_content(self):
        for compress in (False, True):
            found = nup.game(self.write(full_game(compress)), APP)
            self.assertEqual(read(found['exefs']['main']), b'2.0 main')
            self.assertEqual({p: read(m) for p, m in found['romfs'].items()}, BASE_ROMFS | UPDATE_ROMFS)
            self.assertEqual(list(found['aoc']), [f'{APP + 0x1001:016X}'])   # the other game's add-on is left out
            self.assertEqual(aoc_index(next(iter(found['aoc']))), 1)
            self.assertEqual(found['versions'], [0x20000])

    def test_base_alone_is_the_program(self):
        found = nup.game(self.write(pack([(APP, nup.BASE, 0, {'exefs': {'main': b'm'}, 'romfs': BASE_ROMFS})])), APP)
        self.assertEqual(read(found['exefs']['main']), b'm')
        self.assertEqual((found['aoc'], found['versions']), ({}, []))

    def test_another_game_is_refused(self):
        path = self.write(pack([(0x0100000000010000, nup.BASE, 0, {'exefs': {'main': b'm'}})]))
        with self.assertRaisesRegex(nup.NupError, 'no program'):
            nup.game(path, APP)

    def test_damage_is_found(self):
        data = bytearray(full_game())
        data[0x100] ^= 1   # inside the table of contents
        with self.assertRaisesRegex(nup.NupError, 'SHA-256'):
            nup.Package(self.write(bytes(data)))
        with self.assertRaisesRegex(nup.NupError, 'bytes'):
            nup.Package(self.write(full_game()[:-1], 'short.nup'))

    def test_names_that_leave_a_folder_are_refused(self):
        path = self.write(pack([(APP, nup.BASE, 0, {'exefs': {'main': b'm'}, 'romfs': {'..': b'x'}})]))
        with self.assertRaisesRegex(nup.NupError, 'bad name'):
            nup.game(path, APP)

    def test_romfs_goes_through_the_loose_file_check(self):
        found = nup.game(self.write(full_game(True)), APP)
        files = BASE_ROMFS | UPDATE_ROMFS
        table = {'version': '2.0.0', 'romfs_sha256': 'ab' * 32,
                 'files': {path_key(p): [len(d), hashlib.sha256(d).hexdigest()] for p, d in files.items()}}
        members = sorted(found['romfs'].items(), key=lambda e: e[0].encode())
        checked = extracted.check_loose(self.dir / 'game.nup', table, files=members)
        report = extracted.pack_loose(checked, table, self.dir / 'out')
        image = (self.dir / 'out' / 'romfs.bin').read_bytes()
        for e in report['files']:
            self.assertEqual(image[e['offset']:e['offset'] + e['size']], files[e['path']])
        table['files'][path_key('c.bin')] = [6, hashlib.sha256(b'base c').hexdigest()]   # wants the base game's file
        with self.assertRaises(InstallError) as caught:
            extracted.check_loose(self.dir / 'game.nup', table, files=members)
        self.assertEqual(caught.exception.id, 'check.romfs_files_wrong')

    def test_add_on_content_is_written_as_hactool_would(self):
        found = nup.game(self.write(full_game(True)), APP)
        nup.write_tree(next(iter(found['aoc'].values())), self.dir / 'aoc' / '1')
        self.assertEqual((self.dir / 'aoc' / '1' / 'dlc' / 'one.bin').read_bytes(), b'add-on')

    def test_game_option_needs_no_keys_or_update(self):
        path = self.write(full_game())
        options = SimpleNamespace(game=path, base=None, update=self.dir / 'update.nsp', dlc=None, keys=None)
        game_files.resolve(options, self.dir / 'temp')
        self.assertIsNone(options.update)
        found = options.extracted
        self.assertEqual((found['exefs'] / 'main').read_bytes(), b'2.0 main')
        self.assertEqual(found['nup'], path)
        self.assertEqual([p for p, _ in found['files']], sorted(BASE_ROMFS | UPDATE_ROMFS, key=str.encode))

    def test_damaged_file_says_so(self):
        options = SimpleNamespace(game=self.write(full_game()[:-1]), base=None, update=None, dlc=None, keys=None)
        with self.assertRaises(InstallError) as caught:
            game_files.resolve(options, self.dir / 'temp')
        self.assertEqual(caught.exception.id, 'check.input_damaged')

    def test_window_asks_for_no_update_or_keys(self):
        path = self.write(full_game())
        form = Form(base=str(path), lang='en-US', dest=str(self.dir / 'out'))
        self.assertTrue(form.nup_game())
        self.assertEqual(form.problems(), [])
        cmd = form.command('py.exe')
        self.assertEqual(cmd[cmd.index('--base') + 1], str(path))
        self.assertNotIn('--update', Form(base=str(path), update=str(path), lang='en-US',
                                          dest=str(self.dir / 'out')).command('py.exe'))
        self.assertEqual(Form(base=str(path), dlc=str(path), lang='en-US', dest=str(self.dir / 'out')).problems(),
                         ['ui.need_keys'])   # an add-on content file beside it still opens with the keys


if __name__ == '__main__':
    unittest.main()
