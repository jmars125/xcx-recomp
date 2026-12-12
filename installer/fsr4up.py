"""Build fsr4up-vk's amd_fidelityfx_upscaler_vk.so on the player's machine, for upscaler = fsr4 on Linux.

AMD ships FSR 4 for Vulkan only as a Windows DLL. fsr4up-vk (MIT, https://github.com/auz466/fsr4up-vk) implements the
same FidelityFX API natively on Linux; it embeds the SPIR-V shaders and network initializers it reads, as data, out
of AMD's signed amd_fidelityfx_upscaler_vk.dll (FidelityFX SDK 2.4.0, MIT). The release carries neither: the setup
downloads the DLL and fsr4up-vk's source archive, both pinned, and build() makes the library with the setup's own
tools, the way fsr4up-vk's CMakeLists.txt builds it (the release has no CMake):

1. the source archive is unpacked into an empty folder of its own (regular files and folders only, relative names);
2. its tools/setup.py runs in the setup's Python with -I: it reads the DLL as data, checks every blob it takes against
   the SHA-256 in its data/model.json, and writes the pack the library embeds (assets.bin, by src/assets.S) and its
   index (assets_gen.h). Nothing in the DLL runs, and nothing touches the network;
3. the setup's clang++ compiles src/fsr4up.cpp and src/assets.S against the release's sysroot (glibc 2.31, as the game)
   and its Vulkan headers 1.4.363 (the sysroot's predate VK_EXT_shader_float8), and links with the C++ runtime linked
   in and hidden, so the library needs glibc alone, and with only the five FFX entry points exported;
4. the result is checked (ELF dynamic section: NEEDED and exports) and moved into out_dir under its final name.

The flags are the ones round 1 used for a release-side build (FSR 4 PR notes, tools/make_release_linux.py
build_fsr4up of that branch), which passed tests/fsr4_lib_check.c on an RX 9070 with both networks.
"""
import hashlib
import os
import re
import shutil
import struct
import subprocess
import tarfile
import time
from pathlib import Path, PurePosixPath

FSR4UP_COMMIT = 'bef010431d775de1d07e1145d387798ecf84c47b'
FSR4UP_URL = f'https://github.com/auz466/fsr4up-vk/archive/{FSR4UP_COMMIT}.tar.gz'
FSR4UP_SHA256 = '90680d69bcc1da10c876732f5af6c573e7df280cc52a43030de07c2293e4c480'
FSR4UP_SIZE = 118568
FSR4UP_SO = 'amd_fidelityfx_upscaler_vk.so'
# fsr4up-vk's own licence and its notices for the AMD code and data it carries, under work/src after build()
LICENSE_FILES = ('LICENSE', 'THIRD_PARTY_NOTICES.md')

# The library's API, and the dynamic libraries it may need: glibc's alone (the C++ runtime is linked in)
FFX_EXPORTS = frozenset({'ffxCreateContext', 'ffxDestroyContext', 'ffxConfigure', 'ffxQuery', 'ffxDispatch'})
NEEDED_OK = frozenset({'libc.so.6', 'libm.so.6', 'libdl.so.2', 'libpthread.so.0', 'ld-linux-x86-64.so.2'})
# The whole build (setup.py, compile, link) took about 10 s on a Ryzen 5 7600X. The limit is for a hung tool, not a
# slow PC.
STEP_TIMEOUT = 30 * 60
TOP = f'fsr4up-vk-{FSR4UP_COMMIT}'   # the archive's one top folder
# clang's words for a header it cannot find: here, a sysroot made for the game alone (tools/make_release_linux.py
# used_sysroot_files keeps the headers a game build reads, and the C++ ones this build needs on top)
MISSING_HEADER = re.compile(r"fatal error: '([^']+)' file not found")


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        while block := f.read(1 << 20):
            h.update(block)
    return h.hexdigest()


def unpack(archive, dest):
    """The archive's files under dest, its top folder (TOP) left out. Only regular files and folders with relative
    names that stay inside dest are taken; anything else (links, devices, absolute names, '..') fails the build."""
    dest.mkdir(parents=True)
    try:
        with tarfile.open(archive, 'r:gz') as tar:
            for m in tar:
                name = PurePosixPath(m.name)
                if name.is_absolute() or '..' in name.parts or name.parts[:1] != (TOP,):
                    raise OSError(f'unexpected member {m.name!r} in the fsr4up-vk archive')
                rel = name.parts[1:]
                if not rel:
                    continue
                target = dest.joinpath(*rel)
                if m.isdir():
                    target.mkdir(parents=True, exist_ok=True)
                elif m.isfile():
                    target.parent.mkdir(parents=True, exist_ok=True)
                    with tar.extractfile(m) as src, open(target, 'wb') as out:
                        shutil.copyfileobj(src, out)
                else:
                    raise OSError(f'unexpected member {m.name!r} (type {m.type!r}) in the fsr4up-vk archive')
    except (tarfile.TarError, EOFError) as e:
        raise OSError(f'the fsr4up-vk archive is damaged: {e}') from None


def run(cmd, log, cwd):
    """Run a tool; its output goes to the log. A failure raises OSError with the end of its output."""
    cmd = [str(c) for c in cmd]
    log('fsr4up: ' + ' '.join(cmd))
    try:
        r = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                           errors='replace', timeout=STEP_TIMEOUT)
    except subprocess.TimeoutExpired:
        raise OSError(f'{Path(cmd[0]).name} took longer than {STEP_TIMEOUT // 60} minutes') from None
    for line in r.stdout.splitlines():
        log('  ' + line)
    if r.returncode:
        missing = MISSING_HEADER.search(r.stdout)
        if missing:
            raise OSError(f"the setup's sysroot lacks {missing.group(1)} ({Path(cmd[0]).name} cannot build "
                          f'{FSR4UP_SO} without it)')
        tail = ' | '.join(r.stdout.strip().splitlines()[-3:])
        raise OSError(f'{Path(cmd[0]).name} failed (exit code {r.returncode}): {tail[-400:]}')


def elf_dynamic(path):
    """(NEEDED libraries, exported function and object names) of a little-endian ELF64 shared library, from its
    section headers (.dynamic and .dynsym with their string tables). No readelf: the setup ships none."""
    data = Path(path).read_bytes()
    if data[:4] != b'\x7fELF' or data[4] != 2 or data[5] != 1:
        raise OSError(f'{path} is not a 64-bit little-endian ELF file')
    shoff, = struct.unpack_from('<Q', data, 0x28)
    shentsize, shnum = struct.unpack_from('<HH', data, 0x3a)
    sections = [struct.unpack_from('<IIQQQQIIQQ', data, shoff + i * shentsize) for i in range(shnum)]

    def strings(index):
        off = sections[index][4]
        return lambda o: data[off + o:data.index(b'\0', off + o)].decode('utf-8', 'replace')

    needed, exported = set(), set()
    for _, kind, _, _, off, size, link, _, _, entsize in sections:
        if kind == 6:   # SHT_DYNAMIC
            name = strings(link)
            for i in range(0, size, 16):
                tag, val = struct.unpack_from('<qQ', data, off + i)
                if tag == 1:   # DT_NEEDED
                    needed.add(name(val))
        elif kind == 11:   # SHT_DYNSYM
            name = strings(link)
            for i in range(entsize, size, entsize):   # entry 0 is the null symbol
                st_name, st_info, _, st_shndx = struct.unpack_from('<IBBH', data, off + i)
                bind, typ = st_info >> 4, st_info & 0xf
                if st_shndx != 0 and bind in (1, 2) and typ in (1, 2):   # defined GLOBAL/WEAK OBJECT/FUNC
                    exported.add(name(st_name))
    return needed, exported


def build(dll, src_archive, work, out_dir, *, cxx, sysroot, vk_include, python, log):
    """out_dir/FSR4UP_SO built from AMD's upscaler DLL and fsr4up-vk's source archive (FSR4UP_URL), with the setup's
    clang++ (cxx; clang's own lld and llvm-strip beside it), sysroot, Vulkan headers (vk_include, the folder holding
    vulkan/) and Python. work is emptied and used for the sources and objects; nothing else is written outside it but
    the library in out_dir. Raises OSError with a short reason on any failure. Returns the library's path."""
    dll, src_archive, work, out_dir = Path(dll), Path(src_archive), Path(work), Path(out_dir)
    cxx, sysroot, vk_include, python = Path(cxx), Path(sysroot), Path(vk_include), Path(python)
    t0 = time.monotonic()
    for p, what in ((dll, 'the AMD upscaler DLL'), (src_archive, 'the fsr4up-vk archive'), (cxx, 'clang++'),
                    (sysroot, 'the sysroot'), (vk_include / 'vulkan' / 'vulkan.h', 'the Vulkan headers'),
                    (python, 'Python')):
        if not p.exists():
            raise OSError(f'{what} is missing ({p})')
    if sha256(src_archive) != FSR4UP_SHA256:
        raise OSError(f'{src_archive} is not fsr4up-vk at {FSR4UP_COMMIT[:12]} (SHA-256 differs)')

    shutil.rmtree(work, ignore_errors=True)
    if work.exists():
        raise OSError(f'cannot empty {work}')
    src, gen, obj = work / 'src', work / 'gen', work / 'obj'
    unpack(src_archive, src)
    gen.mkdir()
    obj.mkdir()

    # -I: no environment, no user site, the script's folder alone on sys.path (its own modules); -B: no __pycache__
    run([python, '-I', '-B', src / 'tools' / 'setup.py', '--dll', dll.resolve(), '--out', gen], log, cwd=work)
    for name in ('assets.bin', 'assets_gen.h'):
        if not (gen / name).is_file():
            raise OSError(f"fsr4up-vk's setup.py wrote no {name}")

    target = ['--target=x86_64-linux-gnu', f'--sysroot={sysroot}']
    # The Vulkan headers before the sysroot's. -ffp-contract=off as upstream: the library computes its constants on
    # the CPU as AMD's DLL does, without fused multiply-adds.
    run([cxx, *target, '-std=c++20', '-O2', '-fPIC', '-fvisibility=hidden', '-fvisibility-inlines-hidden',
         '-ffp-contract=off', '-Wno-deprecated-declarations', '-Wno-unknown-pragmas', '-I', vk_include,
         '-I', src / 'third_party' / 'amd-fidelityfx-api', '-I', gen, '-c', src / 'src' / 'fsr4up.cpp',
         '-o', obj / 'fsr4up.o'], log, cwd=work)
    run([cxx, *target, '-fPIC', f'-Wa,-I{gen}', '-c', src / 'src' / 'assets.S', '-o', obj / 'assets.o'], log, cwd=work)
    # The five FFX entry points and nothing else: libstdc++'s headers give some template instances default visibility
    (obj / 'exports.map').write_text('{ global: %s; local: *; };\n' % '; '.join(sorted(FFX_EXPORTS)))
    so = obj / FSR4UP_SO
    run([cxx, *target, '-fuse-ld=lld', '-shared', '-static-libstdc++', '-static-libgcc', '-Wl,--exclude-libs,ALL',
         f'-Wl,--version-script={obj / "exports.map"}', '-Wl,--no-undefined', '-Wl,-z,defs',
         obj / 'fsr4up.o', obj / 'assets.o', '-ldl', '-lm', '-o', so], log, cwd=work)
    strip = cxx.parent / 'llvm-strip'
    if strip.is_file():
        run([strip, '--strip-unneeded', so], log, cwd=work)

    needed, exported = elf_dynamic(so)
    if needed - NEEDED_OK or exported != FFX_EXPORTS:
        raise OSError(f'{FSR4UP_SO} needs {", ".join(sorted(needed))} and exports {", ".join(sorted(exported))}; '
                      f'wanted glibc alone and the five FFX functions')
    out_dir.mkdir(parents=True, exist_ok=True)
    final = out_dir / FSR4UP_SO
    tmp = out_dir / (FSR4UP_SO + '.tmp')
    try:
        shutil.copyfile(so, tmp)
        os.replace(tmp, final)
    except BaseException:
        tmp.unlink(missing_ok=True)
        raise
    log(f'fsr4up: {final} ({final.stat().st_size / (1 << 20):.1f} MiB, needs {", ".join(sorted(needed))}) '
        f'in {time.monotonic() - t0:.0f} s')
    return final
