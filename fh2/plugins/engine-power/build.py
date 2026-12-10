"""Build EO_EnginePower.dll with Python 3.10+ and Zig 0.15.2 (or plain clang).

Usage:
    python build.py /path/to/zig            build with Zig, like the other plugins
    python build.py --clang                 use clang, lld-link and llvm-dlltool from PATH
    python build.py ... --out DIR           write the DLL to DIR instead of dist/

The DLL is written to dist/EO_EnginePower.dll. Intermediate files stay in build/.
engine_power.sql is turned into build/engine_power_sql.h first; the DLL embeds it.
With --clang the Win32 declarations come from tests/winstub/windows.h (a stand-in
that only declares what this plugin uses), so no Windows SDK is needed.
"""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys

import sql_expand
from version_resource import version_resource

FOLDER = Path(__file__).resolve().parent


def find_tools(args):
    if args.clang:
        names = {'compiler': 'clang', 'linker': 'lld-link', 'dlltool': 'llvm-dlltool'}
        found = {key: shutil.which(name) for key, name in names.items()}
        missing = [names[key] for key, path in found.items() if not path]
        if missing:
            sys.exit('--clang needs these programs on PATH: ' + ', '.join(missing))
        return ([found['compiler']], [found['linker']], [found['dlltool']],
                ['-I', str(FOLDER / 'tests' / 'winstub')])
    zig = args.zig.resolve()
    if not zig.exists():
        sys.exit('zig not found: %s' % zig)
    return ([str(zig), 'clang'], [str(zig), 'lld-link'], [str(zig), 'dlltool'],
            ['-isystem', str(zig.parent / 'lib/include'),
             '-isystem', str(zig.parent / 'lib/libc/include/any-windows-any')])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('zig', nargs='?', type=Path, help='path to zig (zig.exe on Windows)')
    parser.add_argument('--clang', action='store_true', help='use clang, lld-link and llvm-dlltool from PATH')
    parser.add_argument('--out', type=Path, help='output folder (default: dist next to this script)')
    args = parser.parse_args()
    if bool(args.zig) == args.clang:
        parser.error('give the path to zig, or --clang')
    compiler, linker, dlltool, headers = find_tools(args)

    build = FOLDER / 'build'
    output = args.out.resolve() if args.out else FOLDER / 'dist'
    build.mkdir(exist_ok=True)
    output.mkdir(parents=True, exist_ok=True)

    header = build / 'engine_power_sql.h'
    statements = sql_expand.load()
    header.write_text(sql_expand.c_header(statements), encoding='utf-8', newline='\n')
    resource = build / 'version.res'
    resource.write_bytes(version_resource())
    library = build / 'kernel32.lib'
    subprocess.run(dlltool + ['-m', 'i386:x86-64', '-d', str(FOLDER / 'sdk' / 'kernel32.def'),
                              '-l', str(library)], check=True)

    obj = build / 'EO_EnginePower.obj'
    dll = output / 'EO_EnginePower.dll'
    command = compiler + ['-target', 'x86_64-w64-windows-gnu', '-c', '-ffreestanding', '-fno-builtin',
                          '-fno-stack-protector', '-fms-extensions', '-funwind-tables', '-O2',
                          '-Wall', '-Wextra', '-Werror', '-D_WIN32_WINNT=0x0601',
                          '-I', str(FOLDER / 'sdk'), '-I', str(build)] + headers
    subprocess.run(command + [str(FOLDER / 'EO_EnginePower.c'), '-o', str(obj)], check=True)
    subprocess.run(linker + ['/dll', '/entry:DllMain', '/machine:x64', '/nodefaultlib', '/dynamicbase',
                             '/nxcompat', '/Brepro', '/out:' + str(dll),
                             '/implib:' + str(build / 'EO_EnginePower.lib'), str(obj), str(resource),
                             str(library)], check=True)
    print(dll)


if __name__ == '__main__':
    main()
