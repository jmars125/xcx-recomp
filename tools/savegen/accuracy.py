"""Measures how close the save generator comes to real saves (docs/save-generator.md, "How close it comes").

    python tools/savegen/accuracy.py --game <game folder> <a player's folder of dumps> [<the next player's>...]

Each dump (gamedata-*.bin or gamedata.bin, runtime/save_meta.c) is described as a recipe (describe.py), and the state of
that recipe is held against the dump it came from. So the generator knows what the player has done, as far as a recipe
says it, and is measured on the flags that leaves in a save. Two numbers, in percent:

    matched      of the flag values the state changes, those the save has too
    reproduced   of the flag values play has changed in the save, those the state gives

"Changes" is against --base, a dump of a new game, or against zeros without it. Only flags are measured: money, levels,
items, gear and Skells are mostly copied from the save into the recipe, so they would say little. What a grant line sets
in the game is not in the state here, so `reproduced` can be a little low.

Saves of one player are alike, so each argument counts as one player, and a line gives the mean of the players' own
means, and the lowest and the highest of them. No name, file name or path is printed; a save that can't be measured is
named by its player's place in the order given.

Some of what the generator writes was learned from real saves. On those saves the numbers say less than on others.
--no-held measures without all of held.py; rules elsewhere that were checked against real saves stay.
"""
import argparse
import contextlib
import io
import sys
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor
from concurrent.futures.process import BrokenProcessPool
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import describe  # noqa: E402
import held  # noqa: E402
import readback  # noqa: E402
import savegen  # noqa: E402
import state_log  # noqa: E402  (readback puts tools/ on the path)
from didyoumean import UsageError, fail  # noqa: E402
from gameconst import CHAPTER_ROWS  # noqa: E402

RANGES = (1, 5), (6, 9), (10, 12), (13, 14)
NUMBERS = 'matched', 'reproduced'
NAMES = 'gamedata.bin', 'gamedata-*.bin'
MOST_JOBS = 61                  # what Windows lets a process pool have


def flags(d):
    """{(bits, index): value} of a dump's flag values that are not 0."""
    st = readback.state(d)
    return {(bits, i): v for bits in state_log.WIDTH_BASE for i, v in st.nonzero(bits)}


def share(part, whole):
    return 100 * part / whole if whole else None


def score(real, made, base):
    """(matched, reproduced) of the flags a state makes, {(bits, index): value} like `real` and `base`."""
    def changed(d):
        return {k for k in d.keys() | base.keys() if d.get(k, 0) != base.get(k, 0)}

    def same(keys):
        return share(sum(made.get(k, 0) == real.get(k, 0) for k in keys), len(keys))
    return same(changed(made)), same(changed(real))


def measure(game, game_dir, d, base):
    """(chapter, {number: percent}) of a dump, or None for a save in the prologue, which no state is for."""
    with contextlib.redirect_stderr(io.StringIO()):
        found = describe.Description(game, game_dir, describe.from_dump(d, 'last'), d)
    if found.story < describe.STARTED:
        return None
    made = flags(describe.laid_over(found.state, base or bytes(readback.SIZE)))
    numbers = dict(zip(NUMBERS, score(flags(d), made, flags(base) if base else {})))
    chapter = min(k for k in CHAPTER_ROWS if k > found.after) if found.at else max(found.after, 1)
    return int(chapter), numbers


def mean(values):
    values = [v for v in values if v is not None]
    return sum(values) / len(values) if values else None


def table(results):
    """[(first chapter, last chapter, players, saves, {number: the players' means, lowest first})] of [(player,
    chapter, numbers)], for the ranges that have saves."""
    out = []
    for lo, hi in RANGES:
        players = defaultdict(list)
        for player, chapter, numbers in results:
            if lo <= chapter <= hi:
                players[player].append(numbers)
        if players:
            out.append((lo, hi, len(players), sum(map(len, players.values())), {
                n: sorted(m for m in (mean(x[n] for x in saves) for saves in players.values()) if m is not None)
                for n in NUMBERS}))
    return out


def cell(means):
    """The mean of the players' means, and with more than one player how far apart they are."""
    if not means:
        return '-'
    return '%.1f%%' % mean(means) + (' (%.1f to %.1f)' % (means[0], means[-1]) if len(means) > 1 else '')


def dumps(paths):
    """([(player's number, dump's bytes)], how many more there are of the same bytes)."""
    out, seen, again = [], set(), 0
    for player, path in enumerate(map(Path, paths), 1):
        files = sorted(f for n in NAMES for f in path.rglob(n) if f.is_file()) if path.is_dir() else [path]
        try:
            read = [f.read_bytes() for f in files]
        except OSError as e:
            fail('player %d: %s' % (player, e.strerror))
        if not read:
            fail('player %d: no dumps (%s) in the folder' % (player, ', '.join(NAMES)))
        for d in read:
            if d in seen:
                again += 1
            else:
                seen.add(d)
                out.append((player, d))
    return out, again


def new_game(path):
    """The bytes of --base."""
    try:
        d = Path(path).read_bytes()
    except OSError as e:
        fail('--base: %s' % e.strerror)
    if len(d) < readback.SIZE:
        fail('--base: not a whole game data dump')
    if not 0 < readback.state(d).value(*describe.STORY) < describe.STARTED:
        fail('--base: not a save of a new game, which is still in the prologue')
    return d


_worker = {}


def start(game_dir, base, no_held):
    """What each process needs once."""
    if no_held:
        held.apply = lambda st, game: None
    _worker.update(game=savegen.Game(savegen.Tables(game_dir, None)), dir=game_dir, base=base)


def work(d):
    try:
        return measure(_worker['game'], _worker['dir'], d, _worker['base'])
    except UsageError as e:
        return str(e)
    except Exception as e:      # the others are still measured; what it says could quote the save
        return 'failed with %s' % type(e).__name__


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--game', required=True, help='game folder (reads romfs/romfs.bin)')
    ap.add_argument('players', nargs='+', help="the folder with a player's dumps, or the only dump")
    ap.add_argument('--base', help='a dump of a new game: what it holds is not counted')
    ap.add_argument('--no-held', action='store_true', help='leave out what held.py adds: it was learned from real '
                    'saves')
    ap.add_argument('--jobs', type=int, default=1, help='processes at the same time (default 1; a save takes up to '
                    'half a minute)')
    a = ap.parse_args(argv)
    if a.jobs < 1:
        fail('--jobs: 1 or more')
    saves, again = dumps(a.players)
    base = new_game(a.base) if a.base else None
    setup = a.game, base, a.no_held
    start(*setup)               # here too with more processes: a wrong folder is refused before they start
    jobs = min(a.jobs, len(saves), MOST_JOBS)
    if jobs == 1:
        found = [*map(work, (d for _, d in saves))]
    else:
        try:
            with ProcessPoolExecutor(jobs, initializer=start, initargs=setup) as pool:
                found = [*pool.map(work, (d for _, d in saves))]
        except BrokenProcessPool:
            fail('a process was stopped before it was done, perhaps for lack of memory: try fewer --jobs')
    results = [(player, *x) for (player, _), x in zip(saves, found) if isinstance(x, tuple)]
    print('| chapters | players | saves | %s |' % ' | '.join(NUMBERS))
    print('|---|---|---|---|---|')
    for lo, hi, players, count, numbers in table(results):
        print('| %s | %d | %d | %s |' % ('13' if lo == 13 else '%d to %d' % (lo, hi), players, count, ' | '.join(
            cell(numbers[n]) for n in NUMBERS)))
    if a.no_held:
        print("without held.py: its lists, the marks of party members, and New LA's hexes")
    prologue = sum(x is None for x in found)
    if prologue:
        print('not measured, in the prologue: %d' % prologue)
    if again:
        print('left out, the same bytes as another: %d' % again)
    for (player, _), x in zip(saves, found):
        if isinstance(x, str):
            print('not measured, a save of player %d: %s' % (player, x))
    return 0 if results else 1


if __name__ == '__main__':
    sys.exit(main())
