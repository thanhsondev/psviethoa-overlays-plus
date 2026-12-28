# Repository Guidelines

## Project Structure

PSVietHoa Overlays Plus builds two PS5 components. The on-screen overlay and web UI live in `overlay/payload/`, with loader code in `overlay/loader/` and shared utilities in `overlay/common/`. The engine in `overlay/thuyetminh/` handles capture, OCR, translation, and speech synthesis. Update its `API.md` alongside changes to the HTTP interface.

`tools/` contains Python utilities, and `assets/` holds icons. Edit translation tables in `release/thuyetminh/viethoa/`. Preserve UTF-8, tab separators, and Vietnamese diacritics. Keep model license notices in `release/thuyetminh/models/`.

## Build and Development

Run these commands from the repository root in Windows PowerShell with Python, LLVM/Clang, and `ps5-payload-sdk`. Set `PS5_SDK` and `LLVM_BIN` for custom installations. The engine also needs PS5 builds of ONNX Runtime and Mbed TLS. Configure their paths with `ORT_SRC`, `ORT_BUILD`, and `MBEDTLS_DIR`.

- `python -I -X utf8 overlay/build_overlay.py` builds `build/overlay/psvh_overlay.elf`.
- `python -I -X utf8 build.py engine` builds `build/engine/tm_engine.elf`.
- `python -I -X utf8 build.py ocrtest` builds the standalone OCR check in `build/ocrtest/`.

To pick up firmware offsets newer than the installed SDK release, clone `ps5-payload-dev/sdk` and run `python -I -X utf8 tools/update_ps5_sdk.py <clone>`, then rebuild both ELFs.

Keep generated ELFs, SDKs, model weights, and `build/` out of Git.

## Coding Style

Match the surrounding file. Use two spaces in engine C/C++ and four in Python and most overlay UI code. Use `snake_case` for functions and retain the `tm_` and `psvh_` module prefixes. No repository-wide formatter or linter is configured.

## Testing Guidelines

Rebuild each affected component. Follow `overlay/thuyetminh/test_ocr_main.cpp` when naming standalone checks (`test_<feature>_main.cpp`). No unit-test framework or coverage threshold is configured.

For local OCR comparisons, run `python -I tools/ocr_ref.py frame.png` with NumPy, SciPy, Pillow, ONNX Runtime, and the reference models in `models/ocr/`. Compare recognized text and bounding boxes against the same frame on PS5. The console check writes results and timings to `/data/thuyetminh/ocrtest.txt`.

## Commits and Pull Requests

Follow the history’s lowercase prefixes, such as `feat:`, `docs:`, and `chore:`. Use a short, specific subject. In pull requests, summarize the change, link relevant issues, and list builds and checks performed. Include screenshots for UI changes and the console model and firmware for hardware tests.
