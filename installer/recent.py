"""The last install the setup window started, in a per-user file, so the next release (unpacked into a new folder)
starts with the form filled in and an update is one click.

    {"format": 1, "dest": "<install folder>", "base": "<game folder or .nup>",
     "style": "f1", "game" or "glass"}

Absolute paths only. Files of earlier releases name other inputs too: they are ignored, and
so is a base that is neither a game folder nor a .nup. The install folder's own
xcx-install.json records the same paths ("paths", written by installer/cli.py, recorded_paths), so a folder the player
picks by hand fills the form too; this file is the pointer to the last folder, and the fallback for paths a run that
stopped before its first save never recorded there.

Windows: %APPDATA%\\XCX Recomp\\setup.json. Linux writes nothing outside the install folder by default (docs/installer.md,
"Linux release"): the unpacked release (the tarball) keeps setup.json in its own folder, the AppImage (a read-only
mount) keeps no file, and a repository checkout uses $XDG_CONFIG_HOME/xcx-recomp/setup.json (default ~/.config). The
AppImage's Play still finds a build beside the .AppImage file (installer/play.py), and a picked install folder still
fills the form from its own xcx-install.json. XCX_SETUP_RECENT names the file to use instead, on any system: a
launcher or a player who wants the AppImage to remember sets it (tests use it too). Under RecompLauncher
(RECOMPLAUNCHER=1 with RECOMPLAUNCHER_DATA set) the file is setup.json in that data folder, ahead of everything else:
the launcher moves, backs up and uninstalls a game as its folder, so Setup reads and writes nothing outside it.

Adapted from TotK Recomp (github.com/valentderah/totk-pc-recomp, MIT), installer/recent.py and installer/gui.py
load_recent: the per-user file, the checks on load and the bounded wait for a path on a gone network share.
"""
import json
import os
import threading
from pathlib import Path

from . import extracted
from . import layout as layouts
from . import nup
from . import state as statefile
from .shaders import CHOICES

FORMAT = 1
ENV = 'XCX_SETUP_RECENT'
SOURCES = ('base',)   # the game: a folder or a .nup (installer/game_files.py)
FIELDS = ('dest',) + SOURCES
WAIT = 1.5   # seconds the window waits for load()


SETUP_ROOT = Path(__file__).resolve().parent.parent   # the release folder or the repository


def path():
    """The file, or None where Setup keeps none (the Linux AppImage)."""
    data = os.environ.get('RECOMPLAUNCHER_DATA')
    if os.environ.get('RECOMPLAUNCHER') == '1' and data:
        return Path(data) / 'setup.json'
    override = os.environ.get(ENV)
    if override:
        return Path(override)
    if os.name == 'nt':
        base = os.environ.get('APPDATA') or Path.home() / 'AppData' / 'Roaming'
        return Path(base) / 'XCX Recomp' / 'setup.json'
    if os.environ.get('APPIMAGE'):
        return None
    if layouts.is_release(SETUP_ROOT):
        return SETUP_ROOT / 'setup.json'
    base = os.environ.get('XDG_CONFIG_HOME') or Path.home() / '.config'
    return Path(base) / 'xcx-recomp' / 'setup.json'


def usable(name, value):
    """value when it is a non-empty absolute path of the right kind for the field (dest: a folder holding
    xcx-install.json; base: a game folder or a .nup), else None. Stat calls only; a path the OS rejects counts as gone."""
    if not isinstance(value, str) or not value.strip() or not os.path.isabs(value):
        return None
    try:
        p = Path(value)
        ok = (p / statefile.NAME).is_file() if name == 'dest' else bool(nup.is_nup(p) or extracted.find(p))
    except (OSError, ValueError):
        return None
    return value if ok else None


def read():
    target = path()
    if target is None:
        return {}
    try:
        data = json.loads(target.read_text(encoding='utf-8'))
    except (OSError, ValueError):
        return {}
    return data if isinstance(data, dict) else {}


def recorded_paths(dest):
    """The "paths" the CLI recorded in dest's xcx-install.json, or {}. Never raises."""
    try:
        state = statefile.load(Path(dest))
    except (statefile.StateError, OSError, ValueError):
        return {}
    paths = (state or {}).get('paths')
    return paths if isinstance(paths, dict) else {}


def recorded_shaders(dest):
    """The shader choice (now, background or off) dest's last setup recorded (installer/steps.py Prepare), or None.
    Never raises."""
    try:
        state = statefile.load(Path(dest))
    except (statefile.StateError, OSError, ValueError):
        return None
    step = ((state or {}).get('steps') or {}).get('prepare')
    value = step.get('shaders') if isinstance(step, dict) else None
    return value if value in CHOICES else None


def from_folder(dest):
    """The source paths dest's xcx-install.json recorded that still name a game, by field. Never raises."""
    recorded = recorded_paths(dest)
    return {name: v for name in SOURCES if (v := usable(name, recorded.get(name)))}


def load():
    """The form fields to prefill, by name: the recorded install folder while it still holds xcx-install.json, and
    each source path that still names a file, from that folder's own record first, then from this file. A field
    whose path moved or is gone is left out, so the window shows it empty. Never raises."""
    data = read()
    dest = usable('dest', data.get('dest'))
    out = from_folder(dest) if dest else {}
    for name in SOURCES:
        if name not in out and (v := usable(name, data.get(name))):
            out[name] = v
    if dest:
        out['dest'] = dest
    return out


def load_bounded(wait=WAIT):
    """load() in a daemon thread, waited for at most `wait` seconds: a recorded path on a disconnected network share
    can block its stat call for a long time. Nothing is prefilled when it has not returned by then."""
    out = {}
    thread = threading.Thread(target=lambda: out.update(load()), daemon=True)
    thread.start()
    thread.join(wait)
    return {} if thread.is_alive() else dict(out)


def save(dest, sources):
    """Records dest and the non-empty entries of sources (base) as absolute paths; an entry left
    empty keeps its saved value. Atomic; a failure to write is ignored, the window works without it."""
    target = path()
    if target is None:
        return
    data = kept()
    data['dest'] = os.path.abspath(dest.strip())
    for name, value in sources.items():
        if name in SOURCES and isinstance(value, str) and value.strip():
            data[name] = os.path.abspath(value.strip())
    write(target, data)


def save_style(style):
    """Records the window's style (installer/theme.py STYLES) beside the paths; ignored where Setup keeps no file."""
    target = path()
    if target is not None:
        write(target, {**kept(), 'style': style})


def kept():
    return {name: v for name, v in read().items() if name in FIELDS + ('style',) and isinstance(v, str)}


def write(target, data):
    tmp = target.with_name(target.name + '.tmp')
    try:
        target.parent.mkdir(parents=True, exist_ok=True)
        tmp.write_text(json.dumps({'format': FORMAT, **data}, indent=1, ensure_ascii=False) + '\n', encoding='utf-8')
        os.replace(tmp, target)
    except OSError:
        pass


def merge_paths(previous, options):
    """The "paths" for xcx-install.json: the game the command line named, as an absolute path, else the recorded one. Only
    a path that Setup takes is kept, and a recorded one that is not there now: its drive may be unplugged."""
    game, recorded = getattr(options, 'game', None), (previous or {}).get('base')
    if game and usable('base', os.path.abspath(game)):
        return {'base': os.path.abspath(game)}
    if usable('base', recorded) or isinstance(recorded, str) and os.path.isabs(recorded) and not os.path.exists(recorded):
        return {'base': recorded}
    return {}
