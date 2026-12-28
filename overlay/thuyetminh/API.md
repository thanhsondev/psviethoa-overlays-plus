# Thuyết Minh service API (port 8390)

Engine chạy hoàn toàn trên PS5. OCR, bộ câu, cache và OPUS-MT đều nằm trong `/data/thuyetminh`. Engine không gọi dịch vụ Internet.

The engine binds to loopback. The web interface proxies the narration requests.
Coordinates use the 1920×1080 game frame.

## Live image
- `GET /stream.mjpg?s=2&fps=15&q=70` — MJPEG (multipart/x-mixed-replace),
  grayscale, downscale `s` (1..4), `fps` 1..30, JPEG quality `q`.
  Optional crop: `x,y,w,h`.
- `GET /frame.jpg?s=1&q=85` — one JPEG; same crop params.

## State
`GET /api/tm/state` →
```json
{"ok":true,"version":"1.0.0-beta.3","enabled":true,"debug_frames":true,
 "play_mode":"both","stage":"ready","settings_saved":true,"editing":false,"title":"PPSA01234","profile":"PPSA01234",
 "capture":{"ok":true,"status":"..."},
 "ocr":{"ready":true,"status":"...","det_ms":21.0,"rec_ms":55.8},
 "tts":{"ready":false,"status":"...","start_ms":-1,"overflow":0},
 "translate":{"local_only":true,"mode":2,"ai_on":true,"tr_style":0,"saved_age_ms":-1,"save_failed":false,"local_model_loaded":false,"local_model_exists":true,"local_model_failed":false,"local_model_status":"...","hits_local":0,"errors_local":0},
 "settings":{"voice":"","speed":1.0,"volume":100,"min_conf":0.68,
             "stable_ms":60,"hz":30,"sub_bg":100},
 "voices":[{"id":"...","name":"..."}],
 "regions":[{"id":0,"name":"Phụ đề chính","x":320,"y":860,"w":1280,"h":140,
             "on":true,"text":"last text read","conf":0.98,"age_ms":1200}],
 "log":[{"ago_ms":1200,"region":0,"text":"...","conf":0.98}]}
```
`log` is newest first, at most 30 entries.

- `play_mode` is the one choice shown to the user: `off`, `both` (subtitles and
  voice), `subs`, `voice` or `vi` (the game is Vietnamese already, only read it).
- `stage` says what is going on: `install` (new translation data after an update),
  `start`, `no_ocr`, `off`, `pack` (ready-made lines are loading), `no_ai`, `home`
  (no game), `wait`, `ai` and `voice` (models are loading) or `ready`.
- `settings_saved` is false when `config.ini` could not be written.
- `translate.saved_age_ms` is the time since a machine translation was last saved,
  -1 before the first one. `save_failed` reports a full or read-only disk.
- `tts.start_ms` measures time from enqueueing speech to the player taking
  the first chunk. It includes synthesis and waiting behind earlier audio.
  It excludes capture, OCR, translation and device output. Initial value is -1.
- `tts.ready` means the voices are listed. Models load on first use, one engine at
  a time; `enabled:false` or `tts_enabled:false` frees them.
- `tts.overflow` counts rejected translation and speech jobs since startup.
  Each text queue holds up to 32 pending jobs. One PCM chunk can wait ahead.
- `speed` ranges from 0.5 to 2.5. Live speech at 1× or above may catch up by
  12% or 25% within that range. Preview and slower settings keep their rate.
- `hz` is the screen sampling rate. The base console never exceeds 15 per second.
  After a changed picture, the next OCR pass waits at least twice the average pass
  time (100 to 450 ms), so the game keeps its CPU time.
- `stable_ms` ranges from 0 to 350. High-confidence complete sentences may
  pass immediately. Uncertain OCR waits at least 250 ms unless displaced.
- OCR runs only while a game is open (`title` is not empty). It starts 5 seconds after
  the launch, once the capture buffer delivers new pictures, so the last picture of
  the previous game is never read. `POST /api/tm/ocr` is not affected.
- Closing the game frees the voice and translation models. The next game loads them
  again before its first line.
- A line of four or more words is spoken once while it keeps coming back within
  20 seconds. Shorter replies are always spoken. Names, buttons and settings (one word,
  all capitals or Title Case without a full stop) and every row of an open menu are
  translated but not spoken.

## Changes (POST bodies are JSON; Content-Type may be text/plain)
- `POST /api/tm/config` — partial update of
  `{"play_mode","ai_on","enabled","tts_enabled","sub_enabled","debug_frames","skip_speaker",
    "voice","voice_step","speed","volume","min_conf","stable_ms","hz","tr_mode","tr_style",
    "extra_prompt","sub_cover","sub_show_src","sub_size","sub_bg","sub_y","sub_color",
    "sub_match","menu_tr"}`
  → `{"ok":true,"saved":true,"play_mode":"both"}`. Send only the fields that change;
  everything else keeps its value. `saved` is false when the change works now but
  could not be written to disk. `voice_step` (1 or -1) picks the next or previous
  voice. `sub_match` shows the subtitle in the place, colours and size of the original;
  `sub_cover`, `sub_bg`, `sub_size` and `sub_color` then have no effect. `menu_tr`
  translates every text of the game's menus in its place (off by default).
  `sub_bg` is the black background from 0 to 100 percent. `volume` is 0–300. Every voice is brought to one loudness
  first. Above 100 peaks are rounded off instead of clipping.
- `GET /api/tm/saved` lists the saved machine translations →
  `{"ok":true,"active_id":"..","active_lines":25,"lines":65,"games":[{"id","name","lines"}]}`
- `POST /api/tm/saved/clear` — `{"all":false}` deletes the saved lines of the active
  game, `{"all":true}` those of every game → `{"ok":true,"removed":25}`. Ready-made
  packs are never touched.
- `POST /api/tm/regions` — `{"regions":[{"name","x","y","w","h","on"}]}`
  replaces the list of the current profile (max 8) → `{"ok":true}`
- `POST /api/tm/ocr` — `{"x","y","w","h"}` runs OCR now →
  `{"ok":true,"lines":[{"box":[x0,y0,x1,y1],"text":"...","conf":0.97}],
    "text":"joined text","det_ms":..,"rec_ms":..}`
- `POST /api/tm/edit` — `{"on":true|false}` asks the on-TV editor (overlay
  inside SceShellUI) to open/close → `{"ok":true}`
- `tr_mode` nhận `0` cho game đã có tiếng Việt, `1` cho bộ câu/cache và `2` cho bộ câu/cache cộng OPUS-MT cục bộ.
- `tr_style` nhận `0` tự nhiên, `1` cha/con, `2` ta/ngươi hoặc `3` tôi/bạn. `extra_prompt` nhận các cặp thay từ như `kiếm=thanh gươm;vàng=kim tệ`.
- `POST /api/tm/speak` — `{"text":"...","voice":"...","speed":1.25,"volume":80}` previews
  speech, overriding optional settings for this request only → `{"ok":true}` or `{"ok":false,"msg":"..."}`
- `POST /api/tm/stop` cancels pending speech including translations in flight.
- `POST /api/tm/clearlog` → `{"ok":true}`

## Loopback text API for the SceShellUI overlay (no JSON parsing there)
`GET /api/tm/overlay.txt` →
```
v1
enabled=1
debug=1
editing=0
region=<id>|<on>|<x>|<y>|<w>|<h>|<name>|<last text>
notice=<seq>|<code>|<ready-made lines>|<saved lines>|<game>
...
```
- `screen=<seq>` changes with the texts of `GET /api/tm/screen.txt`, one per line:
  `item=<place>|<text>`. `<place>` says where and how the original was written, in pixels
  of a 1920x1080 screen. Values marked * are in tenths of a pixel:
  `<x>|<y>|<w>|<h>|<anchor*>|<base*>|<pitch*>|<rows>|<extra>|<width>|<room>|<align>|<size*>|<weight>|<rim*>|<text colour>|<background>`
  - `x`, `y`, `w`, `h`: the patch that hides the original.
  - `anchor`: left edge, middle or right edge of the text, for `align` 0, 1 or 2.
  - `base`: base line of the first row. `pitch`: distance between rows. `rows`: rows of
    the original. `extra`: further rows that fit below it.
  - `width`: width of the original. `room`: widest text that touches no neighbour.
  - `size`: font size that gives capitals of the measured height, or less where the
    translation needs more room; the rows of one list share it. `weight`: 0 to 2, thin
    to bold, one value for the whole game. `rim`: thickness of the outline, 0 for none.
  - Colours are RRGGBB. `background` holds up to ten colours from left to right,
    separated by commas. After a semicolon come those of the lower half, if it differs.

  A text that cannot be measured, or whose translation would be too small to read, is
  left out, and the game's own stays visible. A text
  leaves the list as soon as the game changes it. The screen is only read while the
  picture rests, and dialogue goes first. `state.screen` holds the number of texts and the last
  search and reading time in ms.
- `sub_look=<id>|<rows>|<place>` comes with `sub_match` and tells where the original of
  the subtitle stands. Instead of a place: nothing while the original is not visible,
  `?` when nobody has looked yet, `-` when it cannot be measured.
- `notice` stays for 8 seconds. The overlay shows a card when `seq` changes. Codes:
  `loading`, `ready`, `ready_vi`, `no_ai`, `no_ocr`, `ai_off` (the AI is off and the
  game has no ready-made lines, so new lines stay as they are).
- `GET /api/tm/menu` → the settings and the status for the TV menu, one `key=value`
  per line after `v1`. Readers skip keys they do not know.
- `POST /api/tm/overlay/region` body `id|x|y|w|h` — move/resize one region
  (the on-TV editor sends this when the user presses X/Done).
- `POST /api/tm/overlay/add` body `x|y|w|h|name` — add a region.
- `POST /api/tm/overlay/del` body `id`.
- `POST /api/tm/overlay/edit` body `0|1` — editor closed/opened.

A region is where reading starts. Lines that stick out of it are read whole, up to 170
pixels above, 110 below and to the sides of the screen. For a game without its own
profile the region moves to where the subtitles are; such a region is followed by
`auto=1` in the profile until somebody moves it.

Persistence: `/data/thuyetminh/config.ini` (global settings),
`/data/thuyetminh/profiles/<TITLEID or default>.ini` (regions) and
`/data/thuyetminh/cache/<game>.tsv` (saved machine translations, at most 8192 per
game, oldest dropped first). Files are replaced in one step, so a power cut leaves
the old or the new one. `cache/version.txt` remembers which data was checked last.
Models: `/data/thuyetminh/models/ocr/{det.ort,rec.ort}`,
voices/TTS: `/data/thuyetminh/models/tts/...`.
