"""Refresh the CRT of a local ps5-payload-sdk from upstream source on Windows.

SDK releases lag behind master: v0.50 stops at firmware 14.22, while master
adds 14.23/14.40/14.42 plus fixes in kernel_proc_copyin/copyout and rtld.
All of that lives in crt1.o, so rebuilding it is enough while the diff since
the installed release only touches crt/.  The script refuses to continue when
headers, libc or stubs changed too; install a full release in that case.

    git clone https://github.com/ps5-payload-dev/sdk.git C:/tm_build/sdk
    python -I -X utf8 tools/update_ps5_sdk.py C:/tm_build/sdk

SPDX-License-Identifier: GPL-3.0-or-later
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
LLVM_BIN = Path(os.environ.get("LLVM_BIN", r"C:\Program Files\LLVM\bin"))

# Same flags as crt/Makefile.
CFLAGS = ["-ffreestanding", "-fno-builtin", "-nostdlib", "-fPIC",
          "-target", "x86_64-sie-ps5", "-fno-plt", "-fno-stack-protector",
          "-fvisibility-nodllstorageclass=default", "-Wall", "-Werror",
          "-fms-extensions", "-Wno-microsoft-anon-tag", "-O1"]


def output(*args) -> str:
    return subprocess.run([str(a) for a in args], check=True, capture_output=True,
                          text=True, encoding="utf-8").stdout.strip()


def objects(crt: Path) -> list[str]:
    text = (crt / "Makefile").read_text(encoding="utf-8").replace("\\\n", " ")
    line = next(l for l in text.splitlines() if l.startswith("OBJ :="))
    return line.split(":=", 1)[1].split()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("source", type=Path, help="git checkout of ps5-payload-dev/sdk")
    parser.add_argument("--sdk", type=Path, default=Path(
        os.environ.get("PS5_SDK", ROOT / "tools/ps5sdk/ps5-payload-sdk")))
    parser.add_argument("--base", default="v0.50", help="release tag installed in --sdk")
    args = parser.parse_args()

    src, sdk = args.source.resolve(), args.sdk.resolve()
    crt, target = src / "crt", sdk / "target/lib/crt1.o"
    if not target.is_file():
        raise SystemExit(f"No SDK at {sdk}")
    changed = output("git", "-C", src, "diff", "--name-only", f"{args.base}..HEAD").splitlines()
    other = [p for p in changed if p.startswith(("include/", "libc/", "libufs/", "sce_stubs/", "libcxx"))]
    if other:
        raise SystemExit("More than crt/ changed, install a full SDK:\n  " + "\n  ".join(other))

    env = dict(os.environ, SCE_PROSPERO_SDK_DIR=str(sdk) + os.sep)
    with tempfile.TemporaryDirectory() as tmp:
        built = []
        for name in objects(crt):
            stem = name.removesuffix(".o")
            source = next(p for p in (crt / f"{stem}.c", crt / f"{stem}.S") if p.is_file())
            obj = Path(tmp) / name
            flags = ["--no-default-config", *CFLAGS, "-isysroot", sdk]
            if source.suffix == ".S":
                flags.append("-masm=intel")
            subprocess.run([str(a) for a in (LLVM_BIN / "clang.exe", *flags, "-c", source, "-o", obj)],
                           check=True, env=env)
            built.append(obj)
        out = Path(tmp) / "crt1.o"
        subprocess.run([str(a) for a in (LLVM_BIN / "ld.lld.exe", "-m", "elf_x86_64", "-r",
                                         "-o", out, *built)], check=True)
        backup = target.with_name(f"crt1.{args.base}.o")
        if not backup.exists():
            shutil.copy2(target, backup)
        shutil.copyfile(out, target)
    version = output("git", "-C", src, "describe", "--tags", "--always")
    (sdk / "CRT_VERSION.txt").write_text(version + "\n", encoding="utf-8")
    print(f"OK {target} <- {version} (backup: {backup.name})")


if __name__ == "__main__":
    main()
