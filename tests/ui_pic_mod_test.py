"""A mod's own artwork, mods/<mod>/art/<name>.png (ui_pic_mod in runtime/ui/ui_pieces.cpp), through tests/ui_pic_mod_check.cpp:
one picture, one in three parts, and missing, torn, oversized and other files, which draw nothing. No game files, no GPU.

    python tests/ui_pic_mod_test.py    (needs clang++ beside clang: XCX_CLANG=<path to clang>, and the Vulkan headers)
"""
import os
import shutil
import struct
import subprocess
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


def vulkan(cc):
    """The folder with vulkan/vulkan.h: an SDK's, the compiler's own or the system's."""
    sdk = os.environ.get('VULKAN_SDK')
    for d in ([Path(sdk) / 'Include', Path(sdk) / 'include'] if sdk else []) + [Path(cc).parent.parent / 'include', Path('/usr/include')]:
        if (d / 'vulkan' / 'vulkan.h').is_file():
            return d
    return None


def png(w, h, depth=8, claim=None, header=True):
    def chunk(kind, body):
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body))
    rows = b''.join(b'\0' + bytes(range(1, 5)) * w * (depth // 8) for _ in range(h))
    size = claim or (w, h)
    return b'\x89PNG\r\n\x1a\n' + (chunk(b'IHDR', struct.pack('>IIBBBBB', *size, depth, 6, 0, 0, 0)) if header else chunk(b'tEXt', b'x' * 13)) + \
        chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b'')


class UiPicMod(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        inc = vulkan(cc)
        if not inc:
            self.skipTest('no Vulkan headers (VULKAN_SDK)')
        cxx = Path(cc).with_name(Path(cc).name.replace('clang', 'clang++', 1))
        with tempfile.TemporaryDirectory() as t:
            art = Path(t) / 'mods' / 'example' / 'art'
            art.mkdir(parents=True)
            files = {'one': png(3, 2), 'bar_l': png(1, 2), 'bar_r': png(2, 2), 'bar_m': png(4, 2), 'half_l': png(1, 2), 'half_r': png(1, 2), 'end_l': png(1, 2),
                     'big': png(4097, 1), 'deep': png(2, 2, 16), 'torn': png(8, 8)[:60], 'text': b'not a picture', 'empty': b'',
                     'headless': png(0, 0, header=False)}
            for name, data in files.items():
                (art / f'{name}.png').write_bytes(data)
            rt, imgui, own = ROOT / 'runtime', ROOT / 'runtime' / 'third_party' / 'imgui', Path(t) / 'include'
            shutil.copytree(inc / 'vulkan', own / 'vulkan')   # alone: the system's folder may hold another toolchain's headers
            if (inc / 'vk_video').is_dir():
                shutil.copytree(inc / 'vk_video', own / 'vk_video')
            (own / 'ui').mkdir()   # the pieces built into the exe: one of our own, whatever the exe's list holds
            (own / 'ui' / 'ui_pieces_builtin.inc').write_text(
                'static const unsigned char kPiece[] = {%s};\n' % ','.join(map(str, png(1, 1))) +
                'static const struct { const char *file; const unsigned char *data; unsigned size; } kBuiltinPieces[] = '
                '{{"shipped.png", kPiece, (unsigned)sizeof kPiece}};\n')
            env = dict(os.environ, PATH=str(Path(cc).parent) + os.pathsep + os.environ.get('PATH', ''))
            exe, zipped = Path(t) / 'check.exe', Path(t) / 'mod_zip.o'
            flags = [f'-I{own}', f'-I{rt}', f'-I{rt / "platform"}', f'-I{imgui}']
            subprocess.run([cc, '-O1', '-std=gnu17', *flags, '-c', str(rt / 'mod_zip.c'), '-o', str(zipped)], check=True, env=env)
            subprocess.run([str(cxx), '-O1', '-std=c++20', *flags, str(ROOT / 'tests' / 'ui_pic_mod_check.cpp'), str(zipped),
                            '-o', str(exe)], check=True, env=env)
            r = subprocess.run([str(exe), (Path(t) / 'mods').as_posix()], capture_output=True, text=True, env=env, timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
