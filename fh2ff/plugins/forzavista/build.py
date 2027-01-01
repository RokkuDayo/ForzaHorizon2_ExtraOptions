"""Build Forzavista (Forza Horizon 2 Presents Fast & Furious): python build.py <zig.exe>.

Output: dist/Forzavista, the mod's folder as it's installed in mods\\Forza Horizon 2 Presents Fast & Furious\\Forzavista:
plugins\\FH2FFForzavista.dll, media\\UI\\Textures\\Forzavista\\pin_*.swatchbin, LICENSE, README.md.
The DLL imports Windows' own kernel32 and msvcrt only (import libraries made from System32's DLLs)."""
from pathlib import Path
import os
import shutil
import struct
import subprocess
import sys

src = Path(__file__).resolve().parent
zig = Path(sys.argv[1]).resolve()
diagnostics = ['-DEO_RUNTIME_DIAGNOSTICS=1'] if '--runtime-diagnostics' in sys.argv[2:] else []
cache = src / "build"
cache.mkdir(exist_ok=True)
mod = src / "dist" / "Forzavista"
(mod / "plugins").mkdir(parents=True, exist_ok=True)

for name in ("kernel32", "msvcrt"):
    data = (Path(os.environ["WINDIR"]) / "System32" / (name + ".dll")).read_bytes()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    opt = pe + 24
    section = opt + struct.unpack_from("<H", data, pe + 20)[0]

    def offset(rva):
        for i in range(struct.unpack_from("<H", data, pe + 6)[0]):
            _, va, size, raw = struct.unpack_from("<IIII", data, section + 40 * i + 8)
            if va <= rva < va + size:
                return raw + rva - va
        raise ValueError(hex(rva))

    e = offset(struct.unpack_from("<I", data, opt + 112)[0])
    names = offset(struct.unpack_from("<I", data, e + 32)[0])
    exports = []
    for i in range(struct.unpack_from("<I", data, e + 24)[0]):
        at = offset(struct.unpack_from("<I", data, names + 4 * i)[0])
        exports.append(data[at:data.index(b"\0", at)].decode())
    (cache / (name + ".def")).write_text("LIBRARY " + name + ".dll\nEXPORTS\n" + "\n".join(exports) + "\n")
    subprocess.run([str(zig), "dlltool", "-m", "i386:x86-64", "-d", str(cache / (name + ".def")), "-l",
                    str(cache / (name + ".lib"))], check=True)

objects = []
for name in ("plugin.c", "hooks.c", "forzavista.c"):
    obj = cache / (name + ".obj")
    objects.append(str(obj))
    subprocess.run([str(zig), "clang", "-target", "x86_64-w64-windows-gnu", "-c", "-ffreestanding", "-fno-builtin",
                    "-fno-stack-protector", "-fms-extensions", "-funwind-tables", "-O2", "-Wall", "-Wextra",
                    "-Wno-missing-field-initializers", "-Werror",
                    "-isystem", str(zig.parent / "lib/include"), "-isystem", str(zig.parent / "lib/libc/include/any-windows-any"),
                    *diagnostics, str(src / name), "-o", str(obj)], check=True)
out = mod / "plugins" / "FH2FFForzavista.dll"
subprocess.run([str(zig), "lld-link", "/dll", "/entry:DllMain", "/machine:x64", "/nodefaultlib", "/dynamicbase",
                "/nxcompat", "/Brepro", "/implib:" + str(cache / "Forzavista.lib"), "/out:" + str(out), *objects,
                *[str(cache / (n + ".lib")) for n in ("kernel32", "msvcrt")]], check=True)
if (mod / "media").exists():
    shutil.rmtree(mod / "media")
shutil.copytree(src / "media", mod / "media")
for name in ("LICENSE", "README.md"):
    shutil.copy2(src / name, mod / name)
print(mod)
