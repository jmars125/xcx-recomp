"""runtime/mod_features.h lists each feature a mod can switch that the game's code asks for, and none that nothing asks for.

    python tests/mod_features_test.py -v
"""
import json
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RUNTIME = ROOT / 'runtime'


def listed():
    text = (RUNTIME / 'mod_features.h').read_text(encoding='utf-8')
    return dict(re.findall(r'\{"([a-z][a-z0-9._-]*)", ([01])\}', text))


def without_comments(text):
    return re.sub(r'"(?:\\.|[^"\\\n])*"|//[^\n]*|/\*.*?\*/', lambda m: m[0] if m[0][0] == '"' else ' ', text, flags=re.S)


def features_asked(files):
    """The features the runtime's code asks for, read from the calls. files: {name: text}. An argument it
    can't read is an error, so that a new way to ask doesn't go unseen."""
    files = {name: without_comments(text) for name, text in files.items()}
    words, found = {}, set()
    for text in files.values():
        for word, value in re.findall(r'^[ \t]*#[ \t]*define[ \t]+(\w+)[ \t]+"([^"]*)"', text, re.M):
            words.setdefault(word, set()).add(value)

    def take(name, said):
        said = said.strip()
        word = re.fullmatch(r'"([^"]*)"', said)
        if not word and len(words.get(said, ())) != 1:
            raise AssertionError(f'{name}: which feature is {said}? Name it with a text or a #define of one, the same everywhere')
        found.add(word[1] if word else next(iter(words[said])))

    for name, text in files.items():
        for said in re.findall(r'(?<!int )\bmod_state_(?:feature(?!s)|option)\w*\s*\(([^,)]*)', text):
            if not (name == 'mod_switch.c' and said == 's->feature'):   # the features of the ModSwitch below
                take(name, said)
        for m in re.finditer(r'\bModSwitch\s+\w+\s*(?:\[[^\]]*\])?\s*([=;][^;]*)', text):   # a variable, not a pointer
            said = re.findall(r'\.feature\s*=\s*([^,}]+)', m[1])
            if not said:
                raise AssertionError(f'{name}: a ModSwitch without .feature = ...')
            for one in said:
                take(name, one)
    return found


class ModFeaturesTest(unittest.TestCase):
    def test_the_list_is_what_the_code_asks_for(self):
        code = {p.relative_to(RUNTIME).as_posix(): p.read_text(encoding='utf-8') for p in sorted(RUNTIME.rglob('*')) if p.suffix in ('.c', '.cpp', '.h', '.inc')}
        self.assertEqual(sorted(listed()), sorted(features_asked(code)), 'runtime/mod_features.h and the code differ')

    def test_the_search(self):
        self.assertEqual(features_asked({
            'a.c': '#define A_FEATURE "a"   // one\nint x(void) { return mod_state_feature(A_FEATURE, NULL, 0) /* mod_state_feature(gone) */; }',
            'b.c': 'static ModSwitch mod = {.feature = "b", .env = "X"};\nint y(ModSwitch *s);', 'mod_switch.c': 'mod_state_feature(s->feature, NULL, 0)',
            'c.c': 'mod_state_option("c", key, &v, 1); mod_state_features(all); mod_state_feature_folder("d", at, 9);', 'mod_state.h': 'int mod_state_feature(const char *feature, char *owner, size_t cap);'}), {'a', 'b', 'c', 'd'})
        for text in ('mod_state_feature(which, NULL, 0)', 'static ModSwitch mod = {name};', 'static ModSwitch mod;', 'static ModSwitch m[2] = {{.feature = which}};',
                     '#define F "a"\n#define F "b"\nmod_state_feature (F, NULL, 0)'):
            with self.subTest(text), self.assertRaises(AssertionError):
                features_asked({'a.c': text})

    def test_our_folders_name_known_features(self):
        for path in sorted((ROOT / 'tools/data/builtin-mods').glob('*/mod.json')):
            names = json.loads(path.read_text(encoding='utf-8')).get('features', [])
            self.assertEqual([n for n in names if n not in listed()], [], path.parent.name)


if __name__ == '__main__':
    unittest.main()
