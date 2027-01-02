"""Mods that decide (runtime/mod_choice.c): the example that heals first, the order of mods, and modules that break or ask for what they may not
(tests/mod_choice/check.c). No game files.

    python tests/mod_choice_test.py    (needs what tests/mod_wasm_test.py needs)
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / 'tests'), str(ROOT / 'tools'), str(ROOT / 'tools' / 'wasm_mod')]
import build_mod   # noqa: E402
import build_wasm2c   # noqa: E402
from mod_wasm_test import CC, WIN, to_wasm   # noqa: E402
from wasm_mod_build_test import own_key   # noqa: E402


@unittest.skipUnless(CC or os.environ.get('XCX_REQUIRE_CLANG'), 'no clang')
class ModChoice(unittest.TestCase):
    def test_check(self):
        temp = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        self.addCleanup(temp.cleanup)
        root, R = Path(temp.name), ROOT / 'runtime'
        own_key(type(self))
        env = dict(os.environ, PATH=str(Path(CC).parent) + os.pathsep + os.environ['PATH'])
        wasm2c = os.environ.get('XCX_WASM2C') or build_wasm2c.build(Path(CC).with_name('clang++' + build_wasm2c.EXE), root / ('wasm2c' + build_wasm2c.EXE))
        sources = {name: (ROOT / 'examples' / 'mods' / name / 'main.c', ()) for name in ('heal-first', 'focus-fire', 'auto-battle')}
        sources |= {f'odd{k}': (ROOT / 'tests' / 'mod_choice' / 'odd.c', (f'-DODD={k}',)) for k in range(12)}

        def mod(name, wasm=None, **more):
            d = root / 'mods' / name
            d.mkdir(parents=True)
            if wasm:
                shutil.copy(wasm, d / 'decide.wasm')
            (d / 'mod.json').write_text(json.dumps({'id': name, 'decide': 'decide.wasm', 'requires': ['mod-choices'], **more}))

        def built(name):
            source, defines = sources[name]
            wasm = root / f'{name}.wasm'
            to_wasm(source, wasm, env, *defines, **({'memory': {'odd9': 393216, 'odd10': 262144}[name]} if name in ('odd9', 'odd10') else {}))
            build_mod.build(wasm, root / 'mods-built', CC, wasm2c, os.environ.get('XCX_SYSROOT'))
            mod(name, wasm)
        exe = root / 'check.exe'
        with ThreadPoolExecutor(4) as pool:
            host = pool.submit(subprocess.run, [CC, '-O2', '-std=gnu11', '-Wall', '-Wextra', '-Wno-sign-compare', '-Wno-missing-field-initializers', '-I', R, '-I', ROOT / 'tools' / 'wasm_mod',
                                                ROOT / 'tests' / 'mod_choice' / 'check.c', *(R / f'{n}.c' for n in ('mod_store', 'wasm_lib', 'wasm_key', 'wasm_kit', 'sha256', 'platform/common',
                                                                                                                    'platform/win32' if WIN else 'platform/linux')), '-o', exe,
                                                *(['-static', '-lbcrypt', '-lwinmm'] if WIN else ['-lm', '-lpthread', '-ldl'])], check=True, env=env)
            list(pool.map(built, sources))
            host.result()
        mod('twin', root / 'odd0.wasm')
        mod('no-requires', root / 'odd0.wasm', requires=['wasm-mods'])
        mod('no-file')
        mod('bad-name', decide='../odd0/decide.wasm')
        script = root / 'script.c'
        script.write_text('#include "mod_api.h"\nvoid MOD_EXPORT(init)(void) {}\n')
        to_wasm(script, root / 'script.wasm', env)
        build_mod.build(root / 'script.wasm', root / 'mods-built', CC, wasm2c, os.environ.get('XCX_SYSROOT'))
        mod('no-question', root / 'script.wasm')
        r = subprocess.run([exe, root.as_posix()], capture_output=True, text=True, timeout=600)
        print('\n' + r.stdout)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
