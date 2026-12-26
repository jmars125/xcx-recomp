"""The manifest of the facial hair head mod, `facial-hair-styles.txt`: the text tools/beard_mod.py writes next to the mod's romfs folder and the
text runtime/avatar_beard.c reads. The format is described in docs/facial-hair-mod.md, "The manifest".

This module has no game data and needs nothing but the standard library.
"""
import hashlib
import os
import re
import tempfile

MANIFEST_NAME = 'facial-hair-styles.txt'
MANIFEST_MAGIC = 'xcx-facial-hair-styles'
MANIFEST_VERSION = 1

# the heads of the male faces 0 to 6, the ones a mod may hold
HEADS = ('fc111002', 'fc121001', 'fc121002', 'fc121003', 'fc131001', 'fc131002', 'fc131003')
ANCHOR_HEAD = 'fc111002'   # the runtime looks for the manifest beside this head's file (runtime/avatar_beard.c, MANIFEST_HEAD), so every mod has this head
MAX_UPPER, MAX_LOWER = 4, 8   # the most mustache and beard styles: the creator's grids, the saved picks and the fit values hold no more (AVATAR_BEARD_MAX_MUSTACHES, AVATAR_BEARD_MAX_BEARDS)
MAX_STRIDE = 48               # the longest vertex a style mesh may have, in bytes
MAX_BONES = 256               # the most skin bones of a head: a vertex names its bones in one byte each


class ManifestError(ValueError):
    pass


def styles_hash(upper, lower):
    """Names the list of donor styles in 16 lowercase hex digits: the first 8 bytes of the SHA-256 of the donor head names, the mustaches' first and then the
    beards', in the order of the creator's grids, joined with "\n" (no newline after the last; an empty list hashes the empty text). Two mods have the same
    hash when style n of each grid is the same donor's, so a pick saved with one is the same style in the other."""
    return hashlib.sha256('\n'.join(tuple(upper) + tuple(lower)).encode('ascii')).digest()[:8].hex()


def manifest_text(upper, lower, mesh_lines):
    """The text of facial-hair-styles.txt: the version line, the two counts, the "styles" hash, the "mesh" and "fit" lines of beard_mod.fit_manifest, then one comment per
    style naming its donor head. `upper` and `lower` are the donor head names of the styles, in the order of the creator's grids."""
    upper, lower = tuple(upper)[:MAX_UPPER], tuple(lower)[:MAX_LOWER]
    out = ['%s %d' % (MANIFEST_MAGIC, MANIFEST_VERSION), 'upper %d' % len(upper), 'lower %d' % len(lower), 'styles %s' % styles_hash(upper, lower)]
    out += mesh_lines
    for kind, names in (('upper', upper), ('lower', lower)):
        out += ['# %s %d: %s' % (kind, n, d) for n, d in enumerate(names, 1)]
    return '\n'.join(out) + '\n'


def write_manifest(folder, text):
    """Replaces the manifest of the mod folder with `text` in one step: a temporary file in the same folder takes its place, so a reader sees the old
    text or the new one and never half of it."""
    fd, temp = tempfile.mkstemp(dir=folder, prefix=MANIFEST_NAME + '.', suffix='.tmp')
    try:
        with os.fdopen(fd, 'w', encoding='utf-8', newline='\n') as f:
            f.write(text)
        os.replace(temp, os.path.join(folder, MANIFEST_NAME))
    except BaseException:
        if os.path.exists(temp):
            os.remove(temp)
        raise


def whole(text, signed=False):
    """The number in `text`, which must be one to nine ASCII digits (with a leading minus when `signed`); ValueError for anything else. int() alone also
    reads other scripts' digits, underscores and numbers of any length."""
    if not re.fullmatch('-?[0-9]{1,9}' if signed else '[0-9]{1,9}', text):
        raise ValueError(text)
    return int(text)


def parse_run(text):
    """'7' or '3-17' as (first, last); ValueError for anything else."""
    ends = text.split('-')
    if len(ends) > 2:
        raise ValueError(text)
    return whole(ends[0]), whole(ends[-1])


def parse_manifest(text):
    """Reads facial-hair-styles.txt. Returns {'version', 'upper', 'lower', 'styles', 'meshes', 'fits'}: the counts limited to 0..MAX_UPPER and 0..MAX_LOWER, the
    hash of the "styles" line (None when the file has none: the line is optional), one dict per
    "mesh" line (head, upper, n, offset, stride, first, last, vertices: the used vertex numbers as (first, last) runs) and one per "fit" line (head, upper, n,
    bones, first, last, pivot; none in a mod built before that line). Blank lines, comments and lines
    of another kind are skipped. The first line that is not blank or a comment must be the version line, and the version must be MANIFEST_VERSION; a
    malformed count, mesh or fit line raises ManifestError."""
    out = dict(version=None, upper=0, lower=0, styles=None, meshes=[], fits=[])
    for no, line in enumerate(text.splitlines(), 1):
        f = line.split()
        if not f or f[0].startswith('#'):
            continue

        def bad(why):
            return ManifestError('line %d: %s' % (no, why))
        if out['version'] is None:
            if f[0] != MANIFEST_MAGIC or len(f) != 2:
                raise bad('the first line must be the version line "%s %d"' % (MANIFEST_MAGIC, MANIFEST_VERSION))
            try:
                version = whole(f[1])
            except ValueError:
                raise bad('the version is not a whole number')
            if version != MANIFEST_VERSION:
                raise bad('format version %s is not the one this tool knows (%d)' % (f[1], MANIFEST_VERSION))
            out['version'] = version
        elif f[0] == MANIFEST_MAGIC:
            raise bad('a second version line')
        elif f[0] in ('upper', 'lower'):
            try:
                count = whole(f[1], signed=True) if len(f) == 2 else None
            except ValueError:
                count = None
            if count is None:
                raise bad('"%s" takes one whole number' % f[0])
            out[f[0]] = max(0, min(MAX_UPPER if f[0] == 'upper' else MAX_LOWER, count))
        elif f[0] == 'styles':
            if len(f) != 2 or not re.fullmatch('[0-9a-f]{16}', f[1]):
                raise bad('"styles" takes 16 lowercase hex digits')
            out['styles'] = f[1]
        elif f[0] in ('mesh', 'fit'):
            fields = 9 if f[0] == 'mesh' else 8
            if len(f) != fields + 1:
                raise bad('a %s line has %d fields after "%s", this one has %d' % (f[0], fields, f[0], len(f) - 1))
            head, tag = f[1], f[2]
            if head not in HEADS:
                raise bad('%s is not one of the heads this tool writes' % head)
            try:
                n = whole(tag[1:])
            except ValueError:
                n = 0
            if tag[:1] not in ('U', 'D') or not 1 <= n <= (MAX_UPPER if tag[0] == 'U' else MAX_LOWER):
                raise bad('%s is not a style (U1 to U%d, D1 to D%d)' % (tag, MAX_UPPER, MAX_LOWER))
            if f[0] == 'fit':
                try:
                    bones, first, last = (whole(v) for v in f[3:6])
                    pivot = tuple(whole(v, signed=True) for v in f[6:9])
                except ValueError:
                    raise bad('a number of the fit line does not parse')
                if not first <= last < bones <= MAX_BONES:
                    raise bad('bones %d to %d of %d are not a bone range' % (first, last, bones))
                out['fits'].append(dict(head=head, upper=tag[0] == 'U', n=n, bones=bones, first=first, last=last, pivot=pivot))
                continue
            try:
                offset, stride, first, last = (whole(v) for v in f[3:7])
                raw_first, raw_last = bytes.fromhex(f[7]), bytes.fromhex(f[8])
                runs = [parse_run(r) for r in f[9].split(',')]
            except ValueError:
                raise bad('a number or hex string of the mesh line does not parse')
            if not 1 <= stride <= MAX_STRIDE or not 0 <= first <= last:
                raise bad('offset %d, stride %d, vertices %d to %d are not a vertex range' % (offset, stride, first, last))
            if len(raw_first) != stride or len(raw_last) != stride:
                raise bad('the first and last vertex must be %d bytes each' % stride)
            if runs[0][0] != first or runs[-1][1] != last or any(a > b for a, b in runs) or any(c[0] <= b[1] for b, c in zip(runs, runs[1:])):
                raise bad('the used vertices must be ascending runs from %d to %d' % (first, last))
            out['meshes'].append(dict(head=head, upper=tag[0] == 'U', n=n, offset=offset, stride=stride, first=first, last=last, vertices=runs))
    if out['version'] is None:
        raise ManifestError('the file has no version line "%s %d"' % (MANIFEST_MAGIC, MANIFEST_VERSION))
    return out
