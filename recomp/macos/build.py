#!/usr/bin/env python3
"""Build a local macOS app with the upstream recompiler, using a player-owned disc."""
import argparse
import concurrent.futures
import hashlib
import os
from pathlib import Path
import platform
import plistlib
import shutil
import subprocess
import sys
import tempfile

MAC = Path(__file__).resolve().parent
RECOMP = MAC.parent
ROOT = RECOMP.parent
RT = RECOMP / 'rt'
TOOLS = RECOMP / 'tools'
OUTPUT = ROOT / 'build/macos'
DEPS = OUTPUT / 'deps'
sys.path.insert(0, str(RECOMP))
import games

SOURCES = """audio_out chd dmac gif gs hw interp iop iop_dbc iop_mc iop_rxsnd ipu iso
             kernel main mem pad pad_ps plat_posix post sif support video vif vinterp vu wide""".split()
FRAMEWORKS = 'AppKit Metal QuartzCore GameController UniformTypeIdentifiers AudioToolbox'.split()
FRAMEWORKS += ['Foundation', 'CoreGraphics', 'IOSurface', 'IOKit']
FLAGS = ['-mmacosx-version-min=12.0', '-O2', '-fwrapv', '-fno-strict-aliasing',
         '-fno-math-errno', '-ffp-contract=off', '-Wall', '-Wno-unused-label',
         '-Wno-unused-variable', '-Wno-unused-but-set-variable', '-I', RT]
SSE = 'https://raw.githubusercontent.com/DLTcollab/sse2neon/3cf69760cc6fdc45a5d70f0d42a8f079489f9867/'


def run(*cmd, **kwargs):
    subprocess.run(cmd, check=True, **kwargs)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def dependency(path, url, expected):
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.exists():
        print('Downloading', url, flush=True)
        with tempfile.TemporaryDirectory(dir=path.parent) as tmp:
            part = Path(tmp) / 'download'
            run('/usr/bin/curl', '-fsSL', '--retry', '2', url, '-o', part)
            if sha(part) != expected:
                raise SystemExit('Unexpected download digest for ' + url)
            part.replace(path)
    if sha(path) != expected:
        raise SystemExit('Unexpected dependency digest for ' + str(path))


def simd_headers(arch):
    neon = DEPS / 'sse2neon'
    if 'arm64' in (arch, platform.machine()):
        dependency(neon / 'sse2neon.h', SSE + 'sse2neon.h',
                   '07723c9f9457dd4316f1fde3dd4eb6f31dd67d9955f6c21f4e609ac1698be48a')
        dependency(neon / 'LICENSE', SSE + 'LICENSE',
                   '5c347d431a555ec6e5bc9720ceba2119570357dab5203372d469be9bcce374cc')
    return neon


def prepare_chd(work):
    # Share the upstream release pins without running its PC toolchain setup.
    files = {'libchdr': 'libchdr.tar.gz', 'zstd-license': 'zstd-license.txt',
             'miniz-license': 'miniz-license.txt'}
    pins = (ROOT / 'release/fetch.sh').read_text().splitlines()
    for key, name in files.items():
        rows = [s for s in pins if s.startswith(key + '|')]
        if len(rows) != 1:
            raise SystemExit('Missing or ambiguous release dependency: ' + key)
        _, url, checksum, _ = rows[0].split('|')
        dependency(DEPS / name, url, checksum)
    # Only compile files from the verified archive, even on a warm build.
    run('/usr/bin/tar', '-xzf', DEPS / files['libchdr'], '-C', work)
    lib, = work.glob('libchdr-*')
    return lib


def prepare_moltenvk(work):
    # Use the public-API macOS build and its matching Vulkan headers.
    archive = DEPS / 'MoltenVK-1.4.2-macos.tar'
    dependency(archive, 'https://github.com/KhronosGroup/MoltenVK/releases/download/v1.4.2/MoltenVK-macos.tar',
               'f95765a6229cb7b915990a2890ce12ebe36a730b021545d3d52ae69ce4c4024e')
    run('/usr/bin/tar', '-xf', archive, '-C', work)
    return work / 'MoltenVK' / 'MoltenVK'


def gpu_link(mvk):
    library = mvk / 'static/MoltenVK.xcframework/macos-arm64_x86_64/libMoltenVK.a'
    return [library, '-lc++', *[arg for f in FRAMEWORKS for arg in ('-framework', f)]]


def build(args):
    disc = args.disc.resolve(strict=True)
    game = games.by_key(args.game)
    arch = args.arch
    neon = simd_headers(arch)
    out = OUTPUT / (args.game + '-' + arch)
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out, prefix='prepare-') as tmp:
        work = Path(tmp)
        lib = prepare_chd(work)
        mvk = prepare_moltenvk(work)
        flags = [*FLAGS, '-I', lib, '-I', lib / 'include', '-I', neon]
        elf = work / game['elf']
        gen = work / 'gen'
        env = os.environ.copy()
        env.pop('ROR_DISCREAD', None)
        with disc.open('rb') as stream:
            if stream.read(8) == b'MComprHD':
                tool = work / 'discread'
                run('clang', *flags, TOOLS / 'discread.c', RT / 'chd.c', '-o', tool)
                env['ROR_DISCREAD'] = str(tool)
        run(sys.executable, '-B', TOOLS / 'isoextract.py', disc, game['elf'], elf, env=env)
        if sha(elf) != game['sha256']:
            raise SystemExit('Unsupported revision of ' + game['serial'])
        print('Preparing', game['serial'], 'for', arch, flush=True)
        run(sys.executable, '-B', RECOMP / 'gen.py', elf, gen)
        micro = work / 'vu1_micro.bin'
        run(sys.executable, '-B', TOOLS / 'vu1extract.py', elf, micro)
        # The generator runs on the build Mac even when the target differs.
        run('clang', *flags, '-I', gen, '-DVU_NO_FAST', '-Wno-unused-function',
            TOOLS / 'vubench.c', '-o', work / 'vugen')
        with (gen / 'vu1_fast_gen.inc').open('wb') as stream:
            run(work / 'vugen', 'gen', micro, stdout=stream)

        target = ['-arch', arch, '-mmacosx-version-min=12.0']
        sources = [RT / (s + '.c') for s in SOURCES]
        sources.append(RT / 'hw/gs_hw.c')
        flags += ['-DGS_HW', '-I', mvk / 'include']
        if args.profile:
            flags += ['-DROR_MAC_PROFILE', '-I', MAC]
            sources.append(MAC / 'profile.c')
        sources += [MAC / f for f in ('platform.c', 'context.S', 'window.m', 'paths.m', 'audio.c', 'gamepad.m')]
        sources += sorted(gen.glob('fn_*.c'))

        def compile_one(source):
            obj = work / (source.name + '.o')
            extra = ['-fobjc-arc'] if source.suffix == '.m' else []
            run('clang', '-arch', arch, *flags, *extra, '-I', gen, '-c', source, '-o', obj)
            return obj

        print('Compiling', len(sources), 'translation units', flush=True)
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
            objects = list(pool.map(compile_one, sources))
        app = work / 'Rule of Rose.app'
        contents = app / 'Contents'
        binary = contents / 'MacOS/ror'
        binary.parent.mkdir(parents=True)
        run('clang', *target, *objects, *gpu_link(mvk), *(['-lz'] if args.profile else []), '-o', binary)
        info = dict(CFBundleExecutable='ror', CFBundleName='Rule of Rose', CFBundlePackageType='APPL',
                    CFBundleIdentifier='org.ruleofrose.recomp.' + args.game, CFBundleVersion='1',
                    NSHighResolutionCapable=True, LSMinimumSystemVersion='12.0')
        (contents / 'Info.plist').write_bytes(plistlib.dumps(info))
        notices = contents / 'Resources'
        notices.mkdir()
        shutil.copyfile(ROOT / 'LICENSE', notices / 'LICENSE.txt')
        shutil.copyfile(lib / 'LICENSE.txt', notices / 'libchdr.txt')
        shutil.copyfile(mvk.parent / 'LICENSE', notices / 'MoltenVK.txt')
        lzma, = (lib / 'deps').glob('lzma-*/LICENSE')
        shutil.copyfile(lzma, notices / 'lzma.txt')
        for name in ('zstd-license.txt', 'miniz-license.txt'):
            shutil.copyfile(DEPS / name, notices / name)
        shutil.copyfile(RT / 'ffx_fsr1_license.txt', notices / 'FSR1.txt')
        if arch == 'arm64':
            shutil.copyfile(neon / 'LICENSE', notices / 'sse2neon.txt')
        run('/usr/bin/codesign', '--force', '--sign', '-', '--options', 'runtime', app)
        run('/usr/bin/codesign', '--verify', '--strict', '--deep', app)
        # Preserve any existing build. A signed local app contains disc-derived code.
        digest = sha(binary)
        destination = out / digest[:16] / app.name
        destination.parent.mkdir(exist_ok=True)
        if not destination.exists():
            app.rename(destination)
        if sha(destination / 'Contents/MacOS/ror') != digest:
            raise RuntimeError('Conflicting app at ' + str(destination))
        run('/usr/bin/codesign', '--verify', '--strict', '--deep', destination)
        print('Local app (do not distribute):', destination, flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('disc', type=Path, help='ISO or CHD matching the selected edition')
    parser.add_argument('--game', choices=[g['key'] for g in games.GAMES], default='ntsc')
    parser.add_argument('--arch', choices=('arm64', 'x86_64'), default=platform.machine())
    parser.add_argument('--jobs', type=int, default=min(4, os.cpu_count() or 1))
    parser.add_argument('--profile', action='store_true', help='include optional Metal, audio and field timing probes')
    options = parser.parse_args()
    if options.jobs < 1:
        parser.error('--jobs must be positive')
    build(options)
