"""Build boot.dol without make: compiles source/*.c with a powerpc-eabi GCC and writes a .dol.

Used by the Windows installer, which brings its own small toolchain:
    python build_dol.py <toolchain folder> <project folder> <out.dol>
The toolchain folder has bin/ (gcc), wii/include, wii/lib (newlib, libogc, libfat and friends).
"""
import concurrent.futures
import glob
import os
import struct
import subprocess
import sys

LIBS = "-lfat -lwiiuse -lbte -lasnd -lmad -logc -lm".split()
# (the Makefile's flags, with -mrvl written out: only devkitPPC's own GCC knows that one)
FLAGS = ("-O2 -w -std=gnu23 -DGEKKO -D__wii__ -DHW_RVL -mcpu=750 -meabi -msdata=eabi -mhard-float "
         "-ffunction-sections -fdata-sections -fno-strict-aliasing").split()
# (devkitPPC's 32-bit types are int, a plain powerpc-eabi GCC's are long)
FLAGS += [x for t in ("INT32", "INT_LEAST32") for x in (f"-U__{t}_TYPE__", f"-D__{t}_TYPE__=int",
                                                        f"-U__U{t}_TYPE__", f"-D__U{t}_TYPE__=unsigned int")]
EXACT = ["-fwrapv", "-ffp-contract=off"]      # the world generator: math exactly like the PC game


def elf_to_dol(elf, dol):
    d = open(elf, "rb").read()
    entry, phoff = struct.unpack_from(">II", d, 24)
    phsize, phnum = struct.unpack_from(">HH", d, 42)
    text, data, bss = [], [], []
    for i in range(phnum):
        kind, off, vaddr, paddr, filesz, memsz, flags, _ = struct.unpack_from(">8I", d, phoff + i * phsize)
        if kind != 1 or not memsz:
            continue
        if filesz:
            (text if flags & 1 else data).append((paddr, d[off:off + filesz]))
        if memsz > filesz:
            bss.append((paddr + filesz, memsz - filesz))
    if len(text) > 7 or len(data) > 11:
        sys.exit("too many sections for a .dol")
    offs, addrs, sizes, body, pos = [0] * 18, [0] * 18, [0] * 18, b"", 0x100
    for slot, (addr, blob) in list(enumerate(text)) + [(7 + i, s) for i, s in enumerate(data)]:
        blob += b"\0" * (-len(blob) % 32)
        offs[slot], addrs[slot], sizes[slot] = pos, addr, len(blob)
        body += blob
        pos += len(blob)
    b0 = min((a for a, _ in bss), default=0)
    b1 = max((a + n for a, n in bss), default=0)
    head = struct.pack(">18I18I18I3I", *offs, *addrs, *sizes, b0, b1 - b0, entry)
    open(dol, "wb").write(head.ljust(0x100, b"\0") + body)


def main():
    tc, here, out = map(os.path.abspath, sys.argv[1:4])
    ext = ".exe" if os.name == "nt" else ""
    gcc = os.path.join(tc, "bin", "powerpc-eabi-gcc" + ext)
    build = os.path.join(here, "build")
    os.makedirs(build, exist_ok=True)
    env = dict(os.environ, PATH=os.path.join(tc, "bin") + os.pathsep + os.environ.get("PATH", ""))
    quiet = {"creationflags": 0x08000000} if os.name == "nt" else {}      # no console windows
    rel = os.path.relpath
    inc = os.path.join(tc, "wii", "include")
    files = sorted(glob.glob(os.path.join(here, "source", "*.c")), key=os.path.getsize, reverse=True)

    def compile_one(c):
        name = os.path.basename(c)[:-2]
        extra = EXACT if name.startswith("worldgen") or name == "netrand" else []
        r = subprocess.run([gcc, *FLAGS, *extra, "-isystem", rel(inc, build), "-c", rel(c, build), "-o", name + ".o"],
                           cwd=build, env=env, capture_output=True, text=True, errors="replace", **quiet)
        return name, r

    done = 0
    with concurrent.futures.ThreadPoolExecutor(max(1, os.cpu_count() or 1)) as pool:
        jobs = [pool.submit(compile_one, c) for c in files]
        for j in concurrent.futures.as_completed(jobs):
            name, r = j.result()
            done += 1
            if r.returncode:
                for k in jobs:
                    k.cancel()
                sys.exit(f"could not compile {name}.c:\n{(r.stdout + r.stderr)[-3000:]}")
            print(f"   {done}/{len(files)}  {name}", flush=True)

    lib = os.path.join(tc, "wii", "lib")
    L = lambda n: rel(os.path.join(lib, n), build)
    objs = [os.path.basename(c)[:-2] + ".o" for c in files]
    r = subprocess.run([gcc, "-nostdlib", "-nostartfiles", "-Wl,--gc-sections", "-T", L("rvl.ld"), L("ecrti.o"), L("crtbegin.o"),
                        L("crtmain.o"), *objs, "-L" + rel(lib, build), *LIBS, "-lgcc",
                        "-Wl,--start-group", "-lsysbase", "-lc", "-Wl,--end-group", "-lgcc", L("crtend.o"), L("ecrtn.o"),
                        "-o", "TerraView.elf"], cwd=build, env=env, capture_output=True, text=True, errors="replace", **quiet)
    if r.returncode:
        sys.exit("could not link:\n" + (r.stdout + r.stderr)[-3000:])
    elf_to_dol(os.path.join(build, "TerraView.elf"), out)
    print(f"   built {os.path.basename(out)} ({os.path.getsize(out) // 1024} KB)")


if __name__ == "__main__":
    main()
