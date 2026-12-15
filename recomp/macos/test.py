#!/usr/bin/env python3
"""Exercise the native macOS host and card service without a game image."""
import argparse
import os
from pathlib import Path
import platform
import tempfile

from build import FLAGS, MAC, RT, TOOLS, gpu_link, prepare_moltenvk, simd_headers, run


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--gpu', action='store_true', help='also test offscreen drawing on a real Metal device')
    args = parser.parse_args()
    flags = list(FLAGS)
    if platform.machine() == 'arm64':
        flags += ['-I', simd_headers('arm64')]
    with tempfile.TemporaryDirectory(prefix='macOS host tests ') as tmp:
        work = Path(tmp)
        run('clang', *flags, MAC / 'test_platform.c', MAC / 'platform.c', MAC / 'context.S',
            '-o', work / 'platform')
        run(work / 'platform')
        run('clang', *flags, TOOLS / 'mc_test.c', RT / 'plat_posix.c', '-o', work / 'mc_test')
        env = os.environ.copy()
        env.pop('ROR_NO_MC', None)
        for region in ('BESLES-54218', 'BASLUS-21448'):
            env['ROR_MC_DIR'] = str(work / ('test card ' + region))
            run(work / 'mc_test', region, 'write', env=env)
            run(work / 'mc_test', region, 'read', env=env)
            print(region, 'memory card tests passed')
        if args.gpu:
            mvk = prepare_moltenvk(work)
            run('clang', *flags, '-DGS_HW', '-I', mvk / 'include', MAC / 'test_gpu.c',
                RT / 'hw/gs_hw.c', *gpu_link(mvk), '-o', work / 'gpu')
            run(work / 'gpu')


if __name__ == '__main__':
    main()
