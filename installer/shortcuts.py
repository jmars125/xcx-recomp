"""Per-user Linux launchers for an installed game. Setup itself may be a temporary AppImage mount."""
import os
import subprocess
from pathlib import Path

from .events import GAME_EXE


def desktop_dir():
    try:
        path = subprocess.check_output(['xdg-user-dir', 'DESKTOP'], text=True, timeout=3).rstrip('\n')
    except FileNotFoundError:
        path = str(Path.home() / 'Desktop')
    folder = Path(path)
    # XDG points a disabled Desktop at the home directory.
    if not folder.is_absolute() or not folder.is_dir() or folder.samefile(Path.home()):
        raise OSError('XDG_DESKTOP_DIR')
    return folder


def menu_dir():
    data = Path(os.environ.get('XDG_DATA_HOME', ''))
    if not data.is_absolute():
        data = Path.home() / '.local/share'
    folder = data / 'applications'
    folder.mkdir(parents=True, exist_ok=True)
    return folder


def create(dest, desktop):
    game = Path(dest).resolve() / GAME_EXE
    if not game.is_file():
        raise FileNotFoundError(str(game))
    if not os.access(game, os.X_OK):
        raise PermissionError(str(game))
    if any(c in str(game) for c in '\r\n\t'):
        raise ValueError(str(game))

    # Desktop entries forbid '=' in the executable token. Pass the path as a positional parameter
    # to a fixed command, never as shell code. The desktop reader removes string escapes before
    # parsing Exec quotes and percent field codes.
    def quoted(value):
        arg = ''.join('\\' + c if c in '\\"$`' else c for c in value)
        return '"' + arg.replace('\\', '\\\\').replace('%', '%%') + '"'

    command = quoted('exec "$0"')
    cwd = str(game.parent).replace('\\', '\\\\')
    entry = ('[Desktop Entry]\nType=Application\nName=XCX Recomp\n'
             f'Exec=/bin/sh -c {command} {quoted(str(game))}\nPath={cwd}\nTerminal=false\nCategories=Game;\n')
    path = (desktop_dir() if desktop else menu_dir()) / 'xcx-recomp.desktop'
    # Never follow a shortcut symlink or replace an existing entry, even one from another install.
    with path.open('x', encoding='utf-8') as f:
        f.write(entry)
        f.flush()
        if desktop:
            os.fchmod(f.fileno(), 0o755)
    return path
