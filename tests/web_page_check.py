"""Drives the real web page in a browser against a pretend PS5.

Needs Playwright and Edge or Chrome, so tests/run_local.py does not run it:
    python -X utf8 tests/web_page_check.py [screenshot folder]
"""
import json
import re
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from playwright.sync_api import sync_playwright

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "overlay/payload/web_server.cpp").read_text(encoding="utf8")
PAGE = "".join(re.findall(r'R"rawhtml\((.*?)\)rawhtml"', source, re.DOTALL))


VOICES = [dict(id=i, name=n, gender=g, desc=d) for i, n, g, d in (
    ("kokoro:ducduy", "Đức Duy", "male", "Miền Bắc · Nam tự nhiên chuẩn studio, 24 kHz (~0,2s)"),
    ("trada:nam-mien-nam", "Minh Nam (Miền Nam)", "male", "Miền Nam · Nam tự nhiên 24 kHz siêu tốc (~0,1s)"),
    ("trada:yen-nhi-mien-nam", "Yến Nhi (Miền Nam)", "female", "Miền Nam · Nữ nhẹ nhàng 24 kHz siêu tốc (~0,1s)"),
    ("trada:tra-da-nu", "Trà Đá · Nữ", "female", "Trà Đá · Nữ sáng rõ ràng 24 kHz (~0,1s)"),
    ("piper:hatde", "Hạt Dẻ", "female", "Miền Bắc · Nữ ấm áp (~0,3–1,5s khi chơi)"),
    ("piper:yennhi", "Yến Nhi (Miền Nam)", "female", "Miền Nam · Nữ nhẹ nhàng (~0,3–1,5s khi chơi)"),
    ("Mai Anh", "Mai Anh — Nữ · Bắc · Phong cách tin tức", "female", "Miền Bắc · Nữ · VieNeu, giọng nặng: trễ 1–5 giây khi chơi game"))]


class Console:
    """The answers of the overlay, the loader and the engine."""
    def __init__(self):
        self.on = True
        self.crashed = False
        self.missing = []
        self.saves = True
        self.starting = 0
        self.posts = []
        self.lines = {"gta6": 25, "gow": 40}
        self.s = dict(play_mode="both", ai_on=True, tr_style=0, extra_prompt="", debug_frames=False,
                      skip_speaker=True, sub_cover=False, sub_show_src=False, sub_size=32, sub_bg=100,
                      sub_y=928, sub_match=False, menu_tr=False, sub_color="#FFFFFF", voice="trada:tra-da-nu", speed=1.0, volume=100,
                      min_conf=.68, stable_ms=60)

    def state(self):
        s = self.s
        keep = ("skip_speaker", "sub_cover", "sub_show_src", "sub_size", "sub_bg", "sub_y", "sub_match", "menu_tr", "sub_color",
                "voice", "speed", "volume", "min_conf", "stable_ms")
        return dict(ok=True, version="test", hw="PS5", title="PPSA00001", profile="gta6", enabled=True,
                    debug_frames=s["debug_frames"], play_mode=s["play_mode"], stage="ready",
                    settings_saved=self.saves, settings={k: s[k] for k in keep},
                    voices=VOICES,
                    regions=[], log=[dict(region=0, text="Đi thôi.", src="Let's go.", engine="opus_mt", ago_ms=900)],
                    translate=dict(catalog_games=223, viethoa_lines=629280, cache_lines=self.lines.get("gta6", 0),
                                   hits_viethoa=3, hits_cache=2, hits_local=5, local_only=True,
                                   local_model_exists=True, local_model_loaded=True, active_id="gta6",
                                   active_name="GTA VI", mode=2, ai_on=s["ai_on"], tr_style=s["tr_style"],
                                   extra_prompt=s["extra_prompt"], saved_age_ms=-1, save_failed=False))


ps5 = Console()


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a): pass

    def send(self, body, code=200, kind="application/json"):
        data = body.encode() if isinstance(body, str) else json.dumps(body).encode()
        self.send_response(code)
        self.send_header("Content-Type", kind + "; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        try: self.wfile.write(data)
        except OSError: pass

    def engine(self): return ps5.on and time.time() > ps5.starting

    def do_GET(self):
        path = self.path.split("?")[0]
        if path == "/": return self.send(PAGE, kind="text/html")
        if path == "/api/config": return self.send({}, 503)   # the page keeps its built-in defaults
        if path == "/api/tm/service": return self.send(dict(ok=not ps5.missing, mode=ps5.on, running=ps5.on, crashed=ps5.crashed, missing=ps5.missing))
        if path == "/api/tm/profiles": return self.send(dict(games=[dict(id="gta6", name="GTA VI", viethoa=629280)]))
        if path.startswith("/api/tm/") and not self.engine():
            return self.send(dict(ok=False, msg="off"), 503)
        if path == "/api/tm/state": return self.send(ps5.state())
        if path == "/api/tm/saved":
            return self.send(dict(ok=True, active_id="gta6", active_lines=ps5.lines.get("gta6", 0),
                                  lines=sum(ps5.lines.values()),
                                  games=[dict(id=k, name=k, lines=v) for k, v in ps5.lines.items()]))
        self.send({}, 200 if path.startswith("/api/") else 404)

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers.get("Content-Length") or 0)) or b"{}")
        ps5.posts.append((self.path, body))
        if self.path == "/api/tm/service":
            if body["enabled"] and not ps5.on: ps5.starting = time.time() + 1.5
            ps5.on = body["enabled"]
            return self.send(dict(ok=True, mode=ps5.on, running=ps5.on))
        if self.path.startswith("/api/tm/") and not self.engine():
            return self.send(dict(ok=False, msg="off"), 503)
        if self.path == "/api/tm/config":
            ps5.s.update(body)
            return self.send(dict(ok=True, saved=ps5.saves, play_mode=ps5.s["play_mode"]))
        if self.path == "/api/tm/saved/clear":
            gone = sum(ps5.lines.values()) if body["all"] else ps5.lines.pop("gta6", 0)
            if body["all"]: ps5.lines = {}
            return self.send(dict(ok=True, removed=gone))
        self.send(dict(ok=True))


def configs(): return [b for p, b in ps5.posts if p == "/api/tm/config"]


def main():
    shots = Path(sys.argv[1]) if len(sys.argv) > 1 else None
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = f"http://127.0.0.1:{server.server_port}/#translate"
    with sync_playwright() as p:
        browser = None
        for channel in ("msedge", "chrome"):
            try: browser = p.chromium.launch(channel=channel); break
            except Exception: pass
        if not browser: raise SystemExit("Edge or Chrome is needed")
        page = browser.new_page(viewport=dict(width=390, height=844), device_scale_factor=2)
        errors = []
        page.on("pageerror", lambda e: errors.append(str(e)))
        page.on("dialog", lambda d: d.accept())
        page.goto(url)
        tr = page.locator('.tabpane[data-tab="translate"]')
        stage = tr.locator(".tm-stage-text")

        def wait(what, test, seconds=8):
            end = time.time() + seconds
            while not test():
                if time.time() > end: raise AssertionError(f"{what}; page says: {stage.inner_text()!r}, posts {ps5.posts[-4:]}")
                page.wait_for_timeout(50)

        def mode(): return tr.locator(".tm-preset-card.on").get_attribute("data-pm") if tr.locator(".tm-preset-card.on").count() else None

        wait("shows the mode", lambda: mode() == "both")
        wait("says it is ready", lambda: "629.280 câu có sẵn, 25 câu đã lưu" in stage.inner_text())
        wait("counts saved lines", lambda: "Game này: 25 câu. Tất cả: 65 câu của 2 game." in tr.inner_text())
        assert tr.locator(".tm-preset-card").count() == 5
        assert not configs(), "opening the page must not change settings"
        def shoot(name):
            if not shots: return
            page.wait_for_timeout(600)   # the page fades in
            page.screenshot(path=str(shots / name), full_page=True, style="[class*=toast]{visibility:hidden!important}")

        shoot("web_translate.png")
        width = page.evaluate("[document.documentElement.scrollWidth, innerWidth]")
        assert width[0] <= width[1], f"page is wider than the phone: {width}"
        assert page.locator(".action-bar").is_hidden(), "this page saves by itself"
        assert all(c.locator("span").is_visible() for c in tr.locator(".tm-preset-card").all()), "every mode is explained"
        assert page.locator("#tmExtraPrompt").bounding_box()["height"] < 60
        print("PASS page opens, shows mode, status and saved lines, fits a phone")

        # One control, one field, even when the PS5 was changed elsewhere meanwhile.
        ps5.s["volume"] = 300
        tr.locator("label:has(#tmSubCover)").click()
        wait("sends the switch", lambda: configs() == [{"sub_cover": True}])
        page.evaluate("""() => { for (const v of [80, 60, 40]) { const e = document.getElementById('tmSubBg');
            e.value = v; e.dispatchEvent(new Event('input', {bubbles: true})); } }""")
        wait("sends the slider once", lambda: configs()[1:] == [{"sub_bg": 40}])
        for box, field in (("tmMenuTr", "menu_tr"), ("tmSubMatch", "sub_match")):
            tr.locator(f"label:has(#{box})").click()
            wait("sends " + field, lambda: configs()[-1] == {field: True})
        assert ps5.s["volume"] == 300
        print("PASS a control sends only its own setting")

        tr.locator('[data-pm="voice"]').click()
        wait("changes the mode", lambda: ps5.s["play_mode"] == "voice" and mode() == "voice")
        tr.locator('[data-pm="off"]').click()
        wait("switches off", lambda: not ps5.on and mode() == "off" and "Đang tắt." in stage.inner_text())
        assert ps5.s["play_mode"] == "voice", "Off must not overwrite the last mode"
        ps5.crashed = True
        wait("says why it is off after a panic", lambda: "tắt đột ngột" in stage.inner_text())
        ps5.crashed = False
        ps5.missing = [dict(file="models/ocr/rec.ort", need=True, partly=True)]
        wait("names a file that was cut off", lambda: "models/ocr/rec.ort" in stage.inner_text())
        ps5.missing = []
        wait("is plainly off again", lambda: "Đang tắt." in stage.inner_text())
        wait("explains saved lines while off", lambda: "Bật một chế độ" in page.locator("#tmSavedText").inner_text())
        assert page.locator("#tmSavedClearAll").is_disabled()
        n = len(configs())
        tr.locator("label:has(#tmSubCover)").click()
        page.wait_for_timeout(600)
        assert len(configs()) == n, "nothing can be saved while off"
        tr.locator('[data-pm="subs"]').click()
        wait("starts again and applies the mode", lambda: ps5.on and ps5.s["play_mode"] == "subs" and mode() == "subs", 15)
        wait("is ready again", lambda: "Sẵn sàng" in stage.inner_text())
        print("PASS modes, off and on again with a slow start")

        page.locator("#tmSavedClear").click()
        wait("clears this game", lambda: "gta6" not in ps5.lines and "Game này: 0 câu. Tất cả: 40 câu" in page.locator("#tmSavedText").inner_text())
        page.locator("#tmSavedClearAll").click()
        wait("clears everything", lambda: not ps5.lines and "Chưa có câu nào." in page.locator("#tmSavedText").inner_text())
        assert page.locator("#tmSavedClear").is_disabled()
        print("PASS saved lines are deleted for one game and for all")

        ps5.saves = False
        tr.locator("label:has(#tmSubShowSrc)").click()
        wait("reports a failed save", lambda: "không lưu được" in page.locator("body").inner_text())
        ps5.saves = True
        print("PASS a failed save is reported")

        page.evaluate("location.hash = '#tm'")
        page.wait_for_timeout(300)
        tm = page.locator('.tabpane[data-tab="tm"]')
        if not tm.is_visible(): page.locator('button[data-tab="tm"]').first.click()
        wait("the second page shows the same mode", lambda: tm.locator(".tm-preset-card.on").get_attribute("data-pm") == "subs")
        shoot("web_narration.png")

        # Voices: cards by group, one press chooses, the small button only plays.
        def cards(): return [c.inner_text() for c in tm.locator(".tm-vcard-name").all()]
        def said(): return [b["voice"] for p, b in ps5.posts if p == "/api/tm/speak"]
        def used(): return tm.locator(".tm-vcard.on").get_attribute("data-vid") if tm.locator(".tm-vcard.on").count() else None
        assert cards() == ["Minh Nam (Miền Nam)", "Yến Nhi (Miền Nam)", "Trà Đá · Nữ"], cards()
        assert used() == "trada:tra-da-nu" and page.locator("#tmVoiceNow").inner_text() == "Trà Đá · Nữ"
        assert page.locator("#tmModelTabs .on").inner_text() == "Trà Đá 24kHz (3)"
        n = len(configs())
        tm.locator('[data-vplay="trada:nam-mien-nam"]').click()
        wait("plays a voice", lambda: said() == ["trada:nam-mien-nam"])
        page.wait_for_timeout(500)
        assert len(configs()) == n and used() == "trada:tra-da-nu", "listening must not choose the voice"
        page.locator("#tmVoiceSearch").fill("yến nhi")
        assert len(cards()) == 2, "a search looks through every group"
        page.locator("#tmVoiceSearch").fill("")
        page.locator('#tmModelTabs [data-m="all"]').click()
        assert len(cards()) == 7
        page.locator('#tmVoiceFilter [data-g="male"]').click()
        assert cards() == ["Đức Duy", "Minh Nam (Miền Nam)"]
        page.locator('#tmVoiceFilter [data-g="all"]').click()
        page.locator('#tmModelTabs [data-m="piper"]').click()
        tm.locator('[data-vid="piper:hatde"] .tm-vcard-name').click()
        wait("chooses a voice", lambda: configs()[-1] == {"voice": "piper:hatde"} and used() == "piper:hatde")
        page.locator("#tmSpeakTest").click()
        wait("plays the chosen voice", lambda: said()[-1] == "piper:hatde")
        ps5.s["voice"] = "piper:yennhi"   # changed with the controller
        page.evaluate("document.activeElement.blur()")
        wait("follows the TV menu", lambda: used() == "piper:yennhi")
        width = page.evaluate("[document.documentElement.scrollWidth, innerWidth]")
        assert width[0] <= width[1], f"page is wider than the phone: {width}"
        shoot("web_voices.png")
        page.set_viewport_size(dict(width=1200, height=900))
        page.locator('#tmModelTabs [data-m="all"]').click()
        shoot("web_voices_pc.png")
        page.set_viewport_size(dict(width=390, height=844))
        print("PASS voices: groups, filter, search, listen and choose")

        page.locator('button[data-tab="system"], button[data-tab="overview"]').first.click()
        assert page.locator(".action-bar").is_visible(), "other pages still need the save button"
        page.locator('button[data-tab="tm"]').first.click()
        page.evaluate("() => { LANG = 'en'; applyI18n(); tmPaintMode(); }")
        assert "What should the PS5 do?" in tm.inner_text() and "Subtitles only" in tm.inner_text()
        print("PASS both pages share the mode, English works")
        assert not errors, errors
        print("PASS no script errors")
        browser.close()


if __name__ == "__main__":
    main()
