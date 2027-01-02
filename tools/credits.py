"""Credits: docs/credits.md and the README's People section from runtime/credits.inc, and the checks on every credit line.

Who built each setting is a credit line beside its row (runtime/cfg_rows/*.inc, CFG_CREDIT and CFG_CREDIT_PARTS); the
people and projects of the F1 menu's Credits tab are runtime/credits.inc. docs/credits.md (what everyone did) and the
README's People section (their names) are written from the same file, so they never disagree. runtime/cfg_rows/README.md,
"Credits", says how to credit a new setting.

    python tools/credits.py            checks (tests/credits_test.py runs the same); exit 1 on a problem
    python tools/credits.py --write    writes docs/credits.md and the README's People section from runtime/credits.inc
    python tools/credits.py --sort     puts the contributors in order, the most commits first as GitHub counts them (needs
                                       the network), then does --write; collaborators keep their order (docs/releasing.md)
    python tools/credits.py --release 0.4.0 [--since REF]
                                       lists who changed what in that release by the changelog and has no item of that version,
                                       then the versions no release has (by git's v tags). --since leaves out what the
                                       release before had already: its tag, or its branch (origin/release-0.3) while it
                                       has none; without --since a version that has no tag yet counts as no release.
                                       Changes nothing

Checked: every setting row (a CFG_ROW outside the test rows) has a credit line for its row; a credit line names a
setting that has a row and, for a value, one of the row's values, once; at most 16 names, each under 40 characters,
all of them under 128 bytes (runtime/credits.c); parts name other values of the same row; every name
in a credit line is a person of runtime/credits.inc, by their GitHub name, and so is each name a changelog entry
credits (changelog/<n>.md, "(#n, by a and b)" at the end of a line), so a first contribution comes with an entry;
no person is listed twice; each has at least one item, every item is under a topic and names the release it first came in,
earlier work comes last, and every text is a sentence; the name someone goes by (CREDIT_CONTRIBUTOR_AS) is 1 to 39 bytes
without a "|", and a line's names stay under 128 bytes with those; docs/credits.md and the README's People section are
what --write would write.
"""
import json
import re
import subprocess
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import cfg_rows  # noqa: E402

INC = ROOT / 'runtime' / 'credits.inc'
README = ROOT / 'README.md'
PAGE = ROOT / 'docs' / 'credits.md'
BEGIN = '<!-- people: written by tools/credits.py from runtime/credits.inc; edit that file, then run it with --write -->'
END = '<!-- people: end -->'
# An entry, its strings each one or more adjacent C strings: CREDIT_ITEM("0.3.0", "Long " "text.")
_STR = r'(?:"[^"\\]*"\s*)+'
_ENTRY = re.compile(rf'^CREDIT_(\w+)\s*\(\s*({_STR}(?:,\s*{_STR})*)\)\s*(?://.*)?$')
FIELDS = {'COLLABORATOR': 1, 'CONTRIBUTOR': 1, 'CONTRIBUTOR_AS': 2, 'TOPIC': 1, 'ITEM': 2, 'EARLIER': 3, 'PROJECT': 3}


def people(path=INC):
    """{'COLLABORATOR': [name], 'CONTRIBUTOR': [...], 'PROJECT': [(name, by, what)], 'SHOWN': {name: shown name},
    'DID': {name: [('TOPIC', heading) | ('ITEM', version, text) | ('EARLIER', versions, text, after)]}} in file order, name
    the GitHub name; SHOWN has the contributors who go by another one. Anything but these entries, comments and blank
    lines raises ValueError: a subset of what the compiler takes (no escaped quotes, no comment inside an entry
    that goes on over lines), so the file stays simple to read and to check."""
    out = {'COLLABORATOR': [], 'CONTRIBUTOR': [], 'PROJECT': [], 'SHOWN': {}, 'DID': {}}
    lines = Path(path).read_text(encoding='utf-8').splitlines()
    n, did = 0, None
    while n < len(lines):
        start, s = n + 1, lines[n].strip()
        n += 1
        if not s or s.startswith('//'):
            continue
        # a long text goes on as adjacent C strings on the lines after, up to the closing parenthesis
        while not re.search(r'"\s*\)\s*(?://.*)?$', s) and n < len(lines) and lines[n].strip().startswith('"'):
            s += ' ' + lines[n].strip()
            n += 1
        m = _ENTRY.match(s)
        kind = m.group(1) if m else ''
        fields = [''.join(re.findall(r'"([^"\\]*)"', f)) for f in re.findall(_STR, m.group(2))] if m else []
        if FIELDS.get(kind) != len(fields):
            raise ValueError(f'{Path(path).name}:{start}: not a {" / ".join("CREDIT_" + k for k in FIELDS)} entry with its '
                             f'fields: {s}')
        if kind == 'PROJECT':
            out[kind].append(tuple(fields))
            did = None
        elif kind in ('TOPIC', 'ITEM', 'EARLIER'):
            if did is None:
                raise ValueError(f'{Path(path).name}:{start}: a CREDIT_{kind} belongs under a person: {s}')
            did.append((kind, *fields))
        else:
            name = fields[0]
            if kind == 'CONTRIBUTOR_AS':
                out['SHOWN'][name] = fields[1]
            out['CONTRIBUTOR' if kind == 'CONTRIBUTOR_AS' else kind].append(name)
            did = out['DID'].setdefault(name, [])
    return out


GROUPS = (('Collaborators', 'COLLABORATOR'), ('Contributors', 'CONTRIBUTOR'))


def section(p=None):
    """The README's People section, between its markers (included): the names, and where to read what they did."""
    p = p or people()
    lines = [BEGIN, '']
    for title, kind in GROUPS:
        names = ', '.join(f'[{p["SHOWN"].get(name, name)}](https://github.com/{name})' for name in p[kind])
        lines += [f'**{title}:** {names}', '']
    lines += ['What each of them did is in [Credits](docs/credits.md) and on the F1 menu\'s Credits tab, with the authors whose mods '
              'the mod library lists and the community cheat list\'s authors. Each setting in the F1 menu names who added it '
              'under its description.', '', END]
    return '\n'.join(lines)


def page(p=None):
    """docs/credits.md: what everyone did, as the F1 menu's Credits tab has it."""
    p = p or people()
    lines = ['# Credits', '', '<!-- written by tools/credits.py from runtime/credits.inc; edit that file, then run it with --write -->', '',
             'The people who build XCX Recomp, and what each of them did. The number after each line is the release it first came '
             'in; earlier work, which something else has replaced since, names the releases it was in. The F1 menu\'s Credits tab shows '
             'the same, with the mod authors and the authors of the cheat codes.', '']
    for title, kind in GROUPS:
        lines += [f'## {title}', '']
        for name in p[kind]:
            lines += [f'### [{p["SHOWN"].get(name, name)}](https://github.com/{name})', '']
            if name in p['SHOWN']:
                lines += [f'{name} on GitHub', '']
            last = None
            for what, *f in p['DID'][name]:
                if what == 'TOPIC' or (what == 'EARLIER' and last != 'EARLIER'):
                    lines += ([''] if last in ('ITEM', 'EARLIER') else []) + [f'**{f[0] if what == "TOPIC" else "Earlier work"}**', '']
                if what == 'ITEM':
                    lines.append(f'- {f[1]} *({f[0]})*')
                elif what == 'EARLIER':
                    lines.append(f'- {f[1]} *({f[0]})* {f[2]}')
                last = what
            lines.append('')
    lines += ['## Built on', '', 'The projects XCX Recomp is made from. The [README](../README.md#credits) lists them all, and '
              '[THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md) has their licenses.', '']
    lines += [f'- **{name}** by {by}: {what}' for name, by, what in p['PROJECT']]
    return '\n'.join(lines) + '\n'


def readme_with(text, sec):
    """text with its People section replaced by sec; ValueError without the markers."""
    i, j = text.find(BEGIN), text.find(END)
    if i < 0 or j < i:
        raise ValueError(f'README.md has no People section between "{BEGIN}" and "{END}"')
    return text[:i] + sec + text[j + len(END):]


CONTRIBUTORS = 'https://api.github.com/repos/jmars125/xcx-recomp/contributors?anon=1&per_page=100'
# Commits whose address belongs to no GitHub account are counted under the name in the commit.
NO_ACCOUNT = {'Silent': 's-ilent', 'Simon W. Jackson': 'simonwjackson'}
_CONTRIBUTOR = re.compile(r'^\s*CREDIT_CONTRIBUTOR(?:_AS)?\s*\(\s*"([^"\\]*)"')
_TOP = re.compile(r'^\s*CREDIT_(?:COLLABORATOR|CONTRIBUTOR|CONTRIBUTOR_AS|PROJECT)\s*\(|^//')   # what ends a contributor's entry
_DID = re.compile(r'^\s*CREDIT_(?:TOPIC|ITEM|EARLIER)\s*\(')


def commits(rows):
    """{github name in lower case: commits} from GitHub's list of contributors; prints the ones it can't name."""
    out = {}
    for row in rows:
        if not row.get('login') and row.get('name') not in NO_ACCOUNT:
            print(f'no GitHub account: {row["contributions"]} commit(s) by "{row.get("name")}" (NO_ACCOUNT can name them)')
        name = (row.get('login') or NO_ACCOUNT.get(row.get('name'), '')).lower()
        if name:
            out[name] = out.get(name, 0) + row['contributions']
    return out


def sorted_inc(text, count):
    """The text of credits.inc with its contributors by count, the highest first, each with all that is under them; equal
    ones, and those GitHub counts nothing for (someone else carried their work in), stay in the order they had. Their
    entries must stand together."""
    lines = text.splitlines()
    entries, first, stop, n = [], None, None, 0
    while n < len(lines):
        m = _CONTRIBUTOR.match(lines[n])
        if not m:
            n += 1
            continue
        end = n + 1
        while end < len(lines) and not _TOP.match(lines[end]):
            end += 1
        if first is None:
            first = n
        elif n != stop:
            raise ValueError(f'credits.inc:{n + 1}: the contributors must stand together, with nothing between them')
        entries.append((m.group(1), '\n'.join(lines[n:end]).rstrip()))
        n = stop = end
    if first is None:
        return text
    for k in range(stop, len(lines)):   # a comment line ended the last one: what follows it would change hands
        if _DID.match(lines[k]):
            raise ValueError(f'credits.inc:{k + 1}: a comment line inside a contributor\'s entry: put it above the entry')
        if _TOP.match(lines[k]) and not lines[k].startswith('//'):
            break
    entries.sort(key=lambda e: -count.get(e[0].lower(), 0))
    return '\n'.join([*lines[:first], '\n\n'.join(e for _, e in entries), *([''] + lines[stop:] if stop < len(lines) else [])]) + '\n'


CHANGELOG = ROOT / 'changelog'
# The credit at the end of a changelog entry: "(#12, by a)" or "(#12, #7, by a, b and c)".
_BY = re.compile(r'\((?:#\d+, )*by ([^()]+)\)\s*$')


_VERSION = r'\d+\.\d+\.\d+'


def did_problems(name, did):
    """What is wrong with what is under a person in credits.inc."""
    out, last = [], None
    if not any(d[0] != 'TOPIC' for d in did):
        out.append('nothing they did: add a CREDIT_TOPIC and a CREDIT_ITEM')
    for kind, *f in did + [('END',)]:
        if last == 'TOPIC' and kind != 'ITEM':
            out.append('a CREDIT_TOPIC without a CREDIT_ITEM under it')
        if kind == 'ITEM' and last not in ('TOPIC', 'ITEM'):
            out.append(f'"{f[1][:40]}" is not under a CREDIT_TOPIC')
        if kind == 'TOPIC' and last == 'EARLIER':
            out.append(f'the topic "{f[0]}" comes after a CREDIT_EARLIER: earlier work goes last')
        if kind == 'ITEM' and not re.fullmatch(_VERSION, f[0]):
            out.append(f'"{f[0]}" is not a release like 0.3.0')
        if kind == 'EARLIER' and not re.fullmatch(rf'{_VERSION} to {_VERSION}|From {_VERSION}|Never in a release', f[0]):
            out.append(f'"{f[0]}" is not "0.1.6 to 0.2.1", "From 0.1.6" or "Never in a release"')
        out += [f'"{t[:40]}" does not end with a period' for t in (f[1:] if kind in ('ITEM', 'EARLIER') else []) if not t.endswith('.')]
        last = kind
    return [f'runtime/credits.inc: {name}: {line}' for line in out]


def problems(runtime=ROOT / 'runtime', readme=README, inc=INC, changelog=CHANGELOG, credits_page=PAGE):
    """Every problem found, as lines; [] when all is well."""
    out = []
    p = people(inc)
    listed = p['COLLABORATOR'] + p['CONTRIBUTOR']
    names = set(listed)
    for name in sorted({n for n in listed if listed.count(n) > 1}):
        out.append(f'runtime/credits.inc: {name} is listed twice; one entry each')
    for name, did in p['DID'].items():
        out += did_problems(name, did)
    for name, by, *_ in p['PROJECT']:
        if len(f'{name} by {by}'.encode('utf-8')) >= 160:
            out.append(f'runtime/credits.inc: "{name[:40]}" by "{by[:40]}": at most 155 bytes together')
    github = {shown: name for name, shown in p['SHOWN'].items()}   # to point a shown name at the GitHub one

    def unknown(name, otherwise):
        return f'use their GitHub name, {github[name]}' if name in github else otherwise
    for name, shown in p['SHOWN'].items():
        if not shown or '|' in shown or len(shown.encode('utf-8')) >= 40:
            out.append(f'runtime/credits.inc: "{shown}", the name {name} goes by: 1 to 39 bytes, no "|"')
    rows = {key: (f, values) for f, _, kind, key, _, _, values, _ in cfg_rows.rows(runtime) if kind == 'ROW'}
    credited, seen = set(), set()
    for f, n, kind, key, value, by, extra in cfg_rows.credits(runtime):
        where = f'{f}:{n}'
        if (key, value) in seen:
            out.append(f'{where}: {key}{"" if value is None else " " + value} is credited twice; one line each')
        seen.add((key, value))
        if key not in rows:
            out.append(f'{where}: a credit line for {key}, which has no CFG_ROW')
            continue
        values = rows[key][1].split('|') if rows[key][1] and '..' not in rows[key][1] else []
        if value is None:
            credited.add(key)
        elif value not in values:
            out.append(f'{where}: {key} has no value "{value}" (its values: {rows[key][1]})')
        if kind == 'CREDIT_PARTS':
            for part in extra.split('|'):
                if part not in values or part == value:
                    out.append(f'{where}: part "{part}" is not another value of {key}')
            continue
        parts = by.split('|')
        if len('|'.join(p['SHOWN'].get(n, n) for n in parts).encode('utf-8')) >= 128 > len(by.encode('utf-8')):
            out.append(f'{where}: the names these people go by are over 127 bytes together')
        if len(parts) > 16 or len(by.encode('utf-8')) >= 128 or any(not n or len(n) >= 40 for n in parts):
            out.append(f'{where}: at most 16 names, none empty, each under 40 characters, all under 128 bytes')
        for name in parts:
            if name not in names:
                out.append(f'{where}: "{name}" is not a collaborator or contributor in runtime/credits.inc: '
                           + unknown(name, 'add a CREDIT_CONTRIBUTOR entry for them'))
    for key, (f, _) in sorted(rows.items()):
        if not f.startswith(cfg_rows.TEST_PREFIX) and key not in credited:
            out.append(f'{f}: {key} has no credit line: add CFG_CREDIT("{key}", NULL, "<GitHub name>", NULL) under its row')
    for entry in sorted(Path(changelog).glob('*.md')) if Path(changelog).is_dir() else []:
        if entry.name == 'README.md':
            continue
        for n, line in enumerate(entry.read_text(encoding='utf-8-sig').splitlines(), 1):
            m = _BY.search(line) if line.startswith('- ') else None
            for name in re.split(r',\s*(?:and\s+)?|\s+and\s+', m.group(1)) if m else []:
                if name not in names:
                    out.append(f'changelog/{entry.name}:{n}: "{name}" built this but is not a collaborator or contributor '
                               f'in runtime/credits.inc: {unknown(name, "add a CREDIT_CONTRIBUTOR entry for them")}')
    try:
        text = Path(readme).read_text(encoding='utf-8')
        if readme_with(text, section(p)) != text:
            out.append('README.md: the People section differs from runtime/credits.inc: run python tools/credits.py --write')
    except ValueError as e:
        out.append(str(e))
    if not Path(credits_page).is_file() or Path(credits_page).read_text(encoding='utf-8') != page(p):
        out.append('docs/credits.md differs from runtime/credits.inc: run python tools/credits.py --write')
    return out


def changes_by_person(entries, hidden=False):
    """{github name: ["#12 the change"]} from [(pull request, area, lines)], in the areas players and mod authors see, or in
    the hidden ones."""
    import gather_changelog   # it imports this file
    out = {}
    for number, area, lines in entries:
        if (area in gather_changelog.HIDDEN_AREAS) != hidden:
            continue
        for line in lines:
            m = _BY.search(line)
            for name in re.split(r',\s*(?:and\s+)?|\s+and\s+', m.group(1)) if m else []:
                out.setdefault(name, []).append(f'#{number} {line[2:m.start()].strip()}')
    return out


def release_report(version, entries, p, released):
    """What --release prints, as lines: who of entries has nothing under version in p (people()), everyone else's numbers,
    and the versions in p that are neither released (a set; empty: not known) nor this one."""
    def items_of(name):
        return sum(d[0] == 'ITEM' and d[1] == version for d in p['DID'].get(name, []))
    missing, rest, seen = [], [], changes_by_person(entries)
    for name, did in sorted(seen.items(), key=lambda x: -len(x[1])):
        items = items_of(name)
        if items:
            rest.append(f'{name}: {len(did)} change(s), {items} item(s)')
        else:
            missing += [f'{name}: {len(did)} change(s), no item', *(f'    {d}' for d in did)]
    out = [f'No item of {version} yet:', *missing] if missing else [f'Everyone with a change in {version} that players or mod authors see has an item of it.']
    hidden = [f'{name}: {d}' for name, did in changes_by_person(entries, True).items() if name not in seen and not items_of(name) for d in did]
    out += ['', 'No item, and only Documentation or Internal changes:', *hidden] if hidden else []
    out += ['', f'Have items of {version}; does each still cover it?', *rest] if rest else []
    wrong = [f'{name}: "{d[2][:60]}" says {v}' for name, did in p['DID'].items() for d in did if d[0] != 'TOPIC'
             for v in re.findall(_VERSION, d[1]) if v != version and v not in released] if released else []
    if not released:
        out += ['', 'git has no v tags here: the versions are not checked (git fetch --tags).']
    return out + (['', 'No such release:', *wrong] if wrong else [])


def release(version, since=None):
    """release_report of the files in changelog/."""
    import gather_changelog as gc
    files = gc.entry_files(CHANGELOG)
    if since:   # that tree's files, and what its CHANGELOG.md lists when it gathered and deleted them
        had = set(re.findall(r'^changelog/(\d+)\.md$', gc.git(ROOT, 'ls-tree', '--name-only', since, 'changelog/'), re.M))
        had |= set(re.findall(r'^- .*\(#(\d+)[^()]*\)\s*$', gc.git(ROOT, 'show', f'{since}:CHANGELOG.md'), re.M))
        files = [f for f in files if f.stem not in had]
    tags = {t[1:] for t in gc.git(ROOT, 'tag', '--list', 'v*').split() if re.fullmatch('v' + _VERSION, t)}
    if since and tags:   # that release may still be a candidate, without its tag
        tags |= set(re.findall(rf'^{_VERSION}', gc.git(ROOT, 'show', f'{since}:VERSION')))
    return release_report(version, gc.gather(files), people(), tags)


def main():
    m = re.fullmatch(rf'--release ({_VERSION})(?: --since (\S+))?', ' '.join(sys.argv[1:]))
    if m:
        if hasattr(sys.stdout, 'reconfigure'):   # the changelog may hold any language; redirected on Windows, this would be cp1252
            sys.stdout.reconfigure(encoding='utf-8')
        print('\n'.join(release(*m.groups())))
        return 0
    if sys.argv[1:] == ['--sort']:
        people()   # a malformed file or a README without its markers stops here, before anything is written
        readme_with(README.read_text(encoding='utf-8'), '')
        try:
            with urllib.request.urlopen(CONTRIBUTORS, timeout=30) as r:
                count = commits(json.load(r))
        except (OSError, ValueError) as e:
            sys.exit(f'credits: GitHub gave no list of contributors ({e}); nothing changed')
        INC.write_text(sorted_inc(INC.read_text(encoding='utf-8'), count), encoding='utf-8', newline='\n')
        for name in people()['CONTRIBUTOR']:
            print(f'{count.get(name.lower(), 0):5} {name}')
    if sys.argv[1:] in (['--write'], ['--sort']):
        text = README.read_text(encoding='utf-8')
        README.write_text(readme_with(text, section()), encoding='utf-8', newline='\n')
        PAGE.write_text(page(), encoding='utf-8', newline='\n')
        print('README.md: People section written; docs/credits.md written')
        return 0
    if sys.argv[1:]:
        sys.exit(__doc__)
    found = problems()
    for line in found:
        print(line)
    print(f'credits: {len(found)} problem(s)' if found else 'credits: ok')
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
