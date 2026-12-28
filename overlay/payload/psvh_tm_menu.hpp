/* What the TV menu knows about translation and narration, and the words it uses
 * for it. No widgets and no network here, so it is tested on the PC.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace tm_menu {

enum Mode { MODE_OFF, MODE_BOTH, MODE_SUBS, MODE_VOICE, MODE_VI, MODES };
constexpr const char* mode_ids[MODES] = {"off", "both", "subs", "voice", "vi"};

struct Text { const char *vi, *en; };
constexpr Text mode_names[MODES] = {
    {"Tắt", "Off"},
    {"Dịch và đọc", "Translate + read"},
    {"Chỉ phụ đề", "Subtitles only"},
    {"Chỉ giọng đọc", "Voice only"},
    {"Game có sẵn tiếng Việt", "Vietnamese game"},
};
constexpr Text mode_help[MODES] = {
    {"Dịch và đọc đang tắt, bộ nhớ trả hết cho game.", "Translation and voice are off. The game gets all the memory."},
    {"Hiện phụ đề tiếng Việt và đọc thành tiếng.", "Shows Vietnamese subtitles and reads them aloud."},
    {"Hiện phụ đề tiếng Việt, không đọc.", "Shows Vietnamese subtitles, no voice."},
    {"Đọc bản dịch thành tiếng, không hiện phụ đề.", "Reads the translation aloud, no subtitles."},
    {"Game đã có phụ đề tiếng Việt: chỉ đọc thành tiếng.", "The game has Vietnamese subtitles: only read them."},
};
// ← → walk through this order; Off is last so it is never passed by accident.
constexpr Mode mode_order[MODES] = {MODE_BOTH, MODE_SUBS, MODE_VOICE, MODE_VI, MODE_OFF};

inline Mode step(Mode mode, int delta) {
    int at = 0;
    for (int i = 0; i < MODES; ++i) if (mode_order[i] == mode) at = i;
    return mode_order[(at + (delta < 0 ? MODES - 1 : 1)) % MODES];
}

constexpr int max_volume = 300;   // same limit as tm_voice::max_volume

struct State {
    bool answers;        // the engine replied to the last question
    bool wanted;         // the service is switched on
    bool crashed;        // off because the console went down during the last run
    Mode mode;
    bool ai, sub_cover, sub_src, names, frame;
    bool sub_match, menu_tr;   // subtitles in the look of the game; menus are translated too
    int style, sub_size, sub_bg, volume, speed;
    int voice_at, voices;
    char voice[48];
    char stage[12];
    int lines, saved, saved_age;
    int quiet;           // questions in a row without an answer, about one a second
    bool save_failed, settings_saved;
};
constexpr State start = {false, true, false, MODE_BOTH, true, false, false, false, false, false, false,
                         0, 32, 100, 100, 100, 0, 0, "", "start", 0, 0, -1, 0, false, true};

/* Reads GET /api/tm/menu. Unknown lines are left for newer versions. */
inline bool parse(const char* text, State& out) {
    if (!text || strncmp(text, "v1\n", 3)) return false;
    auto clamp = [](int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; };
    for (const char* line = text; line && *line;) {
        const char* end = strchr(line, '\n');
        const size_t n = end ? (size_t)(end - line) : strlen(line);
        char b[192];
        const size_t len = n < sizeof(b) - 1 ? n : sizeof(b) - 1;
        memcpy(b, line, len);
        b[len] = '\0';
        line = end ? end + 1 : nullptr;
        char* v = strchr(b, '=');
        if (!v) continue;
        *v++ = '\0';
        const int num = atoi(v);
        auto is = [&](const char* key) { return !strcmp(b, key); };
        if (is("mode")) {
            for (int i = 0; i < MODES; ++i) if (!strcmp(v, mode_ids[i])) out.mode = (Mode)i;
        } else if (is("ai")) out.ai = num != 0;
        else if (is("style")) out.style = clamp(num, 0, 3);
        else if (is("sub_cover")) out.sub_cover = num != 0;
        else if (is("sub_src")) out.sub_src = num != 0;
        else if (is("sub_match")) out.sub_match = num != 0;
        else if (is("menu_tr")) out.menu_tr = num != 0;
        else if (is("sub_size")) out.sub_size = clamp(num, 18, 58);
        else if (is("sub_bg")) out.sub_bg = clamp(num, 0, 100);
        else if (is("volume")) out.volume = clamp(num, 0, max_volume);
        else if (is("speed")) out.speed = clamp(num, 50, 250);
        else if (is("names")) out.names = num != 0;
        else if (is("frame")) out.frame = num != 0;
        else if (is("stage")) snprintf(out.stage, sizeof(out.stage), "%s", v);
        else if (is("lines")) out.lines = num;
        else if (is("settings_saved")) out.settings_saved = num != 0;
        else if (is("saved")) {
            int failed = 0;
            sscanf(v, "%d|%d|%d", &out.saved, &out.saved_age, &failed);
            out.save_failed = failed != 0;
        } else if (is("voice")) {
            char* total = strchr(v, '|');
            char* name = total ? strchr(total + 1, '|') : nullptr;
            out.voice_at = num;
            out.voices = total ? atoi(total + 1) : 0;
            snprintf(out.voice, sizeof(out.voice), "%s", name ? name + 1 : "");
        }
    }
    return true;
}

/* Where subtitles go is one choice of three. */
enum Place { PLACE_BOTTOM, PLACE_COVER, PLACE_MATCH, PLACES };
constexpr Text place_names[PLACES] = {
    {"Cuối màn hình", "Bottom of screen"},
    {"Đè lên chữ gốc", "Over the original"},
    {"Như chữ của game", "Like the game"},
};
constexpr const char* place_fields[PLACES] = {
    "\"sub_match\":false,\"sub_cover\":false",
    "\"sub_match\":false,\"sub_cover\":true",
    "\"sub_match\":true",
};
inline Place place(const State& s) { return s.sub_match ? PLACE_MATCH : s.sub_cover ? PLACE_COVER : PLACE_BOTTOM; }

/* 629280 -> "629.280" (Vietnamese) or "629,280" (English). */
inline const char* count_text(int value, bool vi, char (&out)[16]) {
    char digits[12];
    const int n = snprintf(digits, sizeof(digits), "%d", value < 0 ? 0 : value);
    int o = 0;
    for (int i = 0; i < n; ++i) {
        if (i && (n - i) % 3 == 0) out[o++] = vi ? '.' : ',';
        out[o++] = digits[i];
    }
    out[o] = '\0';
    return out;
}

/* One line about what is going on right now, in plain words. */
inline void stage_text(const State& s, bool vi, char* out, size_t size) {
    auto say = [&](const char* a, const char* b) { snprintf(out, size, "%s", vi ? a : b); };
    auto at = [&](const char* id) { return !strcmp(s.stage, id); };
    char lines[16], saved[16];
    count_text(s.lines, vi, lines);
    count_text(s.saved, vi, saved);
    if (!s.wanted && s.crashed)
        return say("Lần trước PS5 tắt đột ngột. Bấm ← → để bật lại.", "The PS5 went down last time. ← → switches on.");
    if (!s.wanted) return say("Bấm ← → để chọn chế độ khác.", "Press ← → to choose another mode.");
    if (!s.answers && s.quiet > 20)
        return say("Dịch vụ không trả lời. Chọn Tắt, đợi rồi bật lại.", "No answer. Choose Off, wait, then switch on again.");
    if (!s.answers || at("start"))
        return say("Đang khởi động, chờ vài giây…", "Starting, a few seconds…");
    if (at("install"))
        return say("Đang cài dữ liệu dịch mới, không cần mạng…", "Installing new translation data, no network needed…");
    if (at("no_ocr"))
        return say("Thiếu tệp đọc chữ. Chép lại thư mục models/ocr.", "Text reader missing. Copy models/ocr again.");
    if (at("off")) return say("Bấm ← → để chọn chế độ khác.", "Press ← → to choose another mode.");
    if (at("pack")) return say("Đang nạp câu dịch sẵn của game…", "Loading ready-made lines for this game…");
    if (at("no_ai"))
        return say("Tệp AI thiếu hoặc hỏng. Chép lại thư mục models/mt.", "AI file missing or damaged. Copy models/mt again.");
    if (at("home")) return say("Vào game để bắt đầu.", "Start a game to begin.");
    if (at("wait")) return say("Đang chờ game vào cảnh…", "Waiting for the game to show a scene…");
    if (at("ai")) return say("Đang nạp AI dịch…", "Loading the AI translator…");
    if (at("voice")) return say("Đang nạp giọng đọc…", "Loading the voice…");
    if (s.save_failed)
        return say("Không lưu được câu mới. Kiểm tra dung lượng PS5.", "New lines cannot be saved. Check free space.");
    if (s.mode == MODE_VI) return say("Sẵn sàng đọc.", "Ready to read.");
    if (s.saved_age >= 0 && s.saved_age < 4000)
        snprintf(out, size, vi ? "Vừa lưu câu mới. Đã lưu %s câu." : "Saved a new line. %s lines saved.", saved);
    else if (s.lines)
        snprintf(out, size, vi ? "Sẵn sàng: %s câu có sẵn, %s câu đã lưu." : "Ready: %s built-in lines, %s saved.", lines, saved);
    else if (s.ai)
        snprintf(out, size, vi ? "Sẵn sàng: AI dịch trên PS5, %s câu đã lưu." : "Ready: on-device AI, %s lines saved.", saved);
    else
        say("Game này chưa có câu dịch sẵn. Hãy bật AI dịch.", "No built-in lines for this game. Turn the AI on.");
}

/* Short messages the engine asks the TV to show. False = nothing to say. */
struct Card { char title[64], text[96]; };
inline bool notice_text(const char* code, int packs, int saved, bool vi, Card& c) {
    auto say = [&](const char* tv, const char* te, const char* a, const char* b) {
        snprintf(c.title, sizeof(c.title), "%s", vi ? tv : te);
        snprintf(c.text, sizeof(c.text), "%s", vi ? a : b);
        return true;
    };
    auto is = [&](const char* id) { return !strcmp(code, id); };
    char lines[16], kept[16];
    count_text(packs, vi, lines);
    count_text(saved, vi, kept);
    if (is("no_ai"))
        return say("Tệp AI dịch thiếu hoặc hỏng", "AI file missing or damaged", "Chép lại thư mục models/mt vào PS5", "Copy the models/mt folder again");
    if (is("no_ocr"))
        return say("Thiếu tệp đọc chữ", "Text reader missing", "Chép lại thư mục models/ocr vào PS5", "Copy the models/ocr folder again");
    if (is("loading"))
        return say("Đang nạp bộ dịch", "Loading the translator", "Phụ đề sẽ có khi vào cảnh game", "Subtitles start with the first scene");
    if (is("ai_off"))
        return say("AI dịch đang tắt", "The AI translator is off", "Bật AI dịch trong menu để dịch game này", "Turn it on in the menu for this game");
    if (is("ready_vi"))
        return say("Đã sẵn sàng đọc", "Ready to read", "Đọc phụ đề tiếng Việt của game", "Reads the game's Vietnamese subtitles");
    if (is("ready")) {
        say("Đã sẵn sàng dịch", "Ready to translate", "", "");
        if (packs) snprintf(c.text, sizeof(c.text), vi ? "%s câu có sẵn, %s câu đã lưu"
                                                       : "%s built-in lines, %s saved", lines, kept);
        else snprintf(c.text, sizeof(c.text), vi ? "AI dịch trên PS5, %s câu đã lưu"
                                                 : "On-device AI, %s lines saved", kept);
        return true;
    }
    return false;
}

}  // namespace tm_menu
