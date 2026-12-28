// Which files the loader calls missing or cut off, with real files on the disk.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include "../overlay/common/psvh_data_check.h"

namespace fs = std::filesystem;
static const fs::path root = "build/data_check";

static void put(const std::string& name, const std::string& text) {
  fs::create_directories((root / name).parent_path());
  std::ofstream(root / name, std::ios::binary) << text;
}

static std::string elf(size_t size) {
  std::string e(size, '\0');
  e.replace(0, 6, std::string("\177ELF\2\1", 6));
  auto set = [&](size_t at, unsigned long long v, int n) { for (int i = 0; i < n; i++) e[at + i] = (char)(v >> 8 * i); };
  set(32, 64, 8); set(54, 56, 2); set(56, 1, 2);            // one segment
  set(40, size - 128, 8); set(58, 64, 2); set(60, 2, 2);    // section table at the very end
  set(64 + 8, 0, 8); set(64 + 32, size / 2, 8);
  return e;
}

int main() {
  psvh_bad_file_t bad[4];
  int need = -1;
  auto check = [&] { return psvh_data_check(root.string().c_str(), bad, 4, &need); };
  fs::remove_all(root);

  // Nothing copied: every known name, the needed ones first.
  assert(check() == 7 && need == 3 && std::string(bad[0].file) == "tm_engine.elf" && !bad[0].partly && bad[2].need && !bad[3].need);

  // A folder of an older release has no list; names are enough.
  put("tm_engine.elf", elf(4096));
  for (const char* f : {"models/ocr/det.ort", "models/ocr/rec.ort", "models/mt/opus-en-vi.bin", "models/tts/kokoro_vi_lite.ort",
                        "models/tts/trada_enc.ort", "models/tts/piper_csa.ort"})
    put(f, std::string(1000, 'x'));
  assert(check() == 0 && need == 0);

  // With the list, a file that ends too early is found.
  put("files.txt", "# comment\r\n1000\tmodels/ocr/det.ort\r\n1001\tmodels/ocr/rec.ort\r\n5000\tviethoa/gow.vhbin\n900\tmodels/tts/piper_csa.ort\n"
                   "\n7\t../secret\n9\n12\tbad\"name\n");
  assert(check() == 2 && need == 1);
  assert(std::string(bad[0].file) == "models/ocr/rec.ort" && bad[0].need && bad[0].partly);
  assert(std::string(bad[1].file) == "viethoa/gow.vhbin" && !bad[1].need && !bad[1].partly);

  // A known file the list forgot is still looked for.
  fs::remove(root / "models/mt/opus-en-vi.bin");
  assert(check() == 3 && need == 1);

  // The engine is measured by itself: cut anywhere, or not an ELF at all.
  put("models/ocr/rec.ort", std::string(1001, 'x'));
  const std::string whole = elf(4096);
  for (size_t cut : {0u, 10u, 64u, 119u, 121u, 2047u, 3000u, 4095u}) {
    put("tm_engine.elf", whole.substr(0, cut));
    check();
    assert(need == 1 && std::string(bad[0].file) == "tm_engine.elf" && bad[0].partly == (cut > 0));
  }
  put("tm_engine.elf", std::string(4096, 'x'));
  assert(check() == 3 && need == 1);
  put("tm_engine.elf", whole);
  assert(check() == 2 && need == 0);
  fs::remove_all(root);

  if (fs::exists("build/engine/tm_engine.elf")) assert(psvh_elf_whole("build/engine/tm_engine.elf"));
  puts("PASS missing and cut off files are named, the needed ones first");
}
