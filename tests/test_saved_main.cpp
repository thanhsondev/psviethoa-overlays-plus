// Saved translations, the play mode and safe file replacement.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <fstream>
#include <sstream>
#include "../overlay/thuyetminh/tm_mode.hpp"
#include "../overlay/thuyetminh/tm_saved.hpp"

static std::string read(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  std::ostringstream o;
  o << f.rdbuf();
  return o.str();
}

static void write(const std::string& path, const std::string& data) {
  std::ofstream(path, std::ios::binary) << data;
}

static void test_keys() {
  using tm_saved::key;
  assert(key("I'm hungry...") == key("I'm hungry.."));
  assert(key("Wait, Ciri!") == key("Wait  Ciri."));
  assert(key("Don\xE2\x80\x99t move") == key("Don't move"));
  // Never the same line.
  assert(key("Collect 2 herbs") != key("Collect 3 herbs"));
  assert(key("You are leaving?") != key("You are leaving."));
  assert(key("We're here") != key("Were here"));
  assert(key("It costs 1.5 gold") != key("It costs 15 gold"));
  assert(key("Pay 5%") != key("Pay 5"));
  assert(key("Down to -5") != key("Down to 5"));
  assert(key("...").empty() && key("").empty());
}

static void test_store() {
  tm_saved::Store s;
  assert(s.add("I will protect you.", "Tôi sẽ bảo vệ anh."));
  assert(s.find("I will protect you") && *s.find("I will protect you!") == "Tôi sẽ bảo vệ anh.");
  assert(!s.find("I will protect you?"));
  assert(!s.add("TOR", "TOR") && !s.add("OTOPS", "OTOPS."));
  assert(!s.add("A", "Một") && !s.add("", "x") && !s.add("Hello there", ""));
  assert(!s.add(std::string(513, 'a'), "dài"));
  assert(s.size() == 1);
  assert(s.add("I will protect you", "Ta sẽ che chở ngươi.") && s.size() == 1);
  assert(*s.find("I will protect you.") == "Ta sẽ che chở ngươi.");
  // Full: the oldest line makes room, never a random one.
  s.clear();
  auto name = [](size_t i) { return "Line number " + std::to_string(i); };
  for (size_t i = 0; i < tm_saved::max_lines + 3; ++i) assert(s.add(name(i), "Câu " + std::to_string(i)));
  assert(s.size() == tm_saved::max_lines);
  assert(!s.find(name(0)) && !s.find(name(2)) && s.find(name(3)) && s.find(name(tm_saved::max_lines + 2)));
  tm_saved::Store moved = std::move(s);
  assert(moved.size() == tm_saved::max_lines && moved.find(name(7)));
}

static void test_files() {
  const std::string path = "build/test_saved.tsv";
  std::remove(path.c_str());
  tm_saved::Store s;
  assert(s.load_clean(path) == 0 && s.size() == 0 && read(path).empty());

  // A file of an older version: junk goes, good lines stay, the head is new.
  write(path, "Good morning.\tChào buổi sáng.\r\nTOR\tTOR\nbroken line\n"
              "Good morning\tXin chào buổi sáng.\nWhere is she?\tCô ấy đâu?\n"
              "Hold on. I hear something.\tTôi nghe thấy gì đó.\n");   // lost its first sentence
  assert(s.load_clean(path) == 3 && s.size() == 2);
  assert(*s.find("Good morning!") == "Xin chào buổi sáng.");
  const std::string clean = read(path);
  assert(clean.rfind(std::string(tm_saved::file_head) + "\n", 0) == 0);
  assert(clean.find("TOR") == std::string::npos && clean.find("broken") == std::string::npos);

  // Of this version: such a line is whole and stays.
  write(path, clean + "Hold on. I hear something.\tChờ chút. Tôi nghe thấy gì đó.\n");
  assert(s.load_clean(path) == 0 && s.size() == 3);
  write(path, clean);
  assert(s.load_clean(path) == 0 && s.size() == 2);

  // New lines are added at the end; a clean file is not rewritten.
  assert(tm_saved::append(path, "Follow\tme.", "Đi theo tôi."));
  const std::string added = read(path);
  assert(added == clean + "Follow me.\tĐi theo tôi.\n");
  assert(s.load_clean(path) == 0 && s.size() == 3 && read(path) == added);

  // The first line of a new file writes the head too.
  std::remove(path.c_str());
  assert(tm_saved::append(path, "Follow me.", "Đi theo tôi."));
  assert(s.load(path).current && s.size() == 1);

  // An overlong row is skipped as a whole.
  write(path, std::string(tm_saved::file_head) + "\n" + std::string(9000, 'x') + "\ty\nRun away!\tChạy đi!\n");
  assert(s.load(path).read == 1 && s.size() == 1 && s.find("Run away"));

  assert(tm_replace_file(path, "one") && read(path) == "one");
  assert(tm_replace_file(path, "two") && read(path) == "two" && read(path + ".tmp").empty());
  assert(!tm_replace_file("build/no-such-folder/x.ini", "three"));
  std::remove(path.c_str());
}

static void test_modes() {
  using namespace tm_mode;
  Switches s;
  assert(current(s) == Both);
  for (int i = 0; i < count; ++i) {
    Switches t;
    apply(t, (Mode)i);
    assert(current(t) == i && from_name(names[i]) == i);
  }
  assert(from_name("nonsense") == count && from_name(nullptr) == count);
  // "Already Vietnamese" and back keeps the kind of translation.
  s.translate = s.translate_on = 1;
  apply(s, Vietnamese);
  assert(s.translate == 0 && s.speak && s.subtitles);
  apply(s, Both);
  assert(s.translate == 1);
  // Off and on again restores the choice.
  apply(s, Voice);
  apply(s, Off);
  assert(current(s) == Off);
  turn_on(s);
  assert(current(s) == Voice);
  // Nothing left to do counts as off, and switching on always does something.
  s.speak = s.subtitles = false;
  assert(current(s) == Off);
  turn_on(s);
  assert(current(s) == Both);
  s.translate = 0;
  s.speak = false;
  assert(current(s) == Off);
}

int main() {
  assert(tm_saved::is_logo("REMASTERED") && tm_saved::is_logo("REMASIERED"));
  for (const char* line : {"RUN", "HURRY!", "Hello", "WAIT...", "GET DOWN", "", "STOP."}) assert(!tm_saved::is_logo(line));
  assert(!tm_saved::worth_keeping("REMASTERED", "ĐƯỢC THỂ"));
  test_keys();
  test_store();
  test_files();
  test_modes();
  puts("PASS saved lines: keys, junk filter, oldest-first limit, old files, safe replace, play modes");
}
