"""--game with an extracted game: a folder holding exefs/ and the RomFS of the updated game.

The folder (the names are the ones an earlier install of ours has):

    exefs/              main, main.npdm, rtld, sdk, subsdk* of the 2.0.0 update
    romfs.bin           the RomFS image of the base game merged with the update,
      or romfs/romfs.bin
      or romfs/         the RomFS as loose files
    aoc/<index>/        optional: the RomFS of each add-on content as loose files

The ExeFS is checked against tools/data/expected-xcx-<version>.json module by module. An image is
copied (hard-linked when it is on the install folder's disk) and must match the expected RomFS hash. Loose files are
checked one by one against tools/data/romfs-files-xcx-<version>.json (tools/romfs_files.py) and packed into a new
romfs.bin with its own index.json: xcx.exe reads the RomFS only at the offsets of its index (runtime/romfs.c), so the
image need not be the cartridge's byte for byte. index.json then records the image's own hash and, as source_sha256,
the expected one whose files it holds (tools/game_check.py romfs_verified).
"""
import hashlib
import json
import os
import re
import shutil
from pathlib import Path

from .runner import InstallError

CHUNK = 1 << 22
ALIGN = 0x10   # file data offsets in the packed image, as in the cartridge's
LOOSE = 'loose files; each file matched romfs-files-xcx-{version}.json'


def find(folder):
    """{'exefs', 'image' or 'loose'} of an extracted game in folder, None when folder is not one."""
    folder = Path(folder)
    exefs = folder / 'exefs'
    if not folder.is_dir() or not (exefs / 'main').is_file():
        return None
    for image in (folder / 'romfs.bin', folder / 'romfs' / 'romfs.bin'):
        if image.is_file():
            return {'exefs': exefs, 'image': image, 'folder': folder}
    loose = folder / 'romfs'
    try:
        filled = loose.is_dir() and any(loose.iterdir())
    except OSError:   # no right to look into it
        filled = False
    if filled:
        return {'exefs': exefs, 'loose': loose, 'folder': folder}
    return None


def add_on_folders(folder):
    """[(AddOnContentIndex, folder)] of the add-on content beside an extracted game: folder/aoc/<index>/, the layout an
    install folder has."""
    aoc = Path(folder) / 'aoc' if folder else None
    if not aoc or not aoc.is_dir():
        return []
    return sorted((int(p.name), p) for p in aoc.iterdir()
                  if p.is_dir() and re.fullmatch(r'[1-9]\d{0,3}', p.name) and int(p.name) < 2000)


def copy_files(files, out, progress=None):
    """Copy {path: file} under out."""
    total, done = sum(p.stat().st_size for p in files.values()), 0
    for path, src in sorted(files.items()):
        target = out.joinpath(*path.split('/'))
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, target)
        done += target.stat().st_size
        if progress:
            progress(done, total)


def table_of(layout, version):
    path = layout.tools / 'data' / f'romfs-files-xcx-{version}.json'
    return json.loads(path.read_text(encoding='utf-8')) if path.is_file() else None


def path_key(path):
    """tools/romfs_files.py path_key."""
    return hashlib.sha256(path.strip('/').encode()).hexdigest()


def loose_files(root):
    """(RomFS path, file) of every file under root, in path order."""
    return sorted(((p.relative_to(root).as_posix(), p) for p in root.rglob('*') if p.is_file()),
                  key=lambda e: e[0].encode())


def check_loose(root, table, progress=None, files=None):
    """The loose files when every file of the table is there with its size and hash. InstallError naming how many
    differ or are missing; extra files (an emulator's own) are left out of the image. files: (RomFS path, file) in
    place of the files under root, each with stat() and open('rb') as a Path's (a .nup's, installer/nup.py)."""
    files, want = loose_files(root) if files is None else files, table['files']
    found, bad = {}, 0
    total = sum(size for size, _ in want.values())
    done = 0
    for path, p in files:
        key = path_key(path)
        if key not in want:
            continue
        size, digest = want[key]
        if p.stat().st_size != size:
            bad += 1
            continue
        h = hashlib.sha256()
        with p.open('rb') as f:
            while piece := f.read(CHUNK):
                h.update(piece)
                done += len(piece)
                if progress:
                    progress(done, total)
        if h.hexdigest() != digest:
            bad += 1
            continue
        found[key] = (path, p, size)
    missing = len(want) - len(found) - bad
    if bad or missing:
        raise InstallError('check.romfs_files_wrong', path=str(root), bad=bad, missing=missing, total=len(want),
                           version=table['version'])
    return sorted(found.values(), key=lambda e: e[0].encode())


def pack_loose(files, table, out, progress=None):
    """Write out/romfs.bin from the checked loose files and out/index.json describing it. InstallError for a file that
    changed since the check: what is written is hashed again."""
    out.mkdir(parents=True, exist_ok=True)
    image, entries = out / 'romfs.bin', []
    part = out / 'romfs.bin.part'
    h, pos = hashlib.sha256(), 0
    total = sum(size for _, _, size in files)
    with part.open('wb') as w:
        for path, p, size in files:
            pad = -pos % ALIGN
            if pad:
                w.write(bytes(pad))
                h.update(bytes(pad))
                pos += pad
            entries.append({'path': path, 'offset': pos, 'size': size})
            own = hashlib.sha256()
            with p.open('rb') as f:
                while piece := f.read(CHUNK):
                    w.write(piece)
                    h.update(piece)
                    own.update(piece)
                    pos += len(piece)
                    if progress:
                        progress(sum(e['size'] for e in entries[:-1]) + (pos - entries[-1]['offset']), total)
            if own.hexdigest() != table['files'][path_key(path)][1]:
                raise InstallError('check.input_damaged', input='game', path=str(p), detail='changed while it was read')
    part.replace(image)
    report = dict(status='pass', romfs_size=pos, romfs_sha256=h.hexdigest(), files=entries,
                  integrity=LOOSE.format(version=table['version']), source_sha256=table['romfs_sha256'])
    (out / 'index.json').write_text(json.dumps(report, indent=2) + '\n')
    return report


def packed_report(image, digest):
    """The index.json beside an image that pack_loose() made (an install folder given as the game), while the image
    still has the hash it records; else None. Such an image has no file table of its own."""
    try:
        report = json.loads(image.with_name('index.json').read_text())
    except (OSError, ValueError):
        return None
    packed = isinstance(report, dict) and report.get('source_sha256') and report.get('romfs_sha256') == digest
    return report if packed else None


class Slice:
    """One file inside a RomFS image, with stat() and open('rb') as a Path's, for check_loose()."""

    def __init__(self, image, offset, size):
        self.image, self.offset, self.left = image, offset, size
        self.st_size = size

    def stat(self):
        return self

    def open(self, mode):
        self.f = self.image.open(mode)
        self.f.seek(self.offset)
        return self

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.f.close()

    def read(self, n):
        piece = self.f.read(min(n, self.left))
        self.left -= len(piece)
        return piece


def packed_files_match(image, report, table, progress=None):
    """A packed image has no known hash of its own, and its index.json could say anything: whether each file it lists is
    one of table's, byte for byte, and none is missing or listed twice."""
    try:
        files = [(e['path'], Slice(image, e['offset'], e['size'])) for e in report['files']]
        if len(files) != len(table['files']) or any(p != p.strip('/') or s.offset < 0 or s.left < 0 for p, s in files):
            return False
        check_loose(image, table, progress, files)
    except (KeyError, TypeError, ValueError, AttributeError, OverflowError, InstallError):   # not a list of files at all
        return False
    return True


def image_report(image, index_romfs, progress=None):
    """The index.json of a romfs.bin, from its hash and its own file table; it says nothing about the hash being right."""
    h, total, done = hashlib.sha256(), image.stat().st_size, 0
    with image.open('rb') as f:
        while piece := f.read(CHUNK):
            h.update(piece)
            done += len(piece)
            if progress:
                progress(done, total)
    report = packed_report(image, h.hexdigest())
    if report:
        return report | {'romfs_size': total}
    try:
        files = index_romfs(image)
    except ValueError:   # no RomFS at all, or a damaged one: its hash cannot be the expected one
        files = []
    return dict(status='pass', romfs_size=total, romfs_sha256=h.hexdigest(), files=files,
                integrity='image from an extracted game folder; SHA-256 matched')


def take_image(src, out, report, progress=None):
    """out/romfs.bin as src (hard link on the same disk, else a copy, hashed again as it is written) and out/index.json
    from src's checked image_report()."""
    out.mkdir(parents=True, exist_ok=True)
    image = out / 'romfs.bin'
    if image.exists():
        image.unlink()
    try:
        if not os.access(src, os.W_OK):   # the link would share its read-only mark, and Setup could not replace it
            raise OSError('read-only')
        os.link(os.path.realpath(src), image)   # the file itself, not a link to it
    except OSError:
        part, h, done = out / 'romfs.bin.part', hashlib.sha256(), 0
        with src.open('rb') as f, part.open('wb') as w:
            while piece := f.read(CHUNK):
                w.write(piece)
                h.update(piece)
                done += len(piece)
                if progress:
                    progress(done, report['romfs_size'])
        if h.hexdigest() != report['romfs_sha256']:
            raise InstallError('check.input_damaged', input='game', path=str(src), detail='changed while it was read') from None
        part.replace(image)
    (out / 'index.json').write_text(json.dumps(report, indent=2) + '\n')
