"""Put the game into build/extracted/upd, where a build from this checkout reads it, and check it against known hashes.

    .venv-py314\\Scripts\\python tools\\import_game.py [--game PATH] [--out DIR]

PATH is what Setup takes (installer/game_files.py): a folder with the extracted 2.0.0 game, such as a game folder Setup
made, or a .nup. The default is input.game in config.local.toml. The work is Setup's own extraction and add-on steps
(installer/steps.py), so the result is the same: exefs/, romfs/ (romfs.bin, index.json) and aoc/<index>/. A RomFS that is
already there is hashed and kept when it is right.
"""
import argparse
import sys
import tempfile
import tomllib
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from installer import game_files, layout, steps  # noqa: E402
from installer.guilogic import Catalog  # noqa: E402
from installer.runner import InstallError  # noqa: E402


class Report:
    """The steps' reporter: a line per phase."""
    last = None

    def progress(self, step, phase, done=None, total=None, unit=None, force=False):
        if phase != self.last:
            self.last = phase
            print(f'{step}: {phase}', flush=True)

    def log(self, text):
        print(text, flush=True)

    def warning(self, id, **params):
        print(f'warning: {Catalog("en")(id, **params)}', flush=True)


def romfs_is_good(ctx):
    try:
        return steps.Extract.image_matches(ctx)
    except (OSError, ValueError, KeyError):   # none there, or an index that is no index
        return False


def import_game(game, out, temp, found=None):
    """found: the Layout to use, for the test; else this checkout's."""
    options = SimpleNamespace(game=game)
    game_files.resolve(options, temp)
    ctx = SimpleNamespace(options=options, layout=found or layout.find(ROOT), dest=out, temp=temp, reporter=Report(),
                          state={'inputs': {}, 'steps': {}}, keys={}, forced=set(), plan=lambda forced: None)
    check = steps.Check()
    check.inputs(ctx)
    check.versions(ctx)
    if not romfs_is_good(ctx):
        ctx.forced = {'extract'}   # Extract alone goes by the index beside the image
    steps.Extract().run(ctx)
    steps.Dlc().run(ctx)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--game', type=Path)
    ap.add_argument('--out', type=Path)
    args = ap.parse_args()
    if sys.version_info < (3, 14):   # a .nup is read with compression.zstd
        sys.exit('import_game: needs Python 3.14: run it with .venv-py314')
    config = ROOT / 'config.local.toml'
    given = tomllib.loads(config.read_text(encoding='utf-8')) if config.is_file() else {}
    game = args.game or given.get('input', {}).get('game')
    if not game:
        sys.exit('import_game: give --game PATH or set input.game in config.local.toml')
    out = args.out or ROOT / given.get('work', {}).get('dir', 'build') / 'extracted' / 'upd'
    try:
        with tempfile.TemporaryDirectory() as temp:
            import_game(Path(game), out.resolve(), Path(temp))
    except InstallError as e:
        sys.exit(f'import_game: {Catalog("en")(e.id, **e.params)}')
    except (OSError, ValueError) as e:   # a full disk, a file that cannot be read
        steps.remove(out / 'romfs' / 'romfs.bin.part')
        sys.exit(f'import_game: {e}')
    print(f'done: {out}')


if __name__ == '__main__':
    main()
