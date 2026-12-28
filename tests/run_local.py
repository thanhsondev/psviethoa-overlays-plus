"""Run portable narration and overlay tests without a PS5. Use --ocr for local release models."""
from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"


def compiler() -> list[str]:
    if os.environ.get("CXX"):
        return [os.environ["CXX"]]
    local = BUILD / "host-tools" / "ziglang" / "zig.exe"
    if local.is_file():
        return [str(local), "c++"]
    if shutil.which("zig"):
        return ["zig", "c++"]
    return ["c++"]


def run_ocr() -> None:
    import numpy as np
    from PIL import Image, ImageDraw, ImageFont

    sys.path.insert(0, str(ROOT / "tools"))
    import ocr_ref

    models = ROOT / "release/thuyetminh/models/ocr"
    ocr_ref.DET, ocr_ref.REC = (str(models / f"{name}.ort") for name in ("det", "rec"))
    ocr = ocr_ref.Ocr(threads=3)
    font = ImageFont.truetype(os.environ.get("TM_TEST_FONT", "segoeui.ttf"), 40)
    for line in (
        "Chúng ta đi thôi.", "Chúng ta đi thôi. Nhanh!",
        "Đừng đi về bên phải.", "Đừng đi về bên trái.",
        "Đi!", "Mau lên, chúng ta phải đi ngay!", "Chúng ta đi", "Chúng ta đi đi!",
    ):
        image = Image.new("L", (1280, 156), 30)
        ImageDraw.Draw(image).text((640, 78), line, fill=250, font=font, anchor="mm")
        result, _ = ocr(np.asarray(image))
        actual = " ".join(item["text"] for item in result)
        if actual != line:
            raise AssertionError(f"Expected {line!r}, got {actual!r}")
        print("PASS OCR", line)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ocr", action="store_true")
    args = parser.parse_args()
    BUILD.mkdir(exist_ok=True)
    jobs = []
    for source in sorted((ROOT / "tests").glob("test_*_main.cpp")):
        exe = BUILD / (source.stem + (".exe" if os.name == "nt" else ""))
        flags = ["-std=c++20", "-O2", "-Wall"]
        if os.name != "nt":
            flags.append("-pthread")
        sources = [source]
        if source.name == "test_local_mt_main.cpp":
            sources.extend(ROOT / "overlay/thuyetminh" / name
                           for name in ("tm_local_mt.cpp", "tm_translate.cpp"))
        if source.name == "test_kernel_guard_main.cpp":
            flags += ["-I", ROOT / "tests/stubs"]
        if source.name == "test_screen_main.cpp":
            sources.append(ROOT / "overlay/thuyetminh/tm_screen.cpp")
        jobs.append(([*compiler(), *flags, *sources, "-o", exe], exe))
    # Compile (and read text) side by side, but run one at a time: some tests check timing.
    with ThreadPoolExecutor(max_workers=min(4, os.cpu_count() or 1)) as pool:
        ocr = pool.submit(run_ocr) if args.ocr else None
        list(pool.map(lambda job: subprocess.run(job[0], check=True), jobs))
        if ocr:
            ocr.result()
    for _, exe in jobs:
        subprocess.run([exe], check=True, timeout=30, cwd=ROOT)
    page = (ROOT / "overlay/payload/web_server.cpp").read_text(encoding="utf8")
    scripts = re.findall(r"<script>(.*?)</script>", page, re.DOTALL)
    if not scripts:
        raise RuntimeError("Missing embedded web UI")
    for script in scripts:
        subprocess.run(["node", "--check", "-"], input=script.encode(), check=True)
    print("PASS embedded JavaScript syntax")
    subprocess.run(["node", ROOT / "tests/test_hud_web.js"], check=True, timeout=20)
    subprocess.run(["node", ROOT / "tests/test_combo_web.js"], check=True, timeout=20)


if __name__ == "__main__":
    main()
