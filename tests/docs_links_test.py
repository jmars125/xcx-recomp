"""The full web links to this project's own docs: readers are sent to the released ones (docs/releasing.md, "Released docs").

A relative link stays on the branch it is read on, so most links in docs/ are relative and need no care. A full link is
for a page that is read somewhere else too: README.md, which GitHub shows from master, and the pages Setup puts in the
game's folder (tools/mod_support.py), for a page that isn't there with them. Such a link names the branch `stable`, never
`master`, and a page and a heading that exist here. Whether `stable` has them already is not looked at: that takes the network. No compiler, no game files.

    python tests/docs_links_test.py -v
"""
import re
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PAGES = ('README.md', 'docs/', 'examples/mods/', 'tools/data/builtin-mods/')
FULL = re.compile(r'https://github\.com/jmars125/xcx-recomp/(?:blob|tree|raw)/(?:refs/heads/)?(master|main|HEAD|stable)(?![\w-]|\.\w)'
                  r'/?([^\s)>#?"\'`]*)(?:\?[^\s)>#"\'`]*)?(?:#([^\s)>"\'`]+))?')
# What README.md links to on master: pages for contributors, and the one that gets results between releases
README_ON_MASTER = {'docs/architecture.md', 'docs/building.md', 'docs/tester-guide.md', 'docs/tested-systems.md'}
RENAMED = 'renamed? readers need the old name until the next minor (docs/releasing.md, "Released docs")'
FENCE = re.compile(r'^ {0,3}(```+|~~~+).*?^ {0,3}\1[`~]*[ \t]*$', re.M | re.S)


def tracked():
    if (ROOT / '.git').exists():
        out = subprocess.run(['git', 'ls-files', '-z'], cwd=ROOT, capture_output=True, check=True).stdout
        return [n for n in out.decode('utf-8').split('\0') if n]
    return [p.relative_to(ROOT).as_posix() for p in sorted(ROOT.rglob('*')) if p.is_file()]    # an unpacked archive of a commit


def anchors(page):
    """The names GitHub gives a page's headings, and those the page sets itself."""
    page = FENCE.sub('', page)
    found = set(re.findall(r'<a\s+(?:id|name)="([^"]+)"', page))
    for title in re.findall(r'^ {0,3}#{1,6}[ \t]+(.+?)[ \t]*#*[ \t]*$', page, re.M):
        title = re.sub(r'!?\[([^\]]*)\]\([^)]*\)', r'\1', title)     # a link shows only its text
        name = re.sub(r'[^\w\- ]', '', re.sub(r'(?<!\w)_|_(?!\w)', '', title).lower()).replace(' ', '-')
        again, n = name, 0
        while again in found:
            n += 1
            again = f'{name}-{n}'
        found.add(again)
    return found


def problems(name, text, read):
    """What is wrong with the full links of a page. read(path) is the text of a file, None when there is none."""
    for branch, path, anchor in FULL.findall(text):
        path, anchor = path.rstrip('.,;:!/*|'), anchor.rstrip('.,;:!*|')
        link = f'{branch}/{path}' + (anchor and '#' + anchor)
        target = read(path)
        if branch != 'stable':
            yield f'{name}: {link} shows the next version: link to stable, or relative (docs/releasing.md, "Released docs")'
        elif target is None:
            yield f'{name}: {link} names no file; {RENAMED}'
        elif anchor and path.endswith('.md') and anchor not in anchors(target):
            yield f'{name}: {link} names no heading of that page; {RENAMED}'


def readme_problems(text):
    for path in re.findall(r'\]\((?:\./)?(docs/[^)#\s]*|xcx\.ini\.example)', text):
        if path not in README_ON_MASTER:
            yield (f'README.md: {path} shows the next version: link to blob/stable, or add a page for contributors to '
                   'README_ON_MASTER in this test (docs/releasing.md, "Released docs")')


class DocsLinks(unittest.TestCase):
    def test_full_links(self):
        files = tracked()
        names = set(files)

        def read(path):
            if path in names:
                return (ROOT / path).read_text(encoding='utf-8', errors='replace')
            return '' if not path or any(n.startswith(path + '/') for n in files) else None     # a folder

        found, seen = list(readme_problems(read('README.md'))), 0
        for name in files:
            if name.endswith('.md') and name.startswith(PAGES):
                page = read(name)
                seen += len(FULL.findall(page))
                found += problems(name, page, read)
        self.assertGreater(seen, 0, 'the search finds too few links: is its pattern still right?')
        self.assertEqual(found, [], '\n' + '\n'.join(found))

    def test_the_check_finds_a_wrong_link(self):
        pages = {'docs/a.md': '# A page\n## Two `words`, _here_\n## Same\n## Same\n### [Linked](b.md) title\n```sh\n# no heading\n```\n'
                              '## snake_case\n<a id="own"></a>\n'}
        web = 'https://github.com/jmars125/xcx-recomp/'

        def wrong(link):
            return list(problems('README.md', f'See [it]({web}{link}).', pages.get))

        for link in ('blob/stable/docs/a.md', 'blob/stable/docs/a.md#two-words-here', 'blob/stable/docs/a.md#same', 'blob/stable/docs/a.md#same-1',
                     'blob/stable/docs/a.md#linked-title', 'blob/stable/docs/a.md#snake_case', 'blob/stable/docs/a.md#own', 'releases/latest', 'blob/stable/docs/a.md.', 'blob/stable/docs/a.md**', 'blob/stable/docs/a.md#own|',
                     'blob/stable-x/docs/b.md',
                     'blob/v0.3.0/docs/old.md'):
            with self.subTest(link):
                self.assertEqual(wrong(link), [])
        for link, why in (('blob/master/docs/a.md', 'next version'), ('tree/main/docs/a.md', 'next version'), ('tree/master', 'next version'), ('tree/master.', 'next version'),
                          ('blob/HEAD/docs/a.md', 'next version'), ('blob/refs/heads/master/docs/a.md', 'next version'),
                          ('blob/stable/docs/a.md?plain=1#nope', 'no heading'), ('blob/stable/docs/b.md', 'no file'),
                          ('blob/stable/docs/a.md#same-2', 'no heading'), ('blob/stable/docs/a.md#no-heading', 'no heading')):
            with self.subTest(link):
                self.assertEqual(len(wrong(link)), 1)
                self.assertIn(why, wrong(link)[0])

    def test_readme_links_of_its_own(self):
        self.assertEqual(list(readme_problems('[a](docs/building.md#checks) [b](LICENSE) [c](https://example.invalid/docs/x.md)')), [])
        self.assertEqual(len(list(readme_problems('[a](docs/new.md) [b](docs/other.md#x) [c](./docs/third.md) [d](xcx.ini.example)'))), 4)


if __name__ == '__main__':
    unittest.main()
