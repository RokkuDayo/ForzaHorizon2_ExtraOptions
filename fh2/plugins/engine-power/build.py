"""Build Engine Power with Python 3.10 or newer and Zig 0.17.1.

    python build.py /path/to/zig             dist/EO_EnginePower.dll, for the game
    python build.py /path/to/zig --native    build/native/, for this computer
    python build.py ... --out DIR            write the result to DIR instead

The tests and tools/engine_power.py load the library that --native makes. It runs
the same plugin code as the game DLL. Intermediate files go to build/.
The model (model.py) is already translated to src/model.zig. See gen_model.py.
"""
import argparse
import platform
import shutil
import subprocess
import sys
from pathlib import Path

from version_resource import version_resource

FOLDER = Path(__file__).resolve().parent
ZIG_SERIES = '0.17.'  # Zig changes its language between minor versions


def native_name():
    """The file name of the library that --native makes on this computer."""
    if sys.platform == 'win32':
        return 'EO_EnginePower.dll'
    return 'libengine_power.' + ('dylib' if sys.platform == 'darwin' else 'so')


def host_target():
    """A Linux target that uses the C library of Zig, so that no system headers are needed."""
    if not sys.platform.startswith('linux'):
        return []
    machine = {'x86_64': 'x86_64', 'amd64': 'x86_64', 'aarch64': 'aarch64', 'arm64': 'aarch64'}
    name = platform.machine().lower()
    if name not in machine:
        return []
    libc = 'gnu' if platform.libc_ver()[0] == 'glibc' else 'musl'
    return ['-target', '%s-linux-%s' % (machine[name], libc)]


def command(zig, output, windows):
    build = FOLDER / 'build'
    common = [str(zig), 'build-lib', '-dynamic', '-O', 'ReleaseSafe', '-fsingle-threaded', '-mcpu=baseline',
              '--cache-dir', str(build / 'zig-cache')]
    source = str(FOLDER / 'src' / 'plugin.zig')
    if windows:
        resource = build / 'version.res'
        resource.write_bytes(version_resource())
        return common + ['-target', 'x86_64-windows-gnu', '-fstrip', '-fentry=DllMainCRTStartup', '-lkernel32',
                         '-fno-emit-implib', '--name', 'EO_EnginePower', '-femit-bin=' + str(output), source,
                         str(resource)]
    return common + host_target() + ['-lc', '--name', 'engine_power', '-femit-bin=' + str(output), source,
                                     str(FOLDER / 'sdk' / 'native_host.c')]


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('zig', help='path to the zig 0.17.1 program')
    parser.add_argument('--native', action='store_true', help='build for this computer instead of the game')
    parser.add_argument('--out', type=Path, help='output folder (default: dist, or build/native with --native)')
    args = parser.parse_args(argv)
    zig = shutil.which(args.zig)
    if not zig:
        sys.exit('zig not found: %s' % args.zig)
    zig = Path(zig).resolve()
    version = subprocess.run([str(zig), 'version'], capture_output=True, text=True, check=True).stdout.strip()
    if not version.startswith(ZIG_SERIES):
        sys.exit('build.py needs Zig 0.17.1. This zig is version %s.' % version)

    default = FOLDER / 'build' / 'native' if args.native else FOLDER / 'dist'
    output = (args.out.resolve() if args.out else default)
    output.mkdir(parents=True, exist_ok=True)
    (FOLDER / 'build').mkdir(exist_ok=True)
    result = output / (native_name() if args.native else 'EO_EnginePower.dll')
    windows = not args.native or sys.platform == 'win32'
    subprocess.run(command(zig, result, windows), check=True)
    print(result)
    return result


if __name__ == '__main__':
    main()
