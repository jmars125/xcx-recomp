"""tools/build_game.py: no build rule puts a list of files on its command line.

Windows caps a command line at 32,767 characters. With --out outside the checkout every object is listed by its full
path, so a few hundred of them can pass that, and Ninja then fails with "CreateProcess: The parameter is incorrect". A
rule that takes many files reads them from a response file. The test writes the build.ninja of each kind
of build and looks at every rule used with more than one file. No compiler, Ninja or game files needed.
"""
import re
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import build_game  # noqa: E402


def rules(text):
    """{rule: {variable: value}} of a build.ninja."""
    out, rule = {}, None
    for line in text.splitlines():
        if line.startswith('rule '):
            rule = out.setdefault(line[5:], {})
        elif rule is not None and line.startswith('  '):
            key, _, value = line.strip().partition(' = ')
            rule[key] = value
        else:
            rule = None
    return out


def most_inputs(text):
    """{rule: the most files one of its build lines takes} (what follows | is a dependency, not in $in)."""
    out = {}
    for line in text.splitlines():
        m = re.match(r'build .*?[^$]: (\S+) (.*)', line)
        if m:
            files = re.split(r'(?<!\$) ', m[2].split(' | ')[0].strip())
            out[m[1]] = max(out.get(m[1], 0), len(files))
    return out


class ManyFilesGoThroughAResponseFile(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='xcx rules ')
        self.addCleanup(tmp.cleanup)
        self.out = Path(tmp.name)
        deps, build_game.DEPS = build_game.DEPS, self.out / 'deps'   # else the Vulkan Memory Allocator is looked up
        self.addCleanup(setattr, build_game, 'DEPS', deps)

    def check(self, rule, **kind):
        text, objs, _ = build_game.ninja_file(self.out / 'gen', self.out, {}, 1, **kind)
        known, used = rules(text), most_inputs(text)
        self.assertEqual(used[rule], sum(len(o) for o in objs.values()))
        for name, files in used.items():
            if files > 1 and name != 'phony':
                with self.subTest(rule=name, files=files):
                    self.assertNotRegex(known[name]['command'], r'\$(in\b|\{in\})')
                    self.assertIn('@$out.rsp', known[name]['command'])
                    self.assertEqual(known[name]['rspfile'], '$out.rsp')
                    self.assertEqual(known[name]['rspfile_content'], '$in_newline')

    def test_whole_build(self):
        self.check('link')

    def test_runtime_library(self):
        self.check('ar', make_lib=True)

    def test_build_on_a_runtime_library(self):
        self.check('link_lib', runtime_lib=self.out / build_game.LIB_NAME)


if __name__ == '__main__':
    unittest.main()
