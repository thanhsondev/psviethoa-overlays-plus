"""What both payload builds share. Used by build.py and build_overlay.py.

FLAGS sends every kernel call through overlay/common/psvh_kernel_guard.c and
names the build; check_kernel_calls() refuses an object that goes around it.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from __future__ import annotations

import hashlib
import re
import subprocess
from pathlib import Path

HERE = Path(__file__).resolve().parent
COMMON = HERE / "common"
GUARD = COMMON / "psvh_kernel_guard.c"
UNSAFE = re.compile(r"\b(?:kernel_[a-z]\w*|mdbg_\w+|dlopen|dlsym|dlclose)$")


def build_id() -> str:
    """Eight letters that change with the source, so a report names its build."""
    digest = hashlib.sha256()
    for path in sorted(HERE.rglob("*")):
        if path.suffix in (".c", ".cpp", ".h", ".hpp", ".S") and not path.name.startswith("test_"):
            digest.update(path.relative_to(HERE).as_posix().encode())
            digest.update(path.read_bytes().replace(b"\r\n", b"\n"))
    return digest.hexdigest()[:8]


FLAGS = ["-include", str(COMMON / "psvh_kernel_guard.h"), "-I", str(COMMON), f'-DPSVH_BUILD="{build_id()}"']


def check_kernel_calls(nm: str, objects) -> None:
    bad = []
    for obj in map(Path, objects):
        if GUARD.stem in obj.stem:
            continue
        out = subprocess.run([nm, "-u", str(obj)], check=True, capture_output=True, text=True).stdout
        bad += [f"  {obj.name}: {m.group()}" for m in map(UNSAFE.search, map(str.strip, out.splitlines())) if m]
    if bad:
        raise SystemExit("Not locked, add these to overlay/common/psvh_kernel_guard:\n" + "\n".join(bad))
