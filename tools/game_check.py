"""Checks of the game's extracted files against known hashes, the RomFS file table, and the starter of the tool scripts.

An extracted game is exefs/ (the code modules) and romfs/ (romfs.bin and index.json, which lists its files). The hashes
are in tools/data/expected-xcx-<version>.json. The setup (installer/) and the developer tools share this module; it
only reads plain files.

index_romfs() is the table reader of MacNativeGames' extract_romfs.py (github.com/ly05010419/MacNativeGames @
b75be8cfa704df3701e86130c8ced268e79d6b11), Copyright (c) 2026 MacNativeGames contributors, MIT, laid out in our style.
"""
import hashlib
import json
import struct

EXEFS_CODE = ('main', 'sdk', 'subsdk0', 'rtld')

# The embeddable Python (a ._pth file) does not put a script's directory on sys.path, so a tool script that imports its
# siblings fails when started by path. python -c RUN_SCRIPT <script> <arguments> adds the directory and runs the script.
RUN_SCRIPT = ('import os, runpy, sys; p = os.path.abspath(sys.argv[1]); sys.path.insert(0, os.path.dirname(p)); '
              "sys.argv = sys.argv[1:]; runpy.run_path(p, run_name='__main__')")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def sha256(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def exefs_problems(exefs, expected, names=EXEFS_CODE):
    """The files of names that do not match byte for byte. main.npdm, which the game also checks when it starts, is asked
    for by name: Setup checks it in the game it is given, and an install is not extracted again for it."""
    problems = []
    for name in names:
        path = exefs / name
        if not path.is_file() or sha256(path) != expected['exefs_sha256'][name]:
            problems.append(name)
    return problems


def identify_update(exefs, versions):
    """The entry of versions (expected-xcx-*.json contents by version) whose main this is. ValueError for none."""
    digest = sha256(exefs / 'main')
    for expected in versions.values():
        if expected['version'] and expected['exefs_sha256']['main'] == digest:
            return expected
    raise ValueError(f'Update main {digest[:16]}... matches no supported version ({", ".join(versions)})')


def romfs_verified(romfs, expected):
    index = romfs / 'index.json'
    if not index.is_file() or not (romfs / 'romfs.bin').is_file():
        return False
    try:
        report = json.loads(index.read_text())
    except ValueError:   # cut short or damaged
        return False
    return isinstance(report, dict) and romfs_matches(report, expected)


def romfs_matches(report, expected):
    """An index.json report holds the expected RomFS: the game's own image, or an image the setup packed from
    loose files that each matched their hash (installer/extracted.py; source_sha256 names the image they came from)."""
    want = expected['romfs']['sha256']
    if report.get('source_sha256'):
        return report['source_sha256'] == want and report.get('status') == 'pass'
    return report.get('romfs_sha256') == want and report.get('romfs_size') == expected['romfs']['size']


def index_romfs(path):
    """[{'path', 'offset', 'size'}] of every file in the RomFS image at path, by path, offsets from the image's start.
    ValueError when a table runs out of bounds, loops or holds a name that could leave a folder."""
    def read_at(f, offset, size):
        require(size <= 1 << 29, 'Table too large')
        f.seek(offset)
        data = f.read(size)
        require(len(data) == size, 'Truncated RomFS image')
        return data

    with path.open('rb') as f:
        h = struct.unpack('<10Q', read_at(f, 0, 80))
        require(h[0] == 80, 'RomFS header')
        length = path.stat().st_size
        for off, size in ((h[1], h[2]), (h[3], h[4]), (h[5], h[6]), (h[7], h[8])):
            require(off + size <= length, 'RomFS table bounds')
        dirs, entries = read_at(f, h[3], h[4]), read_at(f, h[7], h[8])

    def name(table, off, n):
        require(off + n <= len(table), 'Name bounds')
        s = table[off:off + n].decode('utf-8')
        require(s not in ('.', '..') and not any(c in s for c in '/\\\0'), 'Unsafe path')
        return s

    none, files, seen_dirs, seen_files, paths = 0xFFFFFFFF, [], set(), set(), set()
    todo = [(0, '')]
    while todo:
        off, parent = todo.pop()
        require(off not in seen_dirs and off + 24 <= len(dirs), 'Invalid/cyclic directory')
        seen_dirs.add(off)
        _, sibling, child, file, _, n = struct.unpack_from('<6I', dirs, off)
        part = name(dirs, off + 24, n)
        prefix = parent + part + '/' if part else parent
        if sibling != none:
            todo.append((sibling, parent))
        if child != none:
            todo.append((child, prefix))
        while file != none:
            require(file not in seen_files and file + 32 <= len(entries), 'Invalid/cyclic file')
            seen_files.add(file)
            _, next_file, data, size, _, n = struct.unpack_from('<IIQQII', entries, file)
            part = name(entries, file + 32, n)
            require(part != '', 'Empty file name')
            filename = prefix + part
            require(filename not in paths and h[9] + data + size <= length, 'Duplicate/out-of-bounds file')
            paths.add(filename)
            files.append({'path': filename, 'offset': h[9] + data, 'size': size})
            file = next_file
    return sorted(files, key=lambda item: item['path'])
