"""installer/fsr4up.py: unpacking fsr4up-vk's archive safely, failures as OSError, and (when the release toolchain and
the pinned inputs are on this machine) the real build; XCX_SETUP_RELEASE=<unpacked Linux setup release> also builds
with that release's own tools and trimmed sysroot. No network.

Run: python tests/installer_fsr4up_test.py
"""
import hashlib
import io
import os
import sys
import tarfile
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from installer import fsr4up  # noqa: E402

# tools/make_release_linux.py's work and download folders: the LLVM release, the sniper sysroot, the Vulkan headers
RELEASE_WORK = ROOT / 'toolchain' / 'release-work'
RELEASE_DL = ROOT / 'toolchain' / 'release-dl'
AMD_DLL = RELEASE_DL / 'amd_fidelityfx_upscaler_vk.dll'
ARCHIVE = RELEASE_DL / f'{fsr4up.FSR4UP_COMMIT}.tar.gz'
CXX = RELEASE_WORK / 'llvm-linux' / 'bin' / 'clang++'
SYSROOT = RELEASE_WORK / 'sniper'
VK_INCLUDE = RELEASE_WORK / 'vulkan-headers' / 'include'

# A stand-in for fsr4up-vk's tools/setup.py: writes the two files the build reads
FAKE_SETUP = b"""import sys
out = sys.argv[sys.argv.index('--out') + 1]
open(out + '/assets.bin', 'wb').write(b'x')
open(out + '/assets_gen.h', 'w').write('')
"""


def make_archive(path, members):
    """A .tar.gz of (name, bytes, or None for a folder, or ('link', tarfile type) for a link member)."""
    with tarfile.open(path, 'w:gz') as tar:
        for name, data in members:
            info = tarfile.TarInfo(name)
            if data is None:
                info.type = tarfile.DIRTYPE
                tar.addfile(info)
            elif isinstance(data, bytes):
                info.size = len(data)
                tar.addfile(info, io.BytesIO(data))
            else:
                info.type, info.linkname = data[1], 'elsewhere'
                tar.addfile(info)
    return path


class UnpackTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = Path(self._tmp.name)

    def tearDown(self):
        self._tmp.cleanup()

    def test_top_folder_is_left_out(self):
        top = fsr4up.TOP
        a = make_archive(self.tmp / 'a.tar.gz', [(top, None), (f'{top}/src', None), (f'{top}/src/x.cpp', b'int x;'),
                                                 (f'{top}/LICENSE', b'MIT')])
        fsr4up.unpack(a, self.tmp / 'out')
        self.assertEqual((self.tmp / 'out' / 'src' / 'x.cpp').read_bytes(), b'int x;')
        self.assertEqual((self.tmp / 'out' / 'LICENSE').read_bytes(), b'MIT')

    def test_unsafe_members_fail(self):
        top = fsr4up.TOP
        cases = {'dotdot': [(f'{top}/../evil', b'x')], 'absolute': [('/tmp/evil', b'x')],
                 'other top': [('other/x', b'x')], 'symlink': [(f'{top}/link', ('link', tarfile.SYMTYPE))],
                 'hard link': [(f'{top}/link', ('link', tarfile.LNKTYPE))]}
        for i, (case, members) in enumerate(cases.items()):
            with self.subTest(case):
                a = make_archive(self.tmp / f'{i}.tar.gz', members)
                with self.assertRaises(OSError):
                    fsr4up.unpack(a, self.tmp / f'out{i}')
                self.assertFalse((self.tmp / 'evil').exists())

    def test_damaged_archive_is_an_oserror(self):
        bad = self.tmp / 'bad.tar.gz'
        bad.write_bytes(b'\x1f\x8b not really gzip')
        with self.assertRaises(OSError):
            fsr4up.unpack(bad, self.tmp / 'out')


class BuildFailureTest(unittest.TestCase):
    """build() with a stand-in archive and tools: each failure is an OSError and nothing lands in out_dir."""

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = Path(self._tmp.name)
        top = fsr4up.TOP
        self.archive = make_archive(self.tmp / 'src.tar.gz', [
            (f'{top}/tools/setup.py', FAKE_SETUP), (f'{top}/src/fsr4up.cpp', b''), (f'{top}/src/assets.S', b'')])
        self.dll = self.tmp / 'amd.dll'
        self.dll.write_bytes(b'MZ')
        self.vk = self.tmp / 'vk'
        (self.vk / 'vulkan').mkdir(parents=True)
        (self.vk / 'vulkan' / 'vulkan.h').write_text('')
        self.lines = []
        self.pin = mock.patch.object(fsr4up, 'FSR4UP_SHA256', hashlib.sha256(self.archive.read_bytes()).hexdigest())
        self.pin.start()

    def tearDown(self):
        self.pin.stop()
        self._tmp.cleanup()

    def build(self, cxx, archive=None):
        return fsr4up.build(self.dll, archive or self.archive, self.tmp / 'work', self.tmp / 'out', cxx=cxx,
                            sysroot=self.tmp, vk_include=self.vk, python=Path(sys.executable), log=self.lines.append)

    def fake_cxx(self, script):
        p = self.tmp / 'clang++'
        p.write_text('#!/bin/sh\n' + script)
        p.chmod(0o755)
        return p

    @unittest.skipIf(sys.platform == 'win32', 'a shell script stands in for clang++')
    def test_compiler_failure(self):
        with self.assertRaises(OSError) as e:
            self.build(self.fake_cxx('echo "fsr4up.cpp:1: error: no <cstdarg>"; exit 1\n'))
        self.assertIn('clang++ failed (exit code 1)', str(e.exception))
        self.assertIn('cstdarg', str(e.exception))
        self.assertTrue(any('error: no <cstdarg>' in line for line in self.lines))   # the tool's output is logged
        self.assertFalse((self.tmp / 'out').exists())

    @unittest.skipIf(sys.platform == 'win32', 'a shell script stands in for clang++')
    def test_missing_header_is_named(self):   # clang's own words for a header the sysroot does not have
        with self.assertRaises(OSError) as e:
            self.build(self.fake_cxx("echo \"fsr4up.cpp:38:10: fatal error: 'cstdarg' file not found\"; exit 1\n"))
        self.assertTrue(str(e.exception).startswith("the setup's sysroot lacks cstdarg"), str(e.exception))

    @unittest.skipIf(sys.platform == 'win32', 'a shell script stands in for clang++')
    def test_wrong_library_is_refused(self):
        # a "compiler" whose output is not the library: the ELF check refuses it
        cxx = self.fake_cxx('for a; do prev="$o"; o="$a"; [ "$prev" = -o ] && out="$a"; done\n'
                            'printf "not an elf" > "$out"\n')
        with self.assertRaises(OSError) as e:
            self.build(cxx)
        self.assertIn('not a 64-bit little-endian ELF', str(e.exception))
        self.assertFalse((self.tmp / 'out' / fsr4up.FSR4UP_SO).exists())

    def test_other_archive_is_refused(self):
        other = make_archive(self.tmp / 'other.tar.gz', [(f'{fsr4up.TOP}/x', b'y')])
        with self.assertRaises(OSError) as e:
            self.build(self.tmp / 'missing-clang++', archive=other)
        self.assertIn('clang++ is missing', str(e.exception))
        with self.assertRaises(OSError) as e:
            self.build(self.fake_cxx('exit 0\n'), archive=other)
        self.assertIn('SHA-256 differs', str(e.exception))


@unittest.skipUnless(all(p.exists() for p in (AMD_DLL, ARCHIVE, CXX, SYSROOT, VK_INCLUDE)),
                     'the release toolchain (tools/make_release_linux.py --fsr4-lib) or the pinned inputs are absent')
class RealBuildTest(unittest.TestCase):
    def test_build_exports_the_ffx_api_and_needs_glibc_alone(self):
        self.check_build(CXX, SYSROOT, VK_INCLUDE, Path(sys.executable))

    @unittest.skipUnless(os.environ.get('XCX_SETUP_RELEASE'),
                         'XCX_SETUP_RELEASE names no unpacked Linux setup release folder')
    def test_build_with_a_release_folders_tools(self):
        # The release's own clang++, Python, Vulkan headers and sysroot: the sysroot is trimmed to what a build reads
        # (tools/make_release_linux.py used_sysroot_files), so this is the test that finds a header it left out
        from installer.layout import release_layout
        lay = release_layout(Path(os.environ['XCX_SETUP_RELEASE']).resolve())
        self.check_build(lay.llvm / 'bin' / 'clang++', lay.sysroot, lay.deps / 'include', lay.python)

    def check_build(self, cxx, sysroot, vk_include, python):
        with tempfile.TemporaryDirectory() as tmp:
            lines = []
            so = fsr4up.build(AMD_DLL, ARCHIVE, Path(tmp) / 'work', Path(tmp) / 'out', cxx=cxx, sysroot=sysroot,
                              vk_include=vk_include, python=python, log=lines.append)
            self.assertEqual(so, Path(tmp) / 'out' / fsr4up.FSR4UP_SO)
            needed, exported = fsr4up.elf_dynamic(so)
            self.assertEqual(exported, fsr4up.FFX_EXPORTS)
            self.assertLessEqual(needed, fsr4up.NEEDED_OK)
            self.assertEqual(sorted(p.name for p in (Path(tmp) / 'out').iterdir()), [fsr4up.FSR4UP_SO])
            for name in fsr4up.LICENSE_FILES:
                self.assertTrue((Path(tmp) / 'work' / 'src' / name).is_file(), name)


if __name__ == '__main__':
    unittest.main()
