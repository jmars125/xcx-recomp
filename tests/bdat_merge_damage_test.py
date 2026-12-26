"""runtime/bdat_merge.c on damaged files, with the address checker: a mod's whole table file that lacks rows, a column
and a table, with bytes of it changed at random, merged with another mod's and alone. Each is merged or left out. All
tables here are made up.

    python tests/bdat_merge_damage_test.py        (needs clang, XCX_CLANG=<path to clang>, and its address checker)
"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tests'))
import bdat_merge_test as bm  # noqa: E402

ROUNDS = int(os.environ.get('XCX_DAMAGE_ROUNDS', '4000'))


def msvc_checker(work):
    """(compiler flags, linker command without its files) that turn on Visual Studio's address checker: on Windows the
    clang of the build has none of its own. None when Visual Studio isn't installed."""
    vs = sorted(Path(os.environ['ProgramFiles']).glob('Microsoft Visual Studio/*/*/VC/Tools/MSVC/*/lib/x64/clang_rt.asan-x86_64.lib'))
    kits = sorted(Path(os.environ.get('ProgramFiles(x86)', 'C:/')).glob('Windows Kits/10/Include/*/ucrt'))
    if not vs or not kits:
        return None
    tools, kit = vs[0].parents[2], kits[-1].parent
    # what our sources expect of mingw's headers and clang's own library
    (work / 'names.h').write_text('#pragma once\ntypedef long long ssize_t;\ntypedef int pid_t;\ntypedef unsigned short mode_t;\n')
    (work / 'strings.h').write_text('#pragma once\n#include <string.h>\n#define strcasecmp _stricmp\n#define strncasecmp _strnicmp\n')
    (work / 'names.c').write_text("""unsigned __int128 __udivti3(unsigned __int128 a, unsigned __int128 b) {
    unsigned __int128 q = 0, r = 0;
    for (int i = 127; i >= 0; i--) {
        r = r << 1 | (a >> i & 1);
        if (r >= b) r -= b, q |= (unsigned __int128)1 << i;
    }
    return q;
}
""")
    linker = work / 'lld-link.exe'   # the same program as ld.lld: its name says which linker it is
    shutil.copy2(Path(bm.clang()).parent / 'ld.lld.exe', linker)
    libs = [tools / 'lib' / 'x64', *(kit.parents[1] / 'Lib' / kit.name / d / 'x64' for d in ('ucrt', 'um'))]
    # clang's own intrinsics which Visual Studio's headers only declare
    inline = Path(subprocess.run([bm.clang(), '-print-resource-dir'], capture_output=True, text=True, check=True).stdout.strip()) / 'include'
    flags = ['--target=x86_64-pc-windows-msvc', '-g', '-w', '-fsanitize=address', '-D_CRT_SECURE_NO_WARNINGS', '-include', str(work / 'names.h'),
             *(f'-isystem{i}' for i in (inline, tools / 'include', kit / 'ucrt', kit / 'um', kit / 'shared', work))]
    return flags, [str(linker), '/nologo', '/debug', '/defaultlib:libcmt', *(f'/libpath:{lib}' for lib in libs),
                   '/wholearchive:clang_rt.asan-x86_64.lib',
                   *(f'{n}.lib' for n in 'pdh bcrypt psapi shell32 winmm ntdll ws2_32 user32 advapi32 ole32'.split())]


@unittest.skipUnless(bm.clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class Damage(unittest.TestCase):
    def test_damaged_whole_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            flags, link, src = ['-g', '-fsanitize=address'], [bm.clang(), '-fsanitize=address'], []
            if os.name == 'nt':
                found = msvc_checker(tmp)
                if not found:
                    self.skipTest('no address checker here')
                flags, link = found
                src = [tmp / 'names.c']
            objects = []
            for s in [ROOT / 'tests/bdat_merge_check.c', ROOT / 'runtime/bdat_merge.c', ROOT / 'runtime/gimk_merge.c', *src]:
                objects.append(str(tmp / (s.stem + '.o')))
                subprocess.run([bm.clang(), '-std=gnu11', '-O1', *flags, f'-I{ROOT / "runtime"}', '-c', str(s), '-o', objects[-1]],
                               check=True)
            exe = tmp / 'damage.exe'
            r = subprocess.run([*link, *([f'/out:{exe}'] if os.name == 'nt' else ['-o', str(exe)]), *objects], capture_output=True, text=True)
            if r.returncode and os.name != 'nt' and 'asan' in r.stderr:
                self.skipTest('a clang without its address checker')
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            g = bm.game()
            a, b = bm.mod_of(g), bm.mod_of(g)
            bm.edit(a[0], 5, 1, 9)
            a[1].rows.append((0x9009, 1, 1, 1.0, b'own', 1))
            del b[0].rows[2]
            b[0].rows.append((0x9009, 1, 1, 1.0, b'b', 1))
            b[1].cols, b[1].rows = b[1].cols[:2] + b[1].cols[3:], [x[:2] + x[3:] for x in b[1].rows[1:]]
            b[3].rows[0], b[3].rows[2] = b[3].rows[2], b[3].rows[0]
            del b[3].rows[1]
            # a column name twice, as a number and as text, and rows of the game's lacking around one of the mod's own
            two = g[2].cols[:1] + [(0x88888888, 3)]
            g[2].cols, g[2].rows = two, [(0x5000 + r, 0x7FFFFF00 + r) for r in range(5)]
            a[2] = bm.mod_of(g)[2]
            b[2].cols = two + [(0x88888888, 7)]
            b[2].rows = [(0x5000, 1, b'x'), (0x9009, 2, b'own'), (0x5002, 3, b'y')]
            files = []
            for name, t in (('game', g), ('b', b[:5]), ('a', a)):
                files.append(tmp / (name + '.bdat'))
                files[-1].write_bytes(bm.write_file(t))
            r = subprocess.run([str(exe), 'damage', str(files[0]), str(ROUNDS), str(files[1]), str(files[2])],
                               capture_output=True, text=True, errors='replace')
            self.assertEqual(r.returncode, 0, (r.stdout + r.stderr)[-6000:])
            got = dict(x.split('=') for x in r.stdout.split()[1:])
            self.assertGreater(int(got['lacking']), ROUNDS // 20, got)   # enough of them got past the reader
            if os.environ.get('XCX_DAMAGE_ROUNDS'):
                print(r.stdout)


if __name__ == '__main__':
    unittest.main()
