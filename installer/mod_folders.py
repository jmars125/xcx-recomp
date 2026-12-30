"""Our own mods' folders in a game folder's mods/ (docs/mod-folders.md): XCX Setup installs and repairs them, and the
dev tools bring them along with a build. Standard library only and no import from this package, so a tool can load it
by itself.

    changed = install(source, mods_dir, log=print)

source holds one folder a mod: the repository's tools/data/builtin-mods, where a mod's romfs/ is called files/, or a
release's mods/, laid out as installed. Only folders with a README.md count: one without is still built into the exe
(runtime/builtin_mods.c). mods_dir may itself be a link to another disk; below it no link is followed.

A folder that isn't exactly the source's is replaced whole: the new one is written beside it (.setup-new-<id>), the old
one renamed to .setup-old-<id>, the new one renamed in. A stop leaves the old or the new folder, never a mix; one that
falls between the two renames leaves the old one under .setup-old-<id>, and the next run (of install, state or place)
puts it back first and tidies up. The game and the mod manager pass over names that start with a dot. Files the system puts into
folders by itself (.DS_Store, Thumbs.db, desktop.ini) don't count as a difference.

A folder is ours when its library.ini says builtin = 1. One whose library.ini is gone or empty is ours when nothing is
in it or a file of it is the source's, so a damaged folder is repaired. Any other folder of that name is somebody
else's mod and stays.
"""
import hashlib
import os
import shutil
import stat
import time
from pathlib import Path

NEW, OLD = '.setup-new-', '.setup-old-'
STAGED = 'mod-folders'   # in a staging folder (installer/update.py), whose mods/ is a link to the running game's
JUNK = {'thumbs.db', 'desktop.ini'}   # and every name that starts with a dot
RENAME_SECONDS = 5   # how long a rename Windows refuses (a scanner or the Explorer holding a file) is tried again

CURRENT, MISSING, DIFFERS, FOREIGN = 'current', 'missing', 'differs', 'foreign'


class FolderError(OSError):
    """Folders that could not be written: failed is {id: the OSError}, changed the ids done all the same."""

    def __init__(self, failed, changed):
        super().__init__('; '.join(f'{mid}: {e}' for mid, e in failed.items()))
        self.failed, self.changed = failed, changed


def device_name(mid):
    """A name Windows keeps for a device, whatever follows its first dot: con, nul.x, com1."""
    stem = mid.split('.')[0]
    return stem in ('con', 'prn', 'aux', 'nul') or len(stem) == 4 and stem[:3] in ('com', 'lpt') and stem[3] in '0123456789'


def valid_id(mid):
    """A mod id: a lowercase letter, then letters, digits and . _ -, at most 64, no dot at the end (Windows drops it, so
    'a.' would be the folder of mod 'a') and no device's name. runtime/mod_library.c, valid_id, is the same."""
    return (isinstance(mid, str) and 0 < len(mid) <= 64 and 'a' <= mid[0] <= 'z' and not mid.endswith('.')
            and all('a' <= ch <= 'z' or '0' <= ch <= '9' or ch in '._-' for ch in mid) and not device_name(mid))


def is_link(path):
    """A symbolic link, or on Windows a junction."""
    path = Path(path)
    return path.is_symlink() or getattr(path, 'is_junction', lambda: False)()


# ---- what a folder holds

def tree(folder, rename=None):
    """({'pictures/1.jpg': path}, clean) for the files below folder. clean is False when it holds a link, an empty
    folder or something else no folder of ours has. rename: {'files': 'romfs'} for the repository's layout."""
    files, clean = {}, True

    def walk(where, rel):
        nonlocal clean
        entries = [e for e in sorted(os.scandir(where), key=lambda e: e.name)
                   if not e.name.startswith('.') and e.name.lower() not in JUNK]
        if rel and not entries:
            clean = False
        for e in entries:
            path = Path(e.path)
            name = (rename or {}).get(e.name, e.name) if not rel else e.name
            if is_link(path):
                clean = False
            elif e.is_dir(follow_symlinks=False):
                walk(path, f'{rel}{name}/')
            elif e.is_file(follow_symlinks=False):
                files[rel + name] = path
            else:
                clean = False
    walk(folder, '')
    return files, clean


def sources(source):
    """{id: {installed path: source file}} for each folder of source in the new layout (with a README.md)."""
    return {mid: tree(Path(source) / mid, {'files': 'romfs'})[0] for mid in ids(source)}


def ids(source):
    """The ids sources finds, without looking into the folders."""
    source = Path(source)
    return [d.name for d in sorted(source.iterdir()) if valid_id(d.name) and d.is_dir() and not is_link(d)
            and 'README.md' in os.listdir(d)] if source.is_dir() else []


def same_bytes(a, b):
    if a.stat().st_size != b.stat().st_size:
        return False
    return a.read_bytes() == b.read_bytes()   # a mod's files are small


def digest(files):
    """SHA-256 over the names and contents of a tree's files."""
    h = hashlib.sha256()
    for rel in sorted(files):
        h.update(rel.encode('utf-8') + b'\0' + hashlib.sha256(files[rel].read_bytes()).digest())
    return h.hexdigest()


def read_ini(folder):
    """The text of a mod folder's library.ini; '' when it has none or an empty one (a power loss leaves NUL bytes)."""
    path = Path(folder) / 'library.ini'
    if is_link(path) or not path.is_file():
        return ''
    return path.read_bytes()[:1 << 16].decode('utf-8', 'replace').strip('\0\ufeff \t\r\n')


def says_builtin(folder):
    """Whether a mod folder's library.ini has builtin = 1."""
    try:
        text = read_ini(folder)
    except OSError:
        return False
    return any([s.strip() for s in line.split('=', 1)] == ['builtin', '1'] for line in text.splitlines())


def is_ours(folder, files=None):
    """Whether the mod folder is one of ours; files: the source's, to know a folder whose library.ini is lost."""
    folder = Path(folder)
    if is_link(folder) or not folder.is_dir():
        return False
    if read_ini(folder):
        return says_builtin(folder)
    have, _ = tree(folder)
    have.pop('library.ini', None)
    return not have or any(rel in have and same_bytes(have[rel], src) for rel, src in (files or {}).items())


def state(files, mods_dir, mid):
    """CURRENT, MISSING, DIFFERS or FOREIGN (somebody else's mod, a file or a link of that name) for mods_dir/<mid>
    against the source's files."""
    final = Path(mods_dir) / mid
    recover(mods_dir, mid)
    if not os.path.lexists(final):
        return MISSING
    if not is_ours(final, files):
        return FOREIGN
    have, clean = tree(final)
    same = clean and have.keys() == files.keys() and all(same_bytes(have[rel], files[rel]) for rel in files)
    return CURRENT if same else DIFFERS


# ---- writing

def remove(path):
    """Delete a file, a link (never what it points at) or a folder, read-only files included."""
    path = Path(path)
    if not os.path.lexists(path):
        return
    if is_link(path):
        try:
            os.unlink(path)
        except (IsADirectoryError, PermissionError):   # a junction on some Pythons
            os.rmdir(path)
        return
    if not path.is_dir():
        os.chmod(path, stat.S_IWRITE | stat.S_IREAD)
        path.unlink()
        return
    os.chmod(path, stat.S_IRWXU)   # a folder without write permission keeps its entries on Linux
    for e in list(os.scandir(path)):
        remove(e.path)
    os.rmdir(path)


def rename(src, dst):
    """A folder's rename, tried again for a moment while Windows refuses it."""
    end = time.monotonic() + RENAME_SECONDS
    while True:
        try:
            return os.rename(src, dst)
        except PermissionError:
            if os.name != 'nt' or time.monotonic() >= end:
                raise
            time.sleep(0.1)


def recover(mods_dir, mid):
    """Tidy up after a place that was stopped: the old folder goes back when the new one never came in, and what else
    was left beside is deleted (what is held open stays for the next run)."""
    final, new, old = (Path(mods_dir) / (name + mid) for name in ('', NEW, OLD))
    if os.path.lexists(old) and not os.path.lexists(final):
        rename(old, final)
    for left in (new, old):
        try:
            remove(left)
        except OSError:
            pass


def place(files, mods_dir, mid):
    """Make mods_dir/<mid> hold exactly files ({path in the folder: file to copy}), or be gone when files is None."""
    mods_dir = Path(mods_dir)
    final, new, old = mods_dir / mid, mods_dir / (NEW + mid), mods_dir / (OLD + mid)
    recover(mods_dir, mid)
    remove(new)
    remove(old)
    if files is not None:
        try:
            new.mkdir(parents=True)
            for rel, src in files.items():
                out = new / rel
                out.parent.mkdir(parents=True, exist_ok=True)
                with open(src, 'rb') as f, open(out, 'wb') as o:   # contents only: no read-only flag comes along
                    shutil.copyfileobj(f, o)
                    o.flush()
                    os.fsync(o.fileno())
        except BaseException:   # a full disk, a cancel
            recover(mods_dir, mid)
            raise
    try:
        if os.path.lexists(final):
            rename(final, new if files is None else old)   # as new, a stop before it is deleted doesn't bring it back
        if files is not None:
            rename(new, final)
    finally:
        recover(mods_dir, mid)


def install(source, mods_dir, log=print):
    """Bring our mods' folders in mods_dir up to source; the ids it changed. Every folder is tried; FolderError then
    names those that could not be written."""
    mods_dir, changed, failed = Path(mods_dir), [], {}
    for mid, files in sources(source).items():
        try:
            have = state(files, mods_dir, mid)
            if have == CURRENT:
                continue
            if have == FOREIGN:
                log(f'mods/{mid} is not the mod that comes with XCX Recomp (no builtin = 1 in its library.ini); '
                    'left as it is')
                continue
            place(files, mods_dir, mid)
        except OSError as e:
            log(f'mods/{mid}: cannot be written: {e}')
            failed[mid] = e
            continue
        changed.append(mid)
        log(f'mods/{mid}: ' + ('installed' if have == MISSING else 'replaced'))
    if failed:
        raise FolderError(failed, changed)
    return changed
