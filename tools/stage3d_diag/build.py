"""Build tools/stage3d_diag/stage3d_diag.3dsx and deploy to Azahar SD card."""
import os
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
DKP = Path(os.environ.get("DEVKITPRO", r"C:\devkitPro"))
GCC = DKP / "devkitARM/bin/arm-none-eabi-gcc.exe"
PICASSO = DKP / "tools/bin/picasso.exe"
SMDHTOOL = DKP / "tools/bin/smdhtool.exe"
TOOL3DSX = DKP / "tools/bin/3dsxtool.exe"


def run(cmd):
    print("+", " ".join(str(c) for c in cmd))
    r = subprocess.run([str(c) for c in cmd])
    if r.returncode != 0:
        sys.exit(r.returncode)


def build_pica_header(pica_path: Path, hdr_path: Path, sym: str):
    shbin = pica_path.with_suffix(".shbin")
    run([PICASSO, pica_path, "-o", shbin])
    data = shbin.read_bytes()
    arr = ", ".join(f"0x{b:02x}" for b in data)
    hdr_path.write_text(
        f"#pragma once\n#include <stdint.h>\n"
        f"static const uint8_t {sym}[{len(data)}] __attribute__((aligned(4))) = {{{arr}}};\n"
        f"static const uint32_t {sym}_size = {len(data)}u;\n"
    )


def main():
    build_pica_header(HERE / "ref.v.pica", HERE / "ref_shbin.h", "ref_shbin")
    build_pica_header(HERE / "math_ref.v.pica", HERE / "math_ref_shbin.h", "math_ref_shbin")

    arch = ["-march=armv6k", "-mtune=mpcore", "-mfloat-abi=hard", "-mtp=soft"]
    cflags = [
        *arch, "-O2", "-g", "-Wall", "-Wextra", "-std=gnu11", "-D__3DS__",
        f"-I{DKP / 'libctru/include'}",
        f"-I{DKP / 'portlibs/3ds/include'}",
    ]
    obj = HERE / "main.o"
    elf = HERE / "stage3d_diag.elf"
    smdh = HERE / "stage3d_diag.smdh"
    out3dsx = HERE / "stage3d_diag.3dsx"

    run([GCC, *cflags, "-c", HERE / "main.c", "-o", obj])
    run([
        GCC, *arch, "-specs=3dsx.specs", obj,
        f"-L{DKP / 'portlibs/3ds/lib'}",
        f"-L{DKP / 'libctru/lib'}",
        "-lcitro2d", "-lcitro3d", "-lctru", "-lm",
        "-o", elf,
    ])
    icon = Path(r"C:\Users\furka\Documents\GitHub\away3dbasicfire\build\translated\3ds\icon.png")
    smdh_cmd = [SMDHTOOL, "--create", "Stage3D PICA200 Diag v2", "Real-3DS Bisection 07/16/18", "FlashPorter"]
    if icon.exists():
        smdh_cmd.append(icon)
    else:
        smdh_cmd.append(DKP / "libctru/default_icon.png")
    smdh_cmd.append(smdh)
    run(smdh_cmd)
    run([TOOL3DSX, elf, out3dsx, f"--smdh={smdh}"])

    sd = Path(os.environ.get("APPDATA", "")) / "Azahar/sdmc/3ds"
    if sd.exists():
        shutil.copy2(out3dsx, sd / out3dsx.name)
        print("deployed", sd / out3dsx.name)
    print(f"BUILT {out3dsx} ({out3dsx.stat().st_size / 1024:.1f} KB)")


if __name__ == "__main__":
    main()
