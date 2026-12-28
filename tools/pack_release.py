"""Pack the release archives from freshly built ELFs and the files in release/.

    python -I -X utf8 tools/pack_release.py v1.0.0-beta.3

Writes build/release/: the overlay ELF, a Full archive, an Update archive without
the voice and text-reading models of older releases, and SHA256SUMS.txt.
"""
from __future__ import annotations

import hashlib
import re
import shutil
import sys
import zipfile
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RELEASE = ROOT / "release"
OUT = ROOT / "build" / "release"
NAME = "PSVietHoa-Overlays-Plus"
PRIVATE = re.compile(rb"[A-Za-z]:[\\/]Users[\\/]|/home/[a-z]|AIza[0-9A-Za-z_-]{30}|gsk_[0-9A-Za-z]{20}")


def refresh() -> None:
    """Take the newest builds and refuse the ones that must not leave this PC."""
    for source, target in ((ROOT / "build/overlay/psvh_overlay.elf", RELEASE / "psvh_overlay.elf"),
                           (ROOT / "build/engine/tm_engine.elf", RELEASE / "thuyetminh/tm_engine.elf")):
        data = source.read_bytes()
        if b"/api/test/" in data or b"TESTDROP" in data:
            raise SystemExit(f"{source} is a self-test build")
        if PRIVATE.search(data):
            raise SystemExit(f"{source} contains a personal path or key")
        shutil.copyfile(source, target)


def files(update: bool) -> list[Path]:
    found = []
    for path in sorted(RELEASE.rglob("*")):
        name = path.relative_to(RELEASE).as_posix()
        if not path.is_file() or path.suffix == ".zip" or name.endswith((".new", ".bak")):
            continue
        # Users of beta 1 have the voices and the text reader, but not the translator.
        if update and name.startswith("thuyetminh/models/") and not name.startswith("thuyetminh/models/mt/"):
            continue
        found.append(path)
    return found


def size_list() -> str:
    """files.txt: the console compares it with what really arrived over FTP."""
    root = RELEASE / "thuyetminh"
    rows = [f"{path.stat().st_size}\t{path.relative_to(root).as_posix()}"
            for path in sorted(root.rglob("*"))
            if path.suffix in (".ort", ".bin", ".vhbin") or path.parent.name == "tts" and path.suffix == ".tsv"]
    return "\n".join(["# size and name of each file, checked when the payload starts", *rows, ""])


def pack(job: tuple[str, bool]) -> tuple[str, int, int]:
    target, update = job
    chosen = files(update)
    with zipfile.ZipFile(target, "w") as archive:
        for path in chosen:
            archive.write(path, path.relative_to(RELEASE).as_posix(), zipfile.ZIP_DEFLATED, 6)
        archive.write(ROOT / "LICENSE", "LICENSE", zipfile.ZIP_DEFLATED, 6)
        archive.writestr("thuyetminh/files.txt", size_list(), zipfile.ZIP_DEFLATED)
    with zipfile.ZipFile(target) as archive:
        if archive.testzip():
            raise SystemExit(f"{target} is damaged")
        names = set(archive.namelist())
    needed = {"thuyetminh/files.txt", "psvh_overlay.elf", "HUONG_DAN.txt", "thuyetminh/tm_engine.elf",
              "thuyetminh/models/mt/opus-en-vi.bin", "thuyetminh/viethoa/catalog_ui.json"}
    if not update:
        needed |= {"thuyetminh/models/ocr/det.ort", "thuyetminh/models/ocr/rec.ort"}
    if needed - names:
        raise SystemExit(f"{target} lacks {sorted(needed - names)}")
    return target, len(names), Path(target).stat().st_size


def main() -> None:
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    version = sys.argv[1]
    if f'"{version.lstrip("v")}"' not in (ROOT / "overlay/common/psvh_version.h").read_text(encoding="utf-8"):
        raise SystemExit(f"PSVH_VERSION is not {version}")
    refresh()
    OUT.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(RELEASE / "psvh_overlay.elf", OUT / "psvh_overlay.elf")
    jobs = [(str(OUT / f"{NAME}-{version}-{kind}.zip"), kind == "Update") for kind in ("Full", "Update")]
    with ProcessPoolExecutor(2) as pool:
        for target, count, size in pool.map(pack, jobs):
            print(f"{Path(target).name}: {count} files, {size / 1e6:.1f} MB")
    sums = []
    for path in [OUT / "psvh_overlay.elf"] + [Path(j[0]) for j in jobs]:
        with path.open("rb") as stream:
            sums.append(f"{hashlib.file_digest(stream, 'sha256').hexdigest()}  {path.name}")
    (OUT / "SHA256SUMS.txt").write_text("\n".join(sums) + "\n", encoding="utf-8", newline="\n")
    print("\n".join(sums))


if __name__ == "__main__":
    main()
