#!/usr/bin/env python3
"""Exercise the native macOS host and card service without a game image."""
import os
from pathlib import Path
import platform
import tempfile

from build import FLAGS, MAC, RT, TOOLS, simd_headers, run


def main():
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


if __name__ == '__main__':
    main()
