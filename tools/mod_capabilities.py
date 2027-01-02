"""What a mod can ask of the game, and since which release: checks tools/data/mod-capabilities.json and writes the table
for mod authors from it (docs/mod-capability-list.md). docs/mod-capabilities.md says how a name is added, deprecated and
removed.

Run this after changing the list; tests/mod_capabilities_test.py fails while the table is not current.

    python tools/mod_capabilities.py [--check]

A release fills in what is still null in the list: tools/gather_changelog.py --release does that (release, below).
"""
import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / 'tools' / 'data' / 'mod-capabilities.json'
TABLE = ROOT / 'docs' / 'mod-capability-list.md'
FORMAT = 1
KINDS = ('capability', 'feature', 'build', 'install')
NEEDED, MAY = ('name', 'kind', 'since', 'what', 'docs'), ('deprecated', 'removed', 'urgent')
DEPRECATED = ('in', 'gone', 'use', 'guide')
NAME = re.compile(r'[a-z][a-z0-9._-]{0,62}\Z')   # as mod_id_ok, runtime/mod_state.c
# Those of 0.3.0 without a capability of the same name. Every later one has one, so nothing is added here.
ALONE = {'feature': {'battle-spoils', 'enemy-index-stages', 'feats', 'positioning', 'stack-size', 'target-lines'}, 'build': {'facial-hair'}}
VERSION = re.compile(r'(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\Z')


class Wrong(Exception):
    pass


def no_twins(pairs):
    if len({k for k, _ in pairs}) != len(pairs):
        raise Wrong(f'a key is there twice: {", ".join(k for k, _ in pairs)}')
    return dict(pairs)


def parse(text):
    return json.loads(text, object_pairs_hook=no_twins)


def text_of(data):
    """The file, one entry a line: what a release fills in and what master adds meanwhile then merge by themselves."""
    head = ''.join(f'{json.dumps(k)}: {json.dumps(v, ensure_ascii=False)}, ' for k, v in data.items() if k != 'names')
    return '{' + head + '"names": [\n' + ',\n'.join('  ' + json.dumps(e, ensure_ascii=False) for e in data['names']) + '\n]}\n'


def number(version):
    """(0, 4, 0), or None for what is no release's version."""
    m = isinstance(version, str) and VERSION.match(version)
    return tuple(map(int, m.groups())) if m else None


def label(entry):
    return f'{entry.get("kind")} {entry.get("name")}'


def minor_after(later, earlier):
    return later[:2] > earlier[:2]


def is_file(path):
    return (ROOT / path).is_file()


def entry_problems(e, names, exists):
    """What is wrong with one entry. names: every entry by its name; exists(path): whether the repository has the file."""
    missing, unknown = [k for k in NEEDED if k not in e], [k for k in e if k not in NEEDED + MAY]
    if missing or unknown:
        yield f'has no {", ".join(missing)}' if missing else f'has a key nobody reads: {", ".join(unknown)}'
        return
    if e['kind'] not in KINDS:
        yield f'kind is one of {", ".join(KINDS)}'
    if not isinstance(e['name'], str) or not NAME.match(e['name']):
        yield 'a name is a-z first, then a-z, 0-9, ".", "_" and "-", 63 at most'
    if not isinstance(e['what'], str) or not e['what'].strip() or re.search(r'[|\n]', e['what']):
        yield 'what is one line for authors, without "|"'
    if not isinstance(e['docs'], str) or not e['docs'].startswith('docs/') or not exists(e['docs'].split('#')[0]):
        yield f'docs names no page of docs/: {e["docs"]}'
    since = number(e['since'])
    if e['since'] is not None and not since:
        yield 'since is the first full release that has it, like "0.3.0", or null while none does'
        return
    old, going, urgent = e.get('deprecated'), 'removed' in e, e.get('urgent')
    if e['kind'] in ('feature', 'build') and str(e['name']) not in ALONE[e['kind']]:
        own = [number(x.get('since')) for x in names[str(e['name'])] if x.get('kind') == 'capability' and 'removed' not in x]
        if going and own:
            yield 'is removed, and the capability of the same name is not: a mod that requires it would load and do nothing'
        elif not going and not any(not since or has and has <= since for has in own):
            yield 'needs a capability of the same name that is no later, for mods to require: without one an older game offers a mod it can\'t run'
    if not since and (old is not None or going or urgent is not None):
        yield 'no release has it yet: take the entry out instead of deprecating or removing it'
        return
    if 'urgent' in e and (not isinstance(urgent, str) or not urgent.strip() or re.search(r'[|\n]', urgent)):
        yield 'urgent is the reason it went without notice, in words: one line, without "|"'
    if urgent and not going:
        yield 'urgent is for a name that is removed'
    removed = number(e.get('removed'))
    if e.get('removed') is not None and not removed:
        yield 'removed is the release that took it out, or null while none did'
        return
    if removed and removed <= since:
        yield 'removed comes after since'
    if 'deprecated' not in e:
        if going and not urgent:
            yield 'removed without notice: deprecate it first, or give the reason in "urgent"'
        return
    if not isinstance(old, dict) or set(old) != set(DEPRECATED):
        yield f'deprecated has {", ".join(DEPRECATED)}'
        return
    told, gone = number(old['in']), number(old['gone'])
    if old['in'] is not None and not told:
        yield 'deprecated.in is the first release that says so, or null while none does'
    elif told and told < since:
        yield 'deprecated.in comes before since'
    if not gone or gone[2]:
        yield 'deprecated.gone is the earliest release without it, a minor like "0.6.0"'
    elif told and not minor_after(gone, told):
        yield f'deprecated.gone is a later minor than {old["in"]}, which is the first release that says so'
    if going and not urgent:
        if not told:
            yield 'removed before a release said that it is deprecated'
        elif removed and removed[2]:
            yield 'only a minor removes a name, not a patch'
        elif removed and gone and removed < gone:
            yield f'removed in {e["removed"]}, and authors were told {old["gone"]} at the earliest'
    use = old['use']
    if not isinstance(use, list) or not use or not all(isinstance(u, str) for u in use):
        yield 'deprecated.use names what takes its place'
        use = []
    others = {u: [x for x in names.get(u, []) if x is not e] for u in use}
    leaving = [u for u, found in others.items() if found and all('removed' in x or 'deprecated' in x for x in found)]
    for u in use:
        if not others[u]:
            yield f'deprecated.use names {u}, which is not in the list'
        elif u in leaving and not told and not going:
            yield f'deprecated.use names {u}, which is deprecated or removed itself'
    if told and not going and use and len(leaving) == len(others):   # one of them may go once authors were told, not all
        yield f'deprecated.use names only what is deprecated or removed itself ({", ".join(use)}): add what authors use now'
    if not isinstance(old['guide'], str) or not re.match(r'docs/.+\.md(#.+)?\Z', old['guide']) or not exists(old['guide'].split('#')[0]):
        yield f'deprecated.guide names no page of docs/: {old["guide"]}'


def problems(data, exists=is_file):
    """What is wrong with the list, a sentence each."""
    if not isinstance(data, dict) or data.get('format') != FORMAT or not isinstance(data.get('names'), list) or \
            not all(isinstance(e, dict) for e in data['names']):
        return [f'the list is {{"format": {FORMAT}, "names": [entries]}}']
    names, seen, out = {}, set(), []
    for e in data['names']:
        names.setdefault(str(e.get('name')), []).append(e)
    for e in data['names']:
        if label(e) in seen:
            out.append(f'{label(e)}: is there twice. A name is never used again, a removed one neither')
        seen.add(label(e))
        out += [f'{label(e)}: {p}' for p in entry_problems(e, names, exists)]
    return out


def kept_problems(data, before):
    """What the releases before promised and the list doesn't keep. before: their lists, as released() gives them."""
    def value(e, key):
        return (e.get('deprecated') or {}).get(key[11:]) if key.startswith('deprecated.') else e.get(key)
    now, out = {label(e): e for e in data['names']}, []
    lists = {version: {label(e): e for e in old['names']} for version, old in before}
    newest = max(map(number, lists), default=(0, 0, 0))
    for who in dict.fromkeys(who for had in lists.values() for who in had):
        if who not in now:
            out.append(f'{who}: is in {next(v for v, had in lists.items() if who in had)} and gone from the list. '
                       'An entry stays for good; a name that was taken out has "removed"')
    for who, e in now.items():
        was = {version: had[who] for version, had in lists.items() if who in had}
        for key in 'since', 'deprecated.in', 'removed':
            at, said = value(e, key), {v: value(x, key) for v, x in was.items() if value(x, key)}
            # a patch and the minor after it may both have filled in their own number
            first = min(said.values(), key=number, default=None)
            if key == 'since' and first and at != first:
                out.append(f'{who}: since is {first}, as {", ".join(said)} said')
            elif key == 'removed' and first and at != first:
                out.append(f'{who}: was removed in {first}, and a removed name never comes back: use a new one')
            elif key == 'deprecated.in':
                silent = [v for v, had in lists.items() if number(at) and number(v) >= number(at) and not (had.get(who) or {}).get('deprecated')]
                if silent or lists and number(at) and number(at) <= newest and at not in said.values():
                    out.append(f'{who}: deprecated.in is {at}, and {"not in the list of " + ", ".join(silent) if silent else "no release says so in its list"}. '
                               'Write null: the next release fills it in, and the notice counts from there')
            elif at in lists and said.get(at) != at or lists and not said and number(at) and number(at) <= newest:
                out.append(f'{who}: {key} is {at}, and no release says so in its list. Write null: the next release fills it in')
        gone = max((value(x, 'deprecated.gone') for x in was.values() if value(x, 'deprecated.gone')), key=number, default=None)
        if gone and 'urgent' not in e:
            new = value(e, 'deprecated.gone')
            if new and number(new) and number(new) < number(gone):
                out.append(f'{who}: deprecated.gone is {new}, and authors were told {gone} at the earliest')
    return out


def git_env():
    """Without the repository that git names to what it starts, a rebase's --exec or a hook: -C alone says which one is meant."""
    return {k: v for k, v in os.environ.items() if not k.startswith('GIT_') or k.startswith('GIT_CONFIG')}


def released(root=ROOT):
    """The lists of the releases this branch contains, as (version, list). None without git or its tags; raises Wrong when git can't say."""
    def git(*args):
        return subprocess.run(['git', '-C', str(root), *args], capture_output=True, encoding='utf-8', errors='replace', env=git_env())
    if not (Path(root) / '.git').exists():   # the source on its own
        return []
    out, path = [], SOURCE.relative_to(ROOT).as_posix()
    try:
        tags = git('tag', '--merged', 'HEAD', '--list', 'v*')
    except FileNotFoundError:
        return []
    if tags.returncode:
        raise Wrong(f'git can\'t say which releases there were: {tags.stderr.strip()}')
    for tag in tags.stdout.split():
        show = git('show', f'{tag}:{path}') if number(tag[1:]) else None
        if show and not show.returncode:   # the older ones have no list
            try:
                old = parse(show.stdout)
            except (Wrong, ValueError) as e:
                raise Wrong(f'the list of {tag} can\'t be read: {e}')
            if not isinstance(old, dict) or not isinstance(old.get('names'), list) or not all(isinstance(e, dict) for e in old['names']):
                raise Wrong(f'the list of {tag} has no names')
            out.append((tag[1:], old))
    return out


def compared(before):
    return 'Held to what these releases promised mods: ' + ', '.join(v for v, _ in before) + '.' if before else \
        'No release with a list of what mods can ask for is in this clone, so there was no promise to hold this one to. Once one is out: git fetch --tags'


def release(data, version):
    """The list as the release version carries it: every null is this release's. Returns it with lines on what is new; raises
    Wrong, with all that is wrong, before anything is written."""
    data, news = json.loads(json.dumps(data)), {'New': [], 'Deprecated': [], 'Removed': []}
    here, wrong, due = number(version), [], []
    for e in data['names']:
        old = e.get('deprecated')
        if e['since'] is None:
            e['since'] = version
            news['New'].append(e['name'])
        if old and old['in'] is None:
            old['in'] = version
            news['Deprecated'].append(e['name'])
        if 'removed' in e and e['removed'] is None:
            e['removed'] = version
            news['Removed'].append(e['name'])
        for key, at in (('since', e['since']), ('deprecated.in', old and old['in']), ('removed', e.get('removed'))):
            if at and number(at) > here:
                wrong.append(f'{label(e)}: {key} is {at}, and this is {version}. Write null: the release fills it in')
        if old and 'removed' not in e and number(old['gone']) <= here:
            due.append(e['name'])
    wrong += problems(data)
    if wrong:
        raise Wrong('\n'.join(wrong))
    lines = [f'{what} for mods in {version}: {", ".join(names)}.' for what, names in news.items() if names]
    if due:
        lines.append(f'Deprecated, and past the release they were to stay until: {", ".join(due)}.')
    return data, lines


def for_release(source, version):
    """release() for the list in the file source, held to what the releases before it promised."""
    if not number(version):
        raise Wrong(f'{version} is no version of a release, like 0.3.0')
    data = parse(Path(source).read_text(encoding='utf-8'))
    before = released() if Path(source) == SOURCE else []   # a test's list has none
    wrong = problems(data) or kept_problems(data, before)
    if wrong:
        raise Wrong('\n'.join(wrong))
    data, lines = release(data, version)
    return data, (lines or [f'Nothing new for mods in {version} (tools/data/mod-capabilities.json).']) + ([compared(before)] if Path(source) == SOURCE else [])


# ---- the table for mod authors
HEAD = '''<!-- Made by tools/mod_capabilities.py from tools/data/mod-capabilities.json: change that file, not this one. -->
# What a mod can ask of the game

Every name a `mod.json` can give in `requires`, `features` and `build`, with the first release that has it.
[Compatibility](mods/04-compatibility.md#name-what-your-mod-needs) says how to use them, and what it means when a name is
deprecated or removed.

The copy of this page [on `master`](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-capability-list.md) is the newest: a name can be
deprecated after a release.

**Not released yet** is for what the next version brings. A mod that needs it waits in the library until a release has it.
'''
SECTIONS = (('capability', 'Capabilities', 'For `requires`: what the game has to have for your mod to work.'),
            ('feature', 'Features', 'For `features`: what is built into the game and that a mod turns on. A game that lacks one ignores it; only '
                                    '`requires` keeps your mod off that game. Where a capability has the same name, put it in `requires` too.'),
            ('build', 'Builders', 'For `build`: what the game makes for a mod on the player\'s PC. Put `mod-builds` in `requires` too, and the capability with the '
                                 'builder\'s own name where there is one.'),
            ('install', 'Ways to install a mod from the library', 'You don\'t name these: the library sees from your files which one your mod needs.'))


def page(path):
    return path.removeprefix('docs/')


def table(data):
    def row(*cells):
        return '| ' + ' | '.join(cells) + ' |'
    names, out = data['names'], [HEAD]
    old = [e for e in names if 'deprecated' in e and 'removed' not in e]
    if old:
        out += ['## Deprecated\n\nThese still work. Change your mod before the release in the third column.\n',
                row('Name', 'Deprecated in', 'Works until', 'Use instead', 'How'), '|---|---|---|---|---|']
        for e in old:
            d = e['deprecated']
            out.append(row(f'`{e["name"]}` ({e["kind"]})', d['in'] or 'the next release', f'{d["gone"]} at the earliest',
                           ', '.join(f'`{u}`' for u in d['use']), f'[Guide]({page(d["guide"])})'))
        out.append('')
    for kind, title, about in SECTIONS:
        out += [f'## {title}\n\n{about}\n', row('Name', 'What it gives you', 'Since'), '|---|---|---|']
        for e in names:
            if e['kind'] == kind and 'removed' not in e:
                out.append(row(f'[`{e["name"]}`]({page(e["docs"])})', e['what'] + (' **Deprecated.**' if 'deprecated' in e else ''),
                               e['since'] or 'Not released yet'))
        out.append('')
    gone = [e for e in names if 'removed' in e]
    if gone:
        out += ['## Removed\n', row('Name', 'Since', 'Removed in', 'Use instead', 'Why, or how to change your mod'), '|---|---|---|---|---|']
        for e in gone:
            d = e.get('deprecated')
            why = [e['urgent']] if 'urgent' in e else []
            out.append(row(f'`{e["name"]}` ({e["kind"]})', e['since'], e['removed'] or 'the next release',
                           ', '.join(f'`{u}`' for u in d['use']) if d else '', ' '.join(why + ([f'[Guide]({page(d["guide"])})'] if d else []))))
        out.append('')
    return '\n'.join(out).rstrip('\n') + '\n'


def write(data, source=SOURCE, out=TABLE):
    out.write_text(table(data), encoding='utf-8', newline='\n')
    source.write_text(text_of(data), encoding='utf-8', newline='\n')   # last: until then a release can be run again


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--check', action='store_true', help='only say whether the list is right and the table current')
    args = ap.parse_args()
    before = []
    try:
        text = SOURCE.read_text(encoding='utf-8')
        data, before = parse(text), released()
        wrong = problems(data) or kept_problems(data, before)
    except (Wrong, ValueError, OSError) as e:
        wrong = [str(e)]
    if wrong:
        sys.exit(f'{SOURCE.relative_to(ROOT).as_posix()}:\n' + '\n'.join(wrong))
    if not args.check:
        write(data)
    elif text != text_of(data) or not TABLE.is_file() or TABLE.read_text(encoding='utf-8') != table(data):
        sys.exit(f'{TABLE.relative_to(ROOT).as_posix()} is not current: run python tools/mod_capabilities.py')
    print(compared(before))


if __name__ == '__main__':
    main()
