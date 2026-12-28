#include "web_server.hpp"
#include "psvh_qr.hpp"
#include "psvh_fan.hpp"
#include "config.hpp"
#include "psvh_pad.hpp"
#include "psvh_cheat_menu.hpp"
#include "psvh_ui.hpp"
#include "../common/log.h"
#include "../common/bootstrap.h"
#include "psvh_lang.h"
#include "psvh_catalog.hpp"
#include <cstdio>

extern PayloadBootstrapArgs g_bargs;
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <unistd.h>

extern "C" {
    long __syscall(long sysno, ...);
}

typedef int (*pthread_create_fn)(void** thread, void* attr, void* (*start_routine)(void*), void* arg);

static volatile bool g_web_running = false;
static volatile int g_actual_web_port = 8386;
volatile bool g_should_unload = false;
static long g_server_fd = -1;
static void* g_web_thread = nullptr;

#define SYS_read        3
#define SYS_write       4
#define SYS_close       6
#define SYS_accept      30
#define SYS_socket      97
#define SYS_connect     98
#define SYS_bind        104
#define SYS_setsockopt  105
#define SYS_listen      106

#define AF_INET         2
#define SOCK_STREAM     1
#define SOL_SOCKET      0xffff
#define SO_REUSEADDR    0x0004
#define SO_SNDTIMEO     0x1005
#define SO_RCVTIMEO     0x1006

struct bsd_sockaddr_in {
    uint8_t  sin_len;
    uint8_t  sin_family;
    uint16_t sin_port;
    uint32_t sin_addr;
    char     sin_zero[8];
};

struct bsd_timeval {
    long tv_sec;
    long tv_usec;
};

// ---------------------------------------------------------------------------
// Embedded HTML/CSS/JS Page
// ---------------------------------------------------------------------------
static const char s_html_page[] = R"rawhtml(<!DOCTYPE html>
<html lang="vi">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<meta name="theme-color" content="#100f20">
<title>PSVietHoa · PS5</title>
<link rel="icon" type="image/png" href="data:image/png;base64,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">
<style>
/* UI design system adapted from unslop by Damir Sokolovsky (@heydamir), CC BY 4.0 */
:root {
  color-scheme: dark;
  --bg-deep: #100f20;
  --bg-main: #0d0c18;
  --bg-card: #19182d;
  --bg-card-hover: #27243c;
  --bg-raised: #302941;
  --border-color: #35324c;
  --border-strong: #57516e;
  --accent: #ff90bd;
  --accent-blue: #ffbf86;
  --accent-glow: #ff90bd;
  --accent-green: #79efcf;
  --danger: #ff757e;
  --text-main: #f9f7ff;
  --text-sec: #d0cbdf;
  --text-dim: #aaa5c2;
  --ease-out: cubic-bezier(.18,.82,.22,1);
  --font-sans: "Segoe UI Variable", "Segoe UI", -apple-system, BlinkMacSystemFont, Roboto, Arial, sans-serif;
  --font-mono: ui-monospace, "SFMono-Regular", Menlo, Consolas, monospace;
}
* { box-sizing: border-box; margin: 0; padding: 0; }
body {
  background-color: var(--bg-main);
  color: var(--text-main);
  font-family: var(--font-sans);
  font-size: 14px;
  line-height: 1.5;
  padding: 20px 16px 40px;
  display: flex;
  justify-content: center;
  -webkit-font-smoothing: antialiased;
}
.container {
  width: 100%;
  max-width: 1280px;
  display: flex;
  flex-direction: column;
  gap: 16px;
}
.header {
  display: flex;
  justify-content: space-between;
  align-items: center;
  flex-wrap: wrap;
  gap: 12px;
  padding-bottom: 16px;
  border-bottom: 1px solid var(--border-color);
}
.title-group h1 {
  font-size: 20px;
  font-weight: 600;
  line-height: 1.2;
  letter-spacing: -0.01em;
  color: var(--text-main);
}
.title-group p {
  color: var(--text-dim);
  font-size: 13px;
  margin-top: 4px;
}
.status-pill {
  display: inline-flex;
  align-items: center;
  gap: 8px;
  background: var(--bg-card);
  border: 1px solid var(--border-color);
  color: var(--text-sec);
  padding: 6px 12px;
  border-radius: 8px;
  font-size: 13px;
  font-weight: 500;
}
.status-dot {
  width: 8px;
  height: 8px;
  background: var(--accent-green);
  border-radius: 50%;
}

/* Top navigation bar — nested radius: 12px bar with 4px padding -> 8px items */
.tabbar {
  display: flex;
  align-items: center;
  gap: 4px;
  background: var(--bg-deep);
  border: 1px solid var(--border-color);
  border-radius: 12px;
  padding: 4px;
}
.tabbar .lr {
  flex: 0 0 auto;
  font: 500 12px/1 var(--font-mono);
  color: var(--text-dim);
  border: 1px solid var(--border-strong);
  border-radius: 6px;
  padding: 6px 8px;
  background: var(--bg-card);
  box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.08);
}
.tabbar button {
  flex: 1 1 auto;
  min-width: 84px;
  height: 36px;
  cursor: pointer;
  background: transparent;
  border: 1px solid transparent;
  color: var(--text-sec);
  padding: 0 12px;
  border-radius: 8px;
  font-family: inherit;
  font-size: 14px;
  font-weight: 500;
  white-space: nowrap;
  transition: background-color 150ms var(--ease-out), color 150ms var(--ease-out), border-color 150ms var(--ease-out);
}
.tabbar button:hover {
  color: var(--text-main);
  background: rgba(255, 255, 255, 0.04);
}
.tabbar button.on {
  background: var(--bg-raised);
  border-color: var(--border-strong);
  color: var(--text-main);
  box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.10);
}

.tabpane { display: none; }
.tabpane.on { display: block; }
.tabpane > .card + .card { margin-top: 16px; }
.tabpane[data-tab="overview"].on { display: flex; flex-direction: column; gap: 16px; }
.ov-col { display: contents; }
.ov-last { order: 1; }
@media (min-width: 1000px) {
  .tabpane[data-tab="overview"].on {
    flex-direction: row;
    align-items: flex-start;
  }
  /* Two real columns. The PS5 browser lets a sticky grid item slide over the
   * cards below it, so nothing inside the page body is pinned. */
  .ov-col { display: flex; flex-direction: column; gap: 16px; flex: 1 1 0; min-width: 0; }
  .ov-col:first-child { flex-grow: 1.05; }
}

.card {
  background: var(--bg-card);
  border: 1px solid var(--border-color);
  border-radius: 12px;
  padding: 20px;
}
.card-header {
  display: flex;
  justify-content: space-between;
  align-items: center;
  margin-bottom: 16px;
  gap: 12px;
}
.card-title {
  font-size: 16px;
  font-weight: 600;
  line-height: 1.3;
  letter-spacing: -0.01em;
  color: var(--text-main);
  display: flex;
  align-items: center;
  gap: 8px;
}

/* Stat cards — shared height, sentence case labels, tabular numbers */
.fan-live {
  display: grid;
  grid-template-columns: repeat(4, minmax(0, 1fr));
  gap: 12px;
  margin-bottom: 16px;
}
@media (max-width: 720px) {
  .fan-live { grid-template-columns: repeat(2, minmax(0, 1fr)); }
}
.fan-live div {
  background: var(--bg-deep);
  border: 1px solid var(--border-color);
  border-radius: 8px;
  padding: 12px 16px;
  display: flex;
  flex-direction: column;
  justify-content: space-between;
  gap: 4px;
}
.fan-live small {
  display: block;
  font-size: 12px;
  font-weight: 400;
  color: var(--text-dim);
}
.fan-live b {
  font-size: 22px;
  font-weight: 500;
  line-height: 1.15;
  color: var(--text-main);
  font-variant-numeric: tabular-nums;
}

/* Cooling semicircular gauge */
.fan-wrap {
  display: flex;
  flex-direction: column;
  align-items: center;
  gap: 8px;
  padding: 8px 0 4px;
}
.fan-gauge { position: relative; width: 240px; height: 128px; }
.fan-gauge svg { width: 240px; height: 128px; display: block; }
.fan-read { position: absolute; left: 0; right: 0; top: 52px; text-align: center; }
.fan-read b {
  display: block;
  font-size: 32px;
  font-weight: 500;
  line-height: 1;
  color: var(--accent);
  font-variant-numeric: tabular-nums;
}
.fan-read span { font-size: 12px; color: var(--text-dim); margin-top: 4px; display: block; }
.fan-now { font-size: 13px; color: var(--text-sec); }
.fan-scale {
  display: flex;
  justify-content: space-between;
  width: 100%;
  font-size: 12px;
  font-weight: 500;
  color: var(--text-dim);
  margin-top: 4px;
}

/* Screen Preview */
.preview-container {
  position: relative;
  width: 100%;
  aspect-ratio: 16 / 9;
  background: var(--bg-deep);
  border: 1px solid var(--border-color);
  border-radius: 8px;
  overflow: hidden;
}
.preview-screen-label {
  position: absolute;
  top: 50%;
  left: 50%;
  transform: translate(-50%, -50%);
  color: rgba(237, 237, 237, 0.08);
  font-size: 24px;
  font-weight: 500;
  letter-spacing: -0.01em;
  pointer-events: none;
}
#layoutSegment, #fontSegment { display:grid; grid-template-columns:repeat(4, minmax(0,1fr)); }
#layoutSegment { grid-template-columns:repeat(5, minmax(0,1fr)); }
#layoutSegment button, #fontSegment button { padding:10px 2px; white-space:normal; }
@media(max-width:540px) {
  #layoutSegment, #fontSegment { grid-template-columns:1fr 1fr; }
}
.hud-live {
  display:flex; align-items:center; justify-content:space-between; gap:12px;
  font-size:14px; font-weight:600; color:#7ceecf; font-variant-numeric:tabular-nums;
  padding:12px 0; line-height:1.5;
}
.preview-container { background:linear-gradient(140deg,#152b44,#101b2d 55%,#0a1220); }
.preview-overlay-bar {
  position:absolute; left:0; top:0; width:1920px; height:1080px;
  transform-origin:top left; white-space:nowrap; pointer-events:none;
  font-variant-numeric:tabular-nums; font-family:Arial,sans-serif;
}
.preview-overlay-bar span { position:absolute; text-shadow:0 1px 3px #000; }
.preview-overlay-bar i { position:absolute; display:block; }

/* Metrics List & Reordering */
.metrics-list { display: flex; flex-direction: column; gap: 8px; }
.metric-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  background: var(--bg-deep);
  border: 1px solid var(--border-color);
  border-radius: 8px;
  padding: 12px 16px;
  transition: background-color 150ms var(--ease-out), border-color 150ms var(--ease-out);
}
.metric-row:hover { background: rgba(255, 255, 255, 0.03); }
.metric-left { display: flex; align-items: center; gap: 12px; }
.order-badge {
  background: var(--bg-raised);
  border: 1px solid var(--border-color);
  color: var(--text-dim);
  font: 500 12px/1 var(--font-mono);
  width: 28px;
  height: 28px;
  border-radius: 6px;
  display: flex;
  align-items: center;
  justify-content: center;
  font-variant-numeric: tabular-nums;
}
.metric-info h4 { font-size: 14px; font-weight: 600; color: var(--text-main); }
.metric-info span { font-size: 13px; color: var(--text-dim); }
.metric-right { display: flex; align-items: center; gap: 12px; }
.btn-reorder {
  background: var(--bg-raised);
  border: 1px solid var(--border-color);
  color: var(--text-sec);
  width: 32px;
  height: 32px;
  border-radius: 6px;
  display: flex;
  align-items: center;
  justify-content: center;
  cursor: pointer;
  font-family: inherit;
  font-size: 12px;
  font-weight: 500;
  transition: background-color 150ms var(--ease-out), color 150ms var(--ease-out), border-color 150ms var(--ease-out);
}
.btn-reorder:hover:not(:disabled) {
  background: var(--text-main);
  border-color: var(--text-main);
  color: var(--bg-deep);
}
.btn-reorder:disabled { opacity: 0.3; cursor: not-allowed; }
.color-input-wrapper { position: relative; display: flex; align-items: center; gap: 8px; }
.swatch {
  width: 32px;
  height: 32px;
  flex: 0 0 auto;
  border-radius: 6px;
  padding: 0;
  cursor: pointer;
  border: 1px solid var(--border-strong);
}
.swatch:hover { border-color: var(--text-main); }
.color-pair { display: flex; align-items: center; gap: 8px; }
.color-pair small { font-size: 12px; color: var(--text-dim); min-width: 32px; text-align: right; }
.color-pair.off .swatch, .color-pair.off .color-hex { opacity: 0.35; }
.metric-row.mrow2 {
  display: grid;
  grid-template-columns: minmax(0, 1fr) auto;
  grid-template-areas: "info ctrl" "colors colors";
  gap: 12px;
  align-items: center;
}
.mrow2 .metric-left { grid-area: info; min-width: 0; }
.mrow2 .metric-info { min-width: 0; }
.mrow2 .metric-info h4 { line-height: 1.25; }
.mrow2 .metric-info span { display: block; line-height: 1.4; }
.mrow2 .metric-ctrl { grid-area: ctrl; display: flex; align-items: center; gap: 8px; }
.mrow2 .metric-colors {
  grid-area: colors;
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 12px 16px;
  padding: 12px 0 0 40px;
  border-top: 1px solid var(--border-color);
}
.lvl-btn {
  min-width: 96px;
  flex: 0 0 auto;
  background: var(--bg-card);
  border: 1px solid var(--border-color);
  color: var(--text-sec);
  border-radius: 6px;
  padding: 0 10px;
  height: 32px;
  font-family: inherit;
  font-size: 12px;
  font-weight: 500;
  cursor: pointer;
  white-space: nowrap;
  transition: background-color 150ms var(--ease-out), color 150ms var(--ease-out), border-color 150ms var(--ease-out);
}
.lvl-btn.on {
  background: var(--bg-raised);
  color: var(--accent);
  border-color: rgba(255, 144, 189, 0.45);
}
.lvl-btn:focus-visible, .lvl-btn:hover { border-color: var(--border-strong); outline: none; }
.color-hex {
  font-family: var(--font-mono);
  font-size: 13px;
  width: 76px;
  height: 32px;
  background: var(--bg-card);
  border: 1px solid var(--border-color);
  color: var(--text-main);
  padding: 4px 8px;
  border-radius: 6px;
  text-transform: uppercase;
}

/* Inputs, Buttons & Cheat Catalog */
.hc-bar { display: flex; gap: 8px; flex-wrap: wrap; align-items: center; margin-bottom: 12px; }
.hc-input {
  flex: 1 1 240px;
  min-height: 36px;
  background: var(--bg-deep);
  border: 1px solid var(--border-color);
  color: var(--text-main);
  border-radius: 8px;
  padding: 8px 12px;
  font-family: inherit;
  font-size: 14px;
  transition: border-color 150ms var(--ease-out);
}
.form-group>.hc-input { flex: none; width: 100%; }
.action-bar[hidden] { display: none; }
.hc-input::placeholder { color: var(--text-dim); }
.hc-input:focus { outline: none; border-color: var(--border-strong); }
.hc-bar .segment-group { flex: 0 0 auto; }
.hc-bar .segment-btn, .hc-bulk-row .segment-btn { white-space: nowrap; }
.hc-btn {
  background: var(--bg-raised);
  border: 1px solid var(--border-color);
  color: var(--text-main);
  border-radius: 8px;
  padding: 8px 14px;
  font-family: inherit;
  font-size: 13px;
  font-weight: 500;
  cursor: pointer;
  min-height: 36px;
  white-space: nowrap;
  box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.06);
  transition: background-color 150ms var(--ease-out), color 150ms var(--ease-out), border-color 150ms var(--ease-out), transform 120ms var(--ease-out);
}
.hc-btn:hover, .hc-btn:focus-visible { border-color: var(--border-strong); background: var(--bg-card-hover); outline: none; }
.hc-btn:active { transform: scale(0.98); }
.hc-btn.primary {
  background: var(--text-main);
  border-color: var(--text-main);
  color: var(--bg-deep);
  font-weight: 600;
  box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.2);
}
.hc-btn.primary:hover { background: #ffffff; border-color: #ffffff; }
.hc-btn:disabled { opacity: 0.45; cursor: default; }

.hc-results { display: flex; flex-direction: column; gap: 8px; }
.hc-game { border: 1px solid var(--border-color); border-radius: 8px; background: var(--bg-deep); }
.hc-game-head {
  display: flex; align-items: center; gap: 12px; padding: 12px; cursor: pointer;
  width: 100%; background: none; border: 0; color: inherit; text-align: left; font: inherit;
}
.hc-game-head:focus-visible { outline: 1px solid var(--border-strong); border-radius: 8px; }
.hc-cover { width: 48px; height: 48px; border-radius: 6px; object-fit: cover; background: var(--bg-raised); flex: 0 0 auto; }
.hc-meta { min-width: 0; flex: 1; }
.hc-title { font-weight: 600; font-size: 14px; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.hc-sub { font-size: 12px; color: var(--text-dim); margin-top: 2px; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; font-variant-numeric: tabular-nums; }
.hc-plat { font-size: 11px; font-weight: 500; padding: 2px 8px; border-radius: 6px; background: var(--bg-raised); color: var(--text-sec); border: 1px solid var(--border-color); }
.hc-plat.ps4 { color: var(--text-dim); }
.hc-run { font-size: 11px; font-weight: 500; padding: 2px 8px; border-radius: 6px; background: rgba(76, 195, 138, 0.12); color: var(--accent-green); border: 1px solid rgba(76, 195, 138, 0.28); }
.hc-detail { border-top: 1px solid var(--border-color); padding: 12px; }
.hc-vers { display: flex; flex-wrap: wrap; gap: 8px; margin-bottom: 12px; }
.hc-vers .hc-btn { min-height: 32px; padding: 4px 10px; }
.hc-vers .hc-btn.on { background: var(--text-main); border-color: var(--text-main); color: var(--bg-deep); }
.hc-file {
  display: grid; grid-template-columns: minmax(0,1fr) auto; gap: 8px 12px; align-items: center;
  padding: 12px; border-radius: 8px; background: var(--bg-card); border: 1px solid var(--border-color); margin-top: 8px;
}
.hc-file .hc-fmt { font: 500 11px/1 var(--font-mono); padding: 3px 6px; border-radius: 4px; background: var(--bg-raised); color: var(--accent); margin-right: 6px; }
.hc-file .hc-issue { font-size: 11px; font-weight: 500; padding: 2px 6px; border-radius: 4px; background: rgba(229, 72, 77, 0.14); color: var(--danger); margin-right: 6px; }
.hc-file .hc-have { font-size: 11px; font-weight: 500; padding: 2px 6px; border-radius: 4px; background: rgba(76, 195, 138, 0.14); color: var(--accent-green); margin-right: 6px; }
.hc-cheats { grid-column: 1 / -1; font-size: 12px; color: var(--text-dim); line-height: 1.5; }
.hc-more { margin-top: 8px; }
.hc-bulk { margin-top: 16px; padding-top: 16px; border-top: 1px solid var(--border-color); }
.hc-bulk-row { display: flex; gap: 12px; flex-wrap: wrap; align-items: center; }
.hc-bulk-row label { display: flex; align-items: center; gap: 8px; font-size: 13px; color: var(--text-sec); }
.hc-prog { height: 8px; border-radius: 4px; background: var(--bg-deep); border: 1px solid var(--border-color); overflow: hidden; margin-top: 12px; }
.hc-prog i { display: block; height: 100%; width: 0; background: var(--accent-green); transition: width 240ms var(--ease-out); }

/* Narration & Region Stage */
.tm-tools { display: flex; gap: 8px; flex-wrap: wrap; margin-left: auto; justify-content: flex-end; }
.tm-tools .hc-btn.dirty { background: var(--accent-green); border-color: var(--accent-green); color: var(--bg-deep); font-weight: 600; }
.tm-hint { font-size: 13px; color: var(--text-dim); margin: -8px 0 12px; }
.tm-stage {
  position: relative; width: 100%; height: 0; padding-top: 56.25%;
  background: var(--bg-deep); border: 1px solid var(--border-color); border-radius: 8px;
  overflow: hidden; touch-action: none; -webkit-user-select: none; user-select: none;
  -webkit-touch-callout: none;
}
.tm-stage img { position: absolute; left: 0; top: 0; width: 100%; height: 100%; display: block; -webkit-user-drag: none; pointer-events: none; }
.tm-msg {
  position: absolute; left: 0; right: 0; top: 50%; transform: translateY(-50%);
  text-align: center; color: var(--text-dim); font-size: 14px; padding: 0 24px;
  pointer-events: none; line-height: 1.5;
}
.tm-layer { position: absolute; left: 0; top: 0; right: 0; bottom: 0; }
.tm-box { position: absolute; border: 2px solid var(--accent-green); background: rgba(76, 195, 138, 0.12); cursor: move; touch-action: none; }
.tm-box.sel { border-color: var(--accent); background: rgba(255, 144, 189, 0.12); }
.tm-box.off { border-style: dashed; border-color: var(--text-dim); background: rgba(133, 133, 139, 0.08); }
.tm-chip {
  position: absolute; left: -2px; bottom: 100%; margin-bottom: 4px; background: var(--bg-deep);
  border: 1px solid var(--border-strong); color: var(--text-main); font: 500 12px/1 var(--font-sans);
  padding: 4px 8px; border-radius: 4px; white-space: nowrap; pointer-events: none;
  max-width: 420px; overflow: hidden; text-overflow: ellipsis;
}
.tm-box.off .tm-chip { color: var(--text-dim); }
.tm-del {
  position: absolute; right: -4px; bottom: 100%; margin-bottom: 4px; width: 24px; height: 24px;
  border-radius: 6px; background: var(--danger); color: #fff; border: 1px solid rgba(0, 0, 0, 0.4);
  padding: 0; font: 600 12px/22px var(--font-sans); text-align: center; cursor: pointer; z-index: 3;
}
.tm-box.top .tm-chip { bottom: auto; top: 6px; left: 6px; margin: 0; }
.tm-box.top .tm-del { bottom: auto; top: 6px; right: 6px; margin: 0; }
.tm-h { position: absolute; width: 12px; height: 12px; background: var(--text-main); border: 2px solid var(--bg-deep); border-radius: 4px; z-index: 2; }
.tm-h:after { content: ""; position: absolute; left: -10px; top: -10px; right: -10px; bottom: -10px; }
.tm-box.off .tm-h { background: var(--text-dim); }
.tm-h.nw { left: -6px; top: -6px; cursor: nwse-resize; }
.tm-h.ne { right: -6px; top: -6px; cursor: nesw-resize; }
.tm-h.sw { left: -6px; bottom: -6px; cursor: nesw-resize; }
.tm-h.se { right: -6px; bottom: -6px; cursor: nwse-resize; }
.tm-h.n, .tm-h.s { left: 50%; margin-left: -6px; width: 12px; height: 8px; cursor: ns-resize; }
.tm-h.n { top: -4px; }
.tm-h.s { bottom: -4px; }
.tm-h.e, .tm-h.w { top: 50%; margin-top: -6px; width: 8px; height: 12px; cursor: ew-resize; }
.tm-h.e { right: -4px; }
.tm-h.w { left: -4px; }

.tm-list { display: flex; flex-direction: column; gap: 8px; margin-top: 16px; }
.tm-row {
  display: grid; grid-template-columns: auto minmax(140px, 1fr) auto auto auto;
  grid-template-areas: "num name on nums try" "last last last last last";
  gap: 8px 12px; align-items: center; background: var(--bg-deep);
  border: 1px solid var(--border-color); border-radius: 8px; padding: 12px;
}
.tm-row.sel { border-color: rgba(255, 144, 189, 0.5); }
.tm-row .order-badge { grid-area: num; }
.tm-row .tm-name { grid-area: name; min-height: 36px; padding: 6px 10px; font-size: 14px; }
.tm-row .switch { grid-area: on; }
.tm-row .tm-nums { grid-area: nums; display: flex; gap: 8px; flex-wrap: wrap; }
.tm-row .tm-try { grid-area: try; min-height: 36px; }
.tm-row .tm-last { grid-area: last; font-size: 13px; color: var(--text-dim); line-height: 1.45; overflow-wrap: anywhere; }
.tm-row .tm-last b { color: var(--text-main); font-weight: 500; }
.tm-nums label { display: flex; align-items: center; gap: 4px; font: 500 11px var(--font-mono); color: var(--text-dim); }
.tm-num {
  width: 68px; background: var(--bg-card); border: 1px solid var(--border-color);
  color: var(--text-main); border-radius: 6px; padding: 6px 8px; font: 13px var(--font-mono);
  font-variant-numeric: tabular-nums;
}
.tm-num:focus, .tm-select:focus { outline: none; border-color: var(--border-strong); }
@media (max-width: 760px) {
  .tm-row {
    grid-template-columns: auto minmax(0, 1fr) auto;
    grid-template-areas: "num name on" "nums nums nums" "try try try" "last last last";
  }
}
.tm-ocr {
  margin-top: 12px; padding: 12px 16px; border-radius: 8px; background: var(--bg-deep);
  border: 1px solid var(--border-color); font-size: 14px; line-height: 1.55;
}
.tm-ocr .tm-ocr-head { font-size: 12px; color: var(--text-dim); margin-bottom: 4px; font-variant-numeric: tabular-nums; }
.tm-ocr .tm-ocr-text { font-size: 15px; color: var(--text-main); margin-bottom: 4px; overflow-wrap: anywhere; }
.tm-ocr .tm-ocr-line { font-size: 13px; color: var(--text-sec); overflow-wrap: anywhere; font-variant-numeric: tabular-nums; }

.tm-switches { display: flex; flex-direction: column; }
.tm-pills { display: flex; flex-wrap: wrap; gap: 8px; align-items: center; }
.tm-pill {
  padding: 6px 12px;
  border-radius: 6px;
  border: 1px solid var(--border-color);
  background: var(--bg-deep);
  color: var(--text-sec);
  font-family: inherit;
  font-size: 13px;
  font-weight: 500;
  cursor: pointer;
  transition: background-color 150ms var(--ease-out), color 150ms var(--ease-out), border-color 150ms var(--ease-out);
}
.tm-pill:hover { background: var(--bg-raised); color: var(--text-main); }
.tm-pill.on {
  background: var(--text-main);
  border-color: var(--text-main);
  color: var(--bg-deep);
  font-weight: 600;
}

.tm-mtabs {
  display: flex; flex-wrap: wrap; gap: 4px; padding: 4px;
  border-radius: 10px; background: var(--bg-deep); border: 1px solid var(--border-color);
  margin-bottom: 12px;
}
.tm-mtab {
  flex: 0 0 auto; padding: 8px 12px; border-radius: 6px; border: 1px solid transparent;
  background: transparent; color: var(--text-sec); font-family: inherit; font-size: 13px; font-weight: 500;
  cursor: pointer; font-variant-numeric: tabular-nums;
  transition: background-color 150ms var(--ease-out), color 150ms var(--ease-out), border-color 150ms var(--ease-out);
}
.tm-mtab:hover { color: var(--text-main); background: rgba(255, 255, 255, 0.04); }
.tm-mtab.on { background: var(--bg-raised); border-color: var(--border-strong); color: var(--text-main); }

.tm-vbar { display: flex; flex-wrap: wrap; gap: 12px; align-items: center; justify-content: space-between; margin: 12px 0; }
.tm-vgrid { display: grid; grid-template-columns: repeat(auto-fill, minmax(240px, 1fr)); gap: 8px; }
.tm-vcard {
  display: flex; align-items: center; justify-content: space-between; gap: 12px;
  padding: 12px 14px; border-radius: 8px; border: 1px solid var(--border-color);
  background: var(--bg-deep); cursor: pointer; text-align: left;
  transition: background-color 150ms var(--ease-out), border-color 150ms var(--ease-out);
}
.tm-vcard:hover { border-color: var(--border-strong); background: var(--bg-raised); }
.tm-vcard.on { border-color: rgba(255, 144, 189, 0.55); background: var(--bg-raised); }
.tm-vcard-info {
  flex: 1; min-width: 0; padding: 0; border: 0; background: none; color: inherit;
  font: inherit; text-align: left; cursor: pointer;
}
.tm-vcard-name { font-weight: 500; font-size: 14px; color: var(--text-main); }
.tm-vcard-desc { font-size: 12px; color: var(--text-dim); margin-top: 2px; line-height: 1.4; }
.tm-vplay {
  flex: 0 0 auto; width: 32px; height: 32px; border-radius: 6px;
  border: 1px solid var(--border-color); background: var(--bg-card); color: var(--text-sec);
  cursor: pointer; display: inline-flex; align-items: center; justify-content: center;
  transition: background-color 150ms var(--ease-out), color 150ms var(--ease-out), border-color 150ms var(--ease-out);
}
.tm-vplay:hover { background: var(--text-main); color: var(--bg-deep); border-color: var(--text-main); }

.tm-sw {
  display: flex; align-items: center; justify-content: space-between; gap: 12px;
  padding: 12px 0; border-bottom: 1px solid var(--border-color); font-size: 14px; color: var(--text-main);
}
.tm-sw:last-child { border-bottom: 0; }
.tm-select, #tmStable { flex: 0 0 auto; width: 100%; min-height: 36px; }
.tm-stat { display: flex; flex-direction: column; gap: 8px; font-size: 14px; line-height: 1.5; font-variant-numeric: tabular-nums; }
.tm-stat div { display: flex; gap: 10px; align-items: baseline; overflow-wrap: anywhere; }
.tm-stat i { flex: 0 0 auto; width: 8px; height: 8px; border-radius: 50%; background: var(--text-dim); display: inline-block; transform: translateY(-1px); }
.tm-stat i.ok { background: var(--accent-green); }
.tm-stat i.bad { background: var(--danger); }
.tm-stat b { font-weight: 500; color: var(--text-main); }
.tm-stat span { color: var(--text-sec); }

.tm-log { display: flex; flex-direction: column; gap: 8px; max-height: 380px; overflow: auto; }
.tm-log > div {
  display: grid; grid-template-columns: auto minmax(0, 1fr) auto; gap: 12px;
  align-items: baseline; padding: 8px 12px; border-radius: 8px;
  background: var(--bg-deep); border: 1px solid var(--border-color);
}
.tm-log b { font: 500 12px var(--font-sans); padding: 2px 8px; border-radius: 6px; background: var(--bg-raised); color: var(--text-sec); white-space: nowrap; }
.tm-log span { overflow-wrap: anywhere; font-size: 14px; color: var(--text-main); }
.tm-log small { color: var(--text-dim); font-size: 12px; white-space: nowrap; font-variant-numeric: tabular-nums; }

/* Narration Mode Preset Cards */
.tm-preset-grid { display: grid; grid-template-columns: repeat(3, minmax(0, 1fr)); gap: 12px; margin-top: 12px; }
@media (max-width: 820px) { .tm-preset-grid { grid-template-columns: 1fr; } }
.tm-preset-card {
  display: flex; flex-direction: column; gap: 4px; text-align: left;
  padding: 14px 16px; border-radius: 8px; border: 1px solid var(--border-color);
  background: var(--bg-deep); color: var(--text-main); cursor: pointer; font-family: inherit;
  transition: background-color 150ms var(--ease-out), border-color 150ms var(--ease-out);
}
.tm-preset-card:hover { background: var(--bg-raised); border-color: var(--border-strong); }
.tm-preset-card.on {
  background: var(--bg-raised);
  border-color: rgba(255, 144, 189, 0.55);
  box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.08);
}
.tm-preset-card strong { font-size: 14px; font-weight: 600; color: var(--text-main); display: flex; align-items: center; justify-content: space-between; gap: 8px; }
.tm-preset-card.on strong { color: var(--accent); }
.tm-preset-card span { font-size: 12px; color: var(--text-sec); line-height: 1.45; }

/* Network DNS */
.dns-text {
  width: 100%; min-height: 148px; background: var(--bg-deep); border: 1px solid var(--border-color);
  color: var(--text-main); border-radius: 8px; padding: 12px; font: 13px/1.5 var(--font-mono); resize: vertical;
}
.dns-text:focus { outline: none; border-color: var(--border-strong); }
.dns-recent { display: flex; flex-direction: column; gap: 6px; max-height: 320px; overflow: auto; font: 13px/1.4 var(--font-mono); }
.dns-recent div { display: flex; gap: 10px; align-items: center; }
.dns-recent b { font: 500 11px var(--font-sans); padding: 2px 8px; border-radius: 4px; min-width: 48px; text-align: center; }
.dns-recent .k1 b { background: rgba(229, 72, 77, 0.14); color: var(--danger); }
.dns-recent .k0 b { background: rgba(76, 195, 138, 0.14); color: var(--accent-green); }
.dns-recent .k2 b { background: rgba(255, 144, 189, 0.14); color: var(--accent); }
.dns-recent span { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }

.cheat-head { font-size: 14px; color: var(--text-main); padding: 8px 0 4px; line-height: 1.5; }
.cheat-head b { color: var(--text-main); font-weight: 600; }
.cheat-note { font-size: 13px; color: var(--text-sec); line-height: 1.55; margin-top: 8px; }
.cheat-note b { color: var(--text-main); font-weight: 500; }
.cheat-note.warn { color: var(--accent); border-left: 2px solid var(--accent); padding-left: 12px; }
.cheat-name { display: flex; flex-direction: column; gap: 4px; min-width: 0; }
.cheat-name .nm { color: var(--text-main); overflow-wrap: anywhere; }
.cheat-name .sub { font-size: 12px; color: var(--text-dim); }
.cheat-master {
  font-size: 11px; color: var(--accent); border: 1px solid rgba(255, 144, 189, 0.35);
  border-radius: 4px; padding: 2px 6px; white-space: nowrap;
}

/* Switches & Segmented Controls */
.switch { position: relative; display: inline-block; width: 44px; height: 24px; flex: 0 0 auto; }
.switch input { opacity: 0; width: 0; height: 0; }
.slider {
  position: absolute; cursor: pointer; top: 0; left: 0; right: 0; bottom: 0;
  background-color: var(--bg-raised); border: 1px solid var(--border-strong);
  transition: background-color 160ms var(--ease-out), border-color 160ms var(--ease-out);
  border-radius: 24px;
}
.slider:before {
  position: absolute; content: ""; height: 18px; width: 18px; left: 2px; bottom: 2px;
  background-color: var(--text-main);
  transition: transform 160ms var(--ease-out);
  border-radius: 50%;
}
input:checked + .slider { background-color: var(--accent-green); border-color: var(--accent-green); }
input:checked + .slider:before { transform: translateX(20px); background-color: var(--bg-deep); }

.grid-2 { display: grid; grid-template-columns: 1fr 1fr; gap: 16px; }
@media (max-width: 600px) { .grid-2 { grid-template-columns: 1fr; } }

.segment-group {
  display: flex;
  background: var(--bg-deep);
  border: 1px solid var(--border-color);
  border-radius: 8px;
  padding: 4px;
  gap: 4px;
}
.segment-btn {
  flex: 1;
  background: transparent;
  border: 1px solid transparent;
  color: var(--text-sec);
  padding: 6px 12px;
  font-family: inherit;
  font-size: 13px;
  font-weight: 500;
  border-radius: 6px;
  cursor: pointer;
  transition: background-color 150ms var(--ease-out), color 150ms var(--ease-out), border-color 150ms var(--ease-out);
}
.segment-btn:hover { color: var(--text-main); }
.segment-btn.active {
  background: var(--bg-raised);
  border-color: var(--border-strong);
  color: var(--text-main);
  font-weight: 600;
  box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.08);
}

.form-group { display: flex; flex-direction: column; gap: 8px; }
.form-label {
  display: flex; justify-content: space-between; align-items: baseline; gap: 8px;
  font-size: 13px; font-weight: 500; color: var(--text-sec);
}
.form-label b { color: var(--text-main); font-weight: 600; }
.form-val {
  color: var(--text-main);
  font-weight: 500;
  font-family: var(--font-mono);
  font-size: 13px;
  font-variant-numeric: tabular-nums;
}
input[type="range"] {
  -webkit-appearance:none;
  appearance:none;
  width:100%;
  height:32px;
  cursor:pointer;
  touch-action:pan-y;
  background:linear-gradient(90deg,var(--accent) var(--level,0%),var(--border-strong) var(--level,0%)) center / 100% 5px no-repeat;
}
input[type="range"]::-webkit-slider-thumb {
  -webkit-appearance:none;
  width:18px;
  height:18px;
  background:var(--accent);
  border-radius:50%;
  box-shadow:0 0 0 4px rgba(255,144,189,.15);
}
input[type="range"]::-moz-range-thumb {
  width:18px;height:18px;border:0;border-radius:50%;background:var(--accent);
}

/* Sticky Action Bar & Quiet Danger Unload */
.action-bar {
  display: flex;
  gap: 12px;
  position: sticky;
  bottom: 0;
  z-index: 100;
  background: var(--bg-main);
  padding: 10px 0 14px;
}
.btn-save {
  flex: 2;
  background: var(--text-main);
  border: 1px solid var(--text-main);
  color: var(--bg-deep);
  height: 44px;
  padding: 0 20px;
  font-family: inherit;
  font-size: 14px;
  font-weight: 600;
  border-radius: 8px;
  cursor: pointer;
  box-shadow: 0 8px 24px rgba(0, 0, 0, 0.45), inset 0 1px 0 rgba(255, 255, 255, 0.25);
  transition: background-color 150ms var(--ease-out), transform 120ms var(--ease-out);
  display: flex;
  align-items: center;
  justify-content: center;
  gap: 8px;
}
.btn-save:hover { background: #ffffff; }
.btn-save:active { transform: scale(0.98); }
.btn-reset {
  flex: 1;
  background: var(--bg-card);
  border: 1px solid var(--border-strong);
  color: var(--text-main);
  height: 44px;
  padding: 0 16px;
  font-family: inherit;
  font-size: 14px;
  font-weight: 500;
  border-radius: 8px;
  cursor: pointer;
  box-shadow: 0 8px 24px rgba(0, 0, 0, 0.45);
  transition: background-color 150ms var(--ease-out), border-color 150ms var(--ease-out);
}
.btn-reset:hover { background: var(--bg-raised); }

.btn-unload {
  width: 100%;
  height: 44px;
  background: rgba(229, 72, 77, 0.12);
  border: 1px solid rgba(229, 72, 77, 0.35);
  color: #f28b8e;
  padding: 0 20px;
  font-family: inherit;
  font-size: 14px;
  font-weight: 600;
  border-radius: 8px;
  cursor: pointer;
  transition: background-color 150ms var(--ease-out), border-color 150ms var(--ease-out), color 150ms var(--ease-out);
  display: flex;
  align-items: center;
  justify-content: center;
  gap: 8px;
}
.btn-unload:hover {
  background: var(--danger);
  border-color: var(--danger);
  color: #ffffff;
}

/* Quiet Graphite Toast (no neon bounce) */
.toast {
  position: fixed;
  bottom: 76px;
  left: 50%;
  transform: translateX(-50%) translateY(8px);
  background: var(--bg-raised);
  color: var(--text-main);
  border: 1px solid var(--border-strong);
  border-left: 3px solid var(--accent-green);
  font-weight: 500;
  font-size: 13px;
  padding: 10px 16px;
  border-radius: 8px;
  box-shadow: 0 8px 24px rgba(0, 0, 0, 0.55);
  opacity: 0;
  pointer-events: none;
  transition: opacity 180ms var(--ease-out), transform 180ms var(--ease-out);
  z-index: 1000;
  max-width: min(720px, calc(100vw - 32px));
  text-align: center;
  line-height: 1.45;
}
.toast.bad {
  border-left-color: var(--danger);
  color: #f8b4b6;
}
.toast.show {
  opacity: 1;
  transform: translateX(-50%) translateY(0);
}

@media (min-width: 1000px) {
  .metrics-list { display: grid; grid-template-columns: 1fr 1fr; gap: 8px; }
}
@media (max-width: 860px) {
  .tabbar { justify-content: flex-start; overflow-x: auto; -webkit-overflow-scrolling: touch; }
  .tabbar .lr { display: none; }
  .tabbar button { min-width: auto; padding: 0 12px; font-size: 13px; }
}

/* Translation & QR Pairing Components */
.tm-qr-wrap {
  display: flex; gap: 16px; align-items: center; flex-wrap: wrap;
  background: var(--bg-deep); border: 1px solid var(--border-color);
  border-radius: 8px; padding: 16px; margin-bottom: 16px;
}
.tm-qr-img {
  width: 112px; height: 112px; border-radius: 8px; background: #ffffff;
  padding: 6px; flex: 0 0 auto;
}
.tm-qr-meta { flex: 1 1 220px; min-width: 0; display: flex; flex-direction: column; gap: 8px; }
.tm-qr-url {
  font: 500 15px/1.35 var(--font-mono);
  color: var(--accent);
  word-break: break-all;
}
.tm-badge-vh {
  display: inline-flex; align-items: center; gap: 4px;
  background: rgba(255, 144, 189, 0.12); color: var(--accent);
  border: 1px solid rgba(255, 144, 189, 0.30);
  padding: 2px 8px; border-radius: 4px; font-size: 11px; font-weight: 500;
}
.tm-badge-cnt {
  display: inline-flex; align-items: center;
  background: rgba(76, 195, 138, 0.12); color: var(--accent-green);
  border: 1px solid rgba(76, 195, 138, 0.28);
  padding: 2px 8px; border-radius: 4px; font-size: 11px; font-weight: 500;
  font-variant-numeric: tabular-nums;
}
.tm-badge-src {
  display: inline-block; padding: 2px 6px; border-radius: 4px;
  font: 500 11px/1.3 var(--font-mono);
  background: var(--bg-raised); color: var(--text-sec);
  border: 1px solid var(--border-color); margin-right: 6px;
}
.tm-badge-src.vh {
  background: rgba(255, 144, 189, 0.14); color: var(--accent);
  border-color: rgba(255, 144, 189, 0.32);
}
.tm-badge-src.ok {
  background: rgba(76, 195, 138, 0.14); color: var(--accent-green);
  border-color: rgba(76, 195, 138, 0.32);
}
.tm-prof-list {
  max-height: 320px; overflow-y: auto; display: flex; flex-direction: column; gap: 8px;
  margin-top: 12px; padding-right: 4px;
}
.tm-prof-item {
  display: flex; align-items: center; justify-content: space-between; gap: 12px;
  padding: 12px; border-radius: 8px;
  background: var(--bg-deep); border: 1px solid var(--border-color);
}
.tm-prof-item.on {
  background: var(--bg-raised); border-color: rgba(255, 144, 189, 0.45);
}
.tm-prof-main { min-width: 0; flex: 1 1 auto; }
.tm-prof-title { font-size: 14px; font-weight: 600; color: var(--text-main); display: flex; flex-wrap: wrap; align-items: center; gap: 8px; }
.tm-prof-sub { font-size: 12px; color: var(--text-dim); margin-top: 4px; line-height: 1.45; }
.tm-key-box {
  background: var(--bg-deep); border: 1px solid var(--border-color);
  border-radius: 8px; padding: 14px 16px; margin-top: 12px;
}
.tm-key-stat { font-size: 12px; color: var(--accent-green); font-family: var(--font-mono); }
.tm-key-stat.empty { color: var(--text-dim); }
.tm-cswatches { display: flex; gap: 8px; align-items: center; flex-wrap: wrap; }
.tm-cswatch {
  width: 28px; height: 28px; border-radius: 6px; cursor: pointer;
  border: 1px solid var(--border-strong);
  transition: border-color 150ms var(--ease-out);
}
.tm-cswatch.on { border: 2px solid var(--text-main); box-shadow: 0 0 0 2px var(--bg-deep) inset; }
.tm-test-out {
  margin-top: 12px; padding: 14px 16px; border-radius: 8px;
  background: var(--bg-deep); border: 1px solid var(--border-color);
  font-size: 13px; line-height: 1.55; color: var(--text-main);
  font-variant-numeric: tabular-nums;
}
.tm-test-vi { font-size: 16px; font-weight: 600; color: var(--accent); margin: 8px 0; }

/* PSVietHoa. The navigation stays in reach while a long voice list scrolls. */
body {padding: 0 22px env(safe-area-inset-bottom); font-size:15px;}
.container {max-width:1220px;}
.header {padding:22px 0 4px;border:0;}
.title-group h1 {font-size:23px;letter-spacing:-.6px;font-weight:700;}
.title-group p {color:var(--text-sec);font-size:14px;}
.psvh-mark {flex:none;object-fit:contain;}
.status-pill {border:0;background:none;color:var(--accent-green);padding:0;}
.status-dot {background:currentColor;}
.tabbar {
  position:sticky;top:0;z-index:15;display:grid;grid-template-columns:auto repeat(8,minmax(0,1fr)) auto;
  border:0;border-radius:0;gap:4px;background:var(--bg-main);padding:6px 0 10px;overflow:visible;
}
.tabbar button {
  display:flex;align-items:center;justify-content:center;flex-direction:column;gap:5px;min-width:0;
  height:auto;min-height:64px;padding:7px 2px;color:var(--text-sec);border:0;
  border-radius:13px;font-size:13px;letter-spacing:0;white-space:normal;line-height:1.25;
}
.tabbar button svg {width:22px;height:22px;fill:none;stroke:currentColor;stroke-width:1.75;stroke-linecap:round;stroke-linejoin:round;}
.tabbar button.on {color:var(--accent);background:#382238;box-shadow:inset 0 -3px var(--accent);font-weight:650;}
.tabbar button.on svg {stroke-width:2.15;}
.tabbar .lr {margin-inline:5px;}
.tabpane,.card,.grid-2>*,.form-group,.tm-sw,.tm-vgrid,.hc-bar,.tm-tools {min-width:0;}
.card {border:0;border-radius:18px;padding:22px;}
.card-header,.tm-tools,.tm-preset-card strong,.hc-bar,.tm-vbar,.tm-mtabs,.tm-pills,.hud-live {flex-wrap:wrap;}
.card-title {font-size:18px;line-height:1.35;letter-spacing:-.25px;}
.card-header>* {min-width:0;max-width:100%;}
.card-header>div:first-child:not(:only-child) {flex:1 1 200px;}
.tm-preset-card {border-radius:12px;gap:6px;}
.tm-preset-card strong>span:first-child {font-size:14px;color:var(--text-main);}
.tm-preset-card.on strong>span:first-child {color:var(--accent);}
.tm-preset-card.on,.tm-vcard.on,.tm-prof-item.on {background:#332239;border-color:var(--accent);box-shadow:inset 3px 0 var(--accent);}
.tm-preset-card strong {width:100%;gap:6px;}
.tm-preset-card>span {font-size:13px;}
.hc-btn.primary,.btn-save {color:var(--bg-deep);background:var(--accent);border-color:var(--accent);box-shadow:none;font-weight:700;}
.hc-btn.primary:hover,.btn-save:hover {background:#ffb5d2;border-color:#ffb5d2;}
.hc-input,.hc-btn,.tm-pill,.tm-mtab,.tm-vcard,.segment-btn {border-radius:10px;max-width:100%;}
.tm-sw {padding:9px 0;}
.tm-sw>span {font-size:14px;}
.tm-vgrid {grid-template-columns:repeat(auto-fill,minmax(min(100%,200px),1fr));}
.tm-tools {display:flex;gap:6px;max-width:100%;}
.tm-stage,.preview-container {border-radius:13px;}
.preview-container {background:#19182d url("data:image/webp;base64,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") center/cover;}
.hud-live {padding-top:12px;}
.form-val,.fan-live strong {font-variant-numeric:tabular-nums;}
.form-label {gap:8px;}
.fan-live div {border:0;border-radius:12px;}
.fan-live small,.cheat-note {font-size:13px;line-height:1.5;}
.tm-voice-studio {background:var(--bg-card);}
.voice-try {display:grid;grid-template-columns:minmax(0,1fr) auto auto;align-items:center;gap:8px;margin:12px 0 22px;}
#tmVoiceNow {color:var(--accent);font-weight:600;}
#tmVoiceSearch {flex:0 1 280px;}
.voice-levels {display:grid;grid-template-columns:minmax(0,2fr) minmax(180px,1fr);gap:22px;}
#tmSpeedPills {margin-top:8px;gap:5px;}
#tmSpeedPills button {font-variant-numeric:tabular-nums;}
#tmSpeedPills .on {color:var(--accent);background:#382238;border-color:var(--accent);}
#tmSpeak {margin-left:auto;}
.hc-btn:focus-visible,button:focus-visible,input:focus-visible,select:focus-visible,textarea:focus-visible,
input:focus-visible + .slider {outline:2px solid var(--accent-blue);outline-offset:3px;}
input[type="range"] {accent-color:var(--accent);}
button,label.switch {touch-action:manipulation;}
button, input, select, textarea, [id] {scroll-margin-top:100px;}
@media(min-width:1000px) {
  .tabpane[data-tab="tm"].on {display:grid;grid-template-columns:minmax(0,1.2fr) minmax(0,1fr);gap:16px;align-items:start;}
  .tabpane[data-tab="tm"].on>.card {grid-column:1/-1;margin-top:0;}
  .tabpane[data-tab="tm"].on>.card:nth-child(3),.tabpane[data-tab="tm"].on>.card:nth-child(4){grid-column:auto;}
}
@media(max-width:960px) {
  .tabbar .lr {display:none;}
  .tabbar {grid-template-columns:repeat(8,minmax(0,1fr));}
  .tabbar button {font-size:12px;}
  .title-group p {display:none;}
}
@media(max-width:740px) {
  body {padding-inline:12px;}
  .container {gap:10px;}
  .tabpane>.card+.card {margin-top:12px;}
  .tabpane[data-tab="overview"].on {gap:12px;}
  .header {gap:6px;padding-top:14px;}
  .title-group {gap:10px!important;}
  .psvh-mark {width:64px;height:auto;}
  .title-group h1 {font-size:18px;}
  .status-pill {font-size:12px;}
  .tabbar {grid-template-columns:repeat(4,minmax(0,1fr));gap:2px;padding-block:4px 6px;}
  .tabbar button {min-height:51px;padding:5px 0;gap:4px;font-size:12px;border-radius:9px;}
  .tabbar button svg {width:19px;height:19px;}
  .card {border-radius:15px;padding:15px;}
  .card-header {margin-bottom:12px;gap:8px;}
  .card-title {font-size:17px;}
  .voice-try {grid-template-columns:1fr auto;}
  #tmSpeakText {grid-column:1/-1;}
  #tmVoiceSearch {flex:1 1 100%;}
  .voice-levels {grid-template-columns:minmax(0,1fr);gap:14px;}
  .tm-preset-grid {gap:7px;}
  .tm-preset-card {padding:11px 12px;min-height:46px;}
  .tm-tools {width:100%;display:grid;grid-template-columns:1fr 1fr;}
  .segment-group {flex-wrap:wrap;}
  .segment-group .segment-btn {min-width:0;white-space:normal;overflow-wrap:anywhere;padding:8px 5px;}
  #comboPicker .segment-btn,#editComboPicker .segment-btn {flex:1 0 auto;white-space:nowrap;overflow-wrap:normal;padding:8px 10px;}
  .hc-btn {white-space:normal;overflow-wrap:anywhere;}
  .fan-live {gap:8px;}
  .fan-live div {padding:12px;}
  .hc-input,.tm-select,textarea {font-size:16px;min-width:0;}
  .tm-qr-wrap,.tm-key-box {padding:12px;}
  .tm-prof-item {flex-wrap:wrap;}
  .tm-prof-main {flex-basis:155px;}
  #tmSpeedPills {display:grid;grid-template-columns:repeat(3,minmax(0,1fr));}
  #tmSpeak {grid-column:1/-1;margin:0;}
  .grid-2 {grid-template-columns:minmax(0,1fr);}
  button,input,select,textarea,[id] {scroll-margin-top:125px;}
}
@media(max-width:470px) {
  .status-pill {display:none;}
  .tabbar button {font-size:11.5px;}
  .card-title {overflow-wrap:anywhere;}
  .tm-key-stat,.tm-prof-sub,.cheat-note,.tm-ocr {overflow-wrap:anywhere;}
}
@media(max-height:540px) { .tabbar {position:static;} }
@media(pointer:coarse) {
  .hc-btn,.segment-btn,.tm-pill,.tm-mtab,.tm-vplay,.tm-select,.hc-input {min-height:44px;}
  input[type="range"] {height:44px;}
  .switch:after {content:"";position:absolute;inset:-10px 0;}
  .tm-sw {min-height:48px;}
}
@media(prefers-reduced-motion:no-preference) {
  @keyframes psvhReveal {from{opacity:.55;transform:translateY(9px)} to{opacity:1;transform:none}}
  @keyframes psvhSelect {from{transform:translateY(3px)} to{transform:none}}
  .tabpane.on {animation:psvhReveal 240ms var(--ease-out);}
  .tabbar button.on svg {animation:psvhSelect 180ms var(--ease-out);}
}
@media(prefers-reduced-motion:reduce) {
  *,*::before,*::after {animation:none!important;transition:none!important;scroll-behavior:auto!important;}
}
</style>
</head>
<body>
<div class="container">
  <div class="header">
    <div class="title-group" style="display:flex;align-items:center;gap:14px">
      <img class="psvh-mark" src="data:image/png;base64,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" width="84" height="45" alt="">
      <div>
        <h1>PSVietHoa Overlays</h1>
        <p>Dịch game, thuyết minh giọng đọc và quản lý phần cứng trực tiếp trên PS5</p>
      </div>
    </div>
    <div class="status-pill">
      <span class="status-dot"></span>
      <span>Đang chạy trong SceShellUI</span>
    </div>
  </div>

  <nav class="tabbar" id="tabBar" aria-label="PSVietHoa">
    <span class="lr">L1</span>
    <button type="button" class="on" data-tab="overview"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M3 3h7v7H3zM14 3h7v7h-7zM3 14h7v7H3zM14 14h7v7h-7z"/></svg>Tổng quan</button>
    <button type="button" data-tab="translate"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M3 5h12M9 3v2M5 9c1 3 4 6 7 7M13 5c0 5-5 11-10 12M12 21l5-12 5 12M14 17h6"/></svg>Dịch game</button>
    <button type="button" data-tab="tm"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M3 10v4m4-9v14m5-17v20m5-16v12m4-9v6"/></svg>Thuyết minh</button>
    <button type="button" data-tab="cheat"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M8 5h8c3 0 4 2 5 6l1 6c.5 3-2 4-4 2l-3-3H9l-3 3c-2 2-4 1-4-2l1-6c1-4 2-6 5-6ZM6 10.5h4M8 8.5v4m7-1.5h.2m2-2h.2"/></svg>Cheat</button>
    <button type="button" data-tab="metrics"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M3 4h18v14H3zM8 21h8M12 18v3M6 13l3-4 3 3 4-5 2 2"/></svg>Mục hiển thị</button>
    <button type="button" data-tab="cooling"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M14 12a2 2 0 1 1-4 0 2 2 0 0 1 4 0ZM10 10C7 6 8 2 12 2c6 0 .1 4.6 1 7.5M14 10C18 7 22 8 22 12c0 6-4.6.1-7.5 1M14 14C17 18 16 22 12 22c-6 0-.1-4.6-1-7.5M10 14C6 17 2 16 2 12c0-6 4.6-.1 7.5-1"/></svg>Làm mát</button>
    <button type="button" data-tab="net"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M2 8q10-9 20 0M5 12q7-6 14 0M8 16q4-4 8 0M11 20h2"/></svg>Mạng</button>
    <button type="button" data-tab="system"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M3 6h6m4 0h8M3 12h11m4 0h3M3 18h3m4 0h11M13 6a2 2 0 1 1-4 0 2 2 0 1 1 4 0M18 12a2 2 0 1 1-4 0 2 2 0 1 1 4 0M10 18a2 2 0 1 1-4 0 2 2 0 1 1 4 0"/></svg>Hệ thống</button>
    <span class="lr">R1</span>
  </nav>

  <div class="tabpane on" data-tab="overview">
  <div class="ov-col">
  <!-- Live Screen Preview -->
  <div class="card">
    <div class="card-header">
      <div class="card-title">Xem trước trên màn hình PS5</div>
      <div style="font-size: 13px; color: var(--text-dim);">Mẫu 16:9</div>
    </div>
    <div class="preview-container" id="previewContainer">

      <div class="preview-overlay-bar" id="previewBar"></div>
    </div>
    <div class="hud-live">
      <span id="hudLive">FPS --</span>
      <label for="inputHud" style="margin-left:auto">HUD</label>
      <label class="switch"><input type="checkbox" id="inputHud" checked aria-label="HUD"><span class="slider"></span></label>
    </div>
  </div>

  <!-- Quick Gamepad Hub & Narration Service Mode (Overview) -->
  <div class="card ov-last">
    <div class="card-header">
      <div class="card-title">Mở menu Cheat + Việt hóa bằng tay cầm</div>
      <label class="switch" style="margin-left:auto;">
        <input type="checkbox" id="inputCheatMenu">
        <span class="slider"></span>
      </label>
    </div>
    <div class="cheat-note" id="padStatus" style="margin-top:0;"></div>
    <div class="cheat-note" data-i18n-html="menuHowto" style="margin-top:0;">
      Trong game, giữ tổ hợp này để mở menu chọn nhanh: <b>Cheat</b>, <b>Cài đặt Thuyết minh</b> hoặc <b>Chỉnh vùng trên TV</b>.
      Nên tạm dừng game trước khi dùng menu vì game vẫn có thể nhận phím.
    </div>
    <div class="form-group" style="margin-top:12px;">
      <div class="form-label">Tổ hợp nút mở menu</div>
      <div class="segment-group" id="comboPicker" style="flex-wrap:wrap;"></div>
    </div>
    <div class="form-group" style="margin-top:12px;">
      <div class="form-label">
        Phải giữ bao lâu mới mở
        <span class="form-val" id="cheatHoldVal">0,8 giây</span>
      </div>
      <input type="range" id="inputCheatHold" aria-label="Thời gian giữ phím" min="0" max="3000" step="100" value="800">
    </div>
    <div class="form-group" style="margin-top:12px;">
      <div class="form-label">
        Phím tắt chỉnh vùng dịch
        <span class="form-val" id="editComboVal">Đang tắt</span>
      </div>
      <div class="segment-group" id="editComboPicker" style="flex-wrap:wrap;"></div>
      <div class="cheat-note" id="editComboNote"></div>
    </div>
    <div class="form-group" style="margin-top:12px;">
      <div class="form-label">
        Thời gian giữ phím chỉnh vùng
        <span class="form-val" id="editHoldVal">1,0 giây</span>
      </div>
      <input type="range" id="inputEditHold" aria-label="Thời gian giữ phím chỉnh vùng" min="0" max="3000" step="100" value="1000">
    </div>
    <div class="tm-sw" style="margin-top:14px;border-top:1px solid rgba(255,255,255,.08);border-bottom:0;padding-top:14px;">
      <div>
        <div style="font-weight:600;">Dịch và thuyết minh</div>
        <div class="cheat-note tm-stage-text" style="margin-top:2px;">Đang hỏi PS5…</div>
      </div>
      <label class="switch"><input type="checkbox" id="tmSvcOverview" checked><span class="slider"></span></label>
    </div>
  </div>

  </div>

  <div class="ov-col">
  <!-- Screen Position -->
  <div class="card">
    <div class="card-header">
      <div class="card-title">Vị trí trên màn hình</div>
    </div>
    <div class="form-group" style="margin-bottom:16px">
      <label class="form-label">Kiểu xếp</label>
      <div class="segment-group" id="layoutSegment">
        <button type="button" class="segment-btn active" data-val="0">Cột dọc</button>
        <button type="button" class="segment-btn" data-val="1">Hàng ngang</button>
        <button type="button" class="segment-btn" data-val="2">Hai cột</button>
        <button type="button" class="segment-btn" data-val="3">Chỉ FPS</button>
        <button type="button" class="segment-btn" data-val="4">Thanh sát mép</button>
      </div>
      <label class="form-label" style="margin-top:14px">Kiểu chữ FPS</label>
      <div class="segment-group" id="fontSegment">
        <button type="button" class="segment-btn" data-val="0">Thường</button>
        <button type="button" class="segment-btn" data-val="1">Đậm</button>
        <button type="button" class="segment-btn" data-val="2">Cổ điển</button>
        <button type="button" class="segment-btn" data-val="3">Số điện tử</button>
      </div>
    </div>
    <div class="grid-2">
      <div class="form-group">
        <label class="form-label">Theo chiều dọc</label>
        <div class="segment-group" id="posVSegment">
          <button type="button" class="segment-btn active" data-val="0">Trên</button>
          <button type="button" class="segment-btn" data-val="1">Dưới</button>
        </div>
      </div>
      <div class="form-group">
        <label class="form-label">Theo chiều ngang</label>
        <div class="segment-group" id="posHSegment">
          <button type="button" class="segment-btn active" data-val="0">Trái</button>
          <button type="button" class="segment-btn" data-val="1">Giữa</button>
          <button type="button" class="segment-btn" data-val="2">Phải</button>
        </div>
      </div>
      <div class="form-group">
        <div class="form-label">
          <span>Lề ngang</span>
          <span class="form-val" id="valOffsetX">24 px</span>
        </div>
        <input type="range" id="inputOffsetX" aria-label="Lề ngang" min="0" max="400" step="4" value="24">
      </div>
      <div class="form-group">
        <div class="form-label">
          <span>Lề dọc</span>
          <span class="form-val" id="valOffsetY">0 px</span>
        </div>
        <input type="range" id="inputOffsetY" aria-label="Lề dọc" min="0" max="200" step="2" value="0">
      </div>
    </div>
  </div>

  <!-- Appearance & Styling -->
  <div class="card">
    <div class="card-header">
      <div class="card-title">Kiểu dáng và kích thước</div>
    </div>
    <div class="grid-2">
      <div class="form-group">
        <div class="form-label">
          <span>Cỡ chữ</span>
          <span class="form-val" id="valFontSize">18 pt</span>
        </div>
        <input type="range" id="inputFontSize" aria-label="Cỡ chữ HUD" min="10" max="48" step="1" value="28">
      </div>
      <div class="form-group">
        <div class="form-label">
          <span>Chiều cao dòng</span>
          <span class="form-val" id="valBarHeight">34 px</span>
        </div>
        <input type="range" id="inputBarHeight" aria-label="Chiều cao dòng" min="20" max="80" step="1" value="34">
      </div>
      <div class="form-group">
        <div class="form-label">
          <span>Độ mờ của nền</span>
          <span class="form-val" id="valBgOpacity">70%</span>
        </div>
        <input type="range" id="inputBgOpacity" aria-label="Độ đậm nền HUD" min="0" max="100" step="5" value="70">
      </div>
      <div class="form-group">
        <label class="form-label">Màu nền (mặc định tắt)</label>
        <div class="color-input-wrapper">
          <button type="button" class="swatch" id="inputBgColor" data-val="#000000" style="background:#000000" title="Bam de doi mau"></button>
          <input type="text" class="color-hex" id="inputBgColorHex" value="#000000" maxlength="7">
          <label class="switch" style="margin-left: auto;">
            <input type="checkbox" id="inputBgVisible" checked>
            <span class="slider"></span>
          </label>
        </div>
      </div>
    </div>
  </div>

  </div>
  </div>

  <div class="tabpane" data-tab="metrics">
  <!-- Telemetry Metrics & Order -->
  <div class="card">
    <div class="card-header">
      <div class="card-title">Các mục hiển thị và thứ tự</div>
      <div style="font-size: 13px; color: var(--text-dim);">Dùng ▲ / ▼ để sắp xếp</div>
    </div>
    <div class="metrics-list" id="metricsList"></div>
  </div>

  </div>

  <div class="tabpane" data-tab="cooling">
  <!-- PSVIETHOA: quat theo nhiet -->
  <div class="card">
    <div class="card-header">
      <div class="card-title">Ghi đè quạt</div>
      <label class="switch">
        <input type="checkbox" id="inputFanAuto">
        <span class="slider"></span>
      </label>
    </div>

    <div class="fan-live">
      <div><small>Nhiệt SoC</small><b id="fanSocNow">--</b></div>
      <div><small>Nhiệt CPU</small><b id="fanCpuNow">--</b></div>
      <div><small>Mục tiêu SoC</small><b id="fanServo">--</b></div>
      <div><small>Tốc độ quạt</small><b id="fanPctNow">--</b></div>
    </div>

    <div id="fanActual" role="status" class="hud-live">--</div>
    <p data-i18n-html="fanExplain" style="font-size:13px;color:var(--text-sec);line-height:1.6;margin-bottom:12px">
      Chọn <b>ngưỡng CPU</b> rồi bấm <b>Lưu và áp dụng lên PS5</b>. Khi CPU chạm ngưỡng,
      overlay yêu cầu tăng làm mát. Khi CPU giảm 3°C dưới ngưỡng hoặc mất tín hiệu cảm biến,
      overlay yêu cầu trả quạt về hệ thống. PS5 quyết định tốc độ quay thực tế.
    </p>

    <div class="fan-wrap">
      <div class="fan-gauge">
        <svg viewBox="0 0 240 128">
          <path d="M20 118 A100 100 0 0 1 220 118" fill="none"
                stroke="#232325" stroke-width="14" stroke-linecap="round"/>
          <path id="fanArc" d="M20 118 A100 100 0 0 1 220 118" fill="none"
                stroke="#e5b84b" stroke-width="14" stroke-linecap="round"
                stroke-dasharray="314" stroke-dashoffset="157"/>
        </svg>
        <div class="fan-read">
          <b id="fanTargetBig">70°</b>
          <span>Mục tiêu</span>
        </div>
      </div>
      <div class="fan-now" id="fanState">Đang để hệ thống tự điều chỉnh</div>
      <input type="range" id="inputFanTarget" aria-label="Ngưỡng nhiệt độ CPU" min="50" max="91" step="1" value="70"
             style="width:100%;margin-top:8px">
      <div class="fan-scale">
        <span>50°C</span>
        <span>70°C</span>
        <span>91°C</span>
      </div>
    </div>
  </div>

  </div>

  <div class="tabpane" data-tab="cheat">
  <!-- PSVIETHOA: cheat cua game dang chay. Danh sach den tu dich vu trong
       loader qua /api/cheat/state — payload nay khong tu doc file cheat. -->
  <div class="card">
    <div class="card-header">
      <div class="card-title">Cheat của game đang chạy</div>
      <div style="display:flex; gap:8px; margin-left:auto;">
        <button type="button" class="btn-reorder" id="cheatReload" style="width:auto; padding:6px 12px;">Đọc lại file</button>
        <button type="button" class="btn-reorder" id="cheatAllOff" style="width:auto; padding:6px 12px;">Tắt hết</button>
      </div>
    </div>
    <div class="cheat-head" id="cheatGameInfo">Đang đọc…</div>
    <div class="cheat-note" id="cheatNote"></div>
    <div class="cheat-note" data-i18n-html="cheatHowto">
      Chép file cheat vào <b>/data/PSVIETHOA/cheat</b>, đặt tên
      <b>&lt;TITLEID&gt;_&lt;phiên bản&gt;.json</b> (hoặc <b>.shn</b>,
      <b>.mc4</b>) — ví dụ <b>PPSA04264_01.005.000.mc4</b>. Thay file xong bấm
      <b>Đọc lại file</b>, không cần nạp lại ELF.
    </div>
    <div class="metrics-list" id="cheatList"></div>
  </div>

  <!-- PSVIETHOA: kho cheat online. Trinh duyet dang mo trang nay tu tai danh
       sach + file (CORS mo), roi gui file sang may qua /api/cheat/upload. -->
  <div class="card">
    <div class="card-header">
      <div class="card-title">Kho cheat online</div>
    </div>
    <div class="hc-bar">
      <input type="text" class="hc-input" id="hcSearch" placeholder="Tên game hoặc mã (PPSA…, CUSA…)" autocomplete="off">
      <div class="segment-group" id="hcPlat">
        <button type="button" class="segment-btn active" data-val="All">Tất cả</button>
        <button type="button" class="segment-btn" data-val="PS5">PS5</button>
        <button type="button" class="segment-btn" data-val="PS4">PS4</button>
      </div>
      <button type="button" class="hc-btn" id="hcRunning">Game đang chạy</button>
    </div>
    <div class="cheat-note" id="hcStatus">Gõ tên game hoặc bấm Game đang chạy để tìm cheat.</div>
    <div class="hc-results" id="hcResults"></div>
    <div class="hc-bulk" id="hcBulk">
      <div class="form-label" style="margin-bottom:8px;">Tải nguyên kho về máy</div>
      <div class="hc-bulk-row">
        <div class="segment-group" id="hcBulkPlat">
          <button type="button" class="segment-btn active" data-val="PS5">PS5</button>
          <button type="button" class="segment-btn" data-val="PS4">PS4</button>
          <button type="button" class="segment-btn" data-val="All">PS5 + PS4</button>
        </div>
        <label><input type="checkbox" id="hcBulkSkip" checked> Bỏ qua file máy đã có</label>
        <button type="button" class="hc-btn primary" id="hcBulkGo">Tải nguyên kho</button>
        <button type="button" class="hc-btn" id="hcBulkStop" hidden>Dừng</button>
      </div>
      <div class="hc-prog" id="hcBulkBar" hidden><i></i></div>
      <div class="cheat-note" id="hcBulkStatus">Tải mọi file cheat của nền tảng đã chọn vào /data/PSVIETHOA/cheat. Trùng tên thì giữ file có nhiều cheat nhất. Đừng đóng trang khi đang tải.</div>
    </div>
    <div class="cheat-note" data-i18n-html="hcHowto">
      File được tải bằng <b>trình duyệt
      đang mở trang này</b> rồi gửi sang máy, lưu vào <b>/data/PSVIETHOA/cheat</b> với
      tên <b>&lt;TITLEID&gt;_&lt;phiên bản&gt;</b> — mở trang từ PC thì PS5 không cần internet.
      Một phiên bản có nhiều file thì cheat engine dùng <b>.json</b> trước, rồi <b>.shn</b>,
      rồi <b>.mc4</b>; hai file cùng đuôi thì máy chỉ giữ được một.
    </div>
  </div>

  </div>

  <!-- ==================== TAB 1: DỊCH GAME (#translate) ==================== -->
  <div class="tabpane" data-tab="translate">
  <!-- 1. Kết nối điện thoại & Tổng quan dịch -->
  <div class="card">
    <div class="card-header">
      <div>
        <div class="card-title">Bạn muốn PS5 làm gì?</div>
        <div class="cheat-note tm-stage-text" style="margin-top:4px;" aria-live="polite">Đang hỏi PS5…</div>
      </div>
    </div>
    <div class="tm-preset-grid tm-modes"></div>
    <div class="cheat-note">Mọi thứ chạy ngay trên PS5, không cần mạng. Thay đổi được lưu ngay, lần sau bật máy vẫn giữ nguyên.</div>
    <div class="tm-qr-wrap">
      <img class="tm-qr-img" id="tmQrImg" src="/api/qr.svg" alt="Mã QR cấu hình điện thoại">
      <div class="tm-qr-meta">
        <div style="font-size:13px;color:var(--text-sec);">Quét mã để mở trang này trên điện thoại cùng Wi-Fi. Không bắt buộc: menu trên TV cũng có các mục chính.</div>
        <div class="tm-qr-url" id="tmQrUrl">http://127.0.0.1:8386/#translate</div>
        <div style="display:flex;gap:8px;flex-wrap:wrap;margin-top:4px;">
          <button type="button" class="hc-btn primary" id="tmShowQrTv">Hiện mã QR trên TV</button>
          <button type="button" class="hc-btn" id="tmCopyUrl">Sao chép địa chỉ</button>
        </div>
      </div>
    </div>
    <div class="fan-live" style="margin-bottom:0;">
      <div><small>Game có trong danh sách</small><b id="tmCntGames">223 game</b></div>
      <div><small>Câu của game này</small><b id="tmCntLines">0 câu</b></div>
      <div><small>Lấy từ câu có sẵn</small><b id="tmCntHits">0</b></div>
      <div><small>AI vừa dịch</small><b id="tmCntLocal">0</b></div>
    </div>
  </div>

  <!-- 2. Kho 223 Hồ sơ Game ps5tiengviet & Gói Việt Hóa Offline -->
  <div class="card">
    <div class="card-header">
      <div>
        <div class="card-title">Câu dịch sẵn theo game</div>
        <div class="cheat-note" id="tmActiveGameBanner" style="margin-top:4px;">Đang tải danh sách hồ sơ game…</div>
      </div>
      <button type="button" class="hc-btn" id="tmProfAuto" style="margin-left:auto;">Tự chọn theo game</button>
    </div>
    <div class="hc-bar" style="margin-bottom:8px;">
      <input type="text" class="hc-input" id="tmProfSearch" placeholder="Tìm game (God of War, GTA VI, Wukong, RDR2, Sekiro, PPSA…)" autocomplete="off">
      <div class="tm-pills" id="tmProfFilter">
        <button type="button" class="tm-pill on" data-pf="all">Tất cả (223)</button>
        <button type="button" class="tm-pill" data-pf="vh">Nhãn Việt hóa (78)</button>
        <button type="button" class="tm-pill" data-pf="local">Có bộ câu sẵn</button>
      </div>
    </div>
    <div class="tm-prof-list" id="tmProfList"></div>
    <div class="tm-key-box">
      <div class="form-label" style="margin-bottom:8px;">
        <span>Thêm câu dịch của bạn (tệp <code>.tsv</code>, mỗi dòng: <code>Tiếng Anh[TAB]Tiếng Việt</code>)</span>
      </div>
      <div style="display:flex;gap:8px;flex-wrap:wrap;align-items:center;">
        <input type="file" id="tmTsvFile" accept=".tsv,.txt" style="font-size:13px;color:var(--text-sec);max-width:260px;">
        <button type="button" class="hc-btn" id="tmTsvUpload">Tải gói .tsv vào PS5</button>
        <span class="cheat-note" id="tmTsvStatus" style="margin:0;">Lưu vào /data/thuyetminh/viethoa/ trên PS5.</span>
      </div>
    </div>
  </div>

  <!-- 3. Local translation -->
  <div class="card">
    <div class="card-header">
      <div class="card-title">AI dịch trên PS5</div>
      <span class="form-val" id="tmModelBadge" style="margin-left:auto;"></span>
    </div>
    <div class="tm-switches">
      <div class="tm-sw">
        <span>Dùng AI cho câu chưa có sẵn</span>
        <label class="switch"><input type="checkbox" id="tmAi" aria-label="Dùng AI cho câu chưa có sẵn" checked><span class="slider"></span></label>
      </div>
    </div>
    <div class="cheat-note">PS5 tìm trong câu có sẵn và câu đã lưu trước, không thấy mới dùng AI. Tắt AI thì câu lạ không được dịch.</div>
    <div class="form-group" style="margin-top:16px;">
      <div class="form-label">Cách xưng hô</div>
      <div class="tm-pills" id="tmStylePills">
        <button type="button" class="tm-pill on" data-style="0">Tự nhiên</button>
        <button type="button" class="tm-pill" data-style="1">Cha / con</button>
        <button type="button" class="tm-pill" data-style="2">Ta / ngươi</button>
        <button type="button" class="tm-pill" data-style="3">Tôi / bạn</button>
      </div>
    </div>
    <div class="form-group" style="margin-top:16px;">
      <label class="form-label" for="tmExtraPrompt">Đổi từ AI hay dịch sai</label>
      <input type="text" class="hc-input" id="tmExtraPrompt" maxlength="600" placeholder="kiếm=thanh gươm;vàng=kim tệ">
      <div class="cheat-note">Viết từ=từ thay thế, cách nhau bằng dấu chấm phẩy, tối đa 16 cặp. Phân biệt chữ hoa và chữ thường.</div>
    </div>
    <span class="cheat-note" id="tmLastTrErr" style="margin:0;"></span>
  </div>

  <!-- Saved machine translations -->
  <div class="card">
    <div class="card-header">
      <div>
        <div class="card-title">Câu đã lưu</div>
        <div class="cheat-note" id="tmSavedText" style="margin-top:4px;" aria-live="polite">Đang hỏi PS5…</div>
      </div>
    </div>
    <div class="cheat-note">Câu AI đã dịch được lưu vào PS5 để lần sau hiện ngay. Xóa nếu bạn thấy câu dịch sai, AI sẽ dịch lại. Câu có sẵn theo game không bị xóa.</div>
    <div style="display:flex;gap:8px;flex-wrap:wrap;margin-top:12px;">
      <button type="button" class="hc-btn" id="tmSavedClear" disabled>Xóa câu của game này</button>
      <button type="button" class="hc-btn" id="tmSavedClearAll" disabled>Xóa tất cả</button>
    </div>
  </div>

  <!-- Chữ trong menu game -->
  <div class="card">
    <div class="tm-switches">
      <div class="tm-sw">
        <span>Dịch cả chữ trong menu của game</span>
        <label class="switch"><input type="checkbox" id="tmMenuTr"><span class="slider"></span></label>
      </div>
    </div>
    <div class="cheat-note" style="margin-top:10px;">Menu, đồ đạc và nhiệm vụ hiện tiếng Việt ngay tại chỗ, theo màu của game. Lần đầu mở mỗi trang cần chờ vài giây, các lần sau hiện nhanh hơn. Tắt nếu bạn thấy game chậm đi.</div>
  </div>

  <!-- 4. Phụ đề Tiếng Việt trên màn hình TV -->
  <div class="card">
    <div class="card-header">
      <div class="card-title">Phụ đề tiếng Việt trên màn hình TV</div>
    </div>
    <div class="tm-switches">
      <div class="tm-sw">
        <span>Giống chữ của game: thay đúng chỗ câu gốc, cùng màu và cỡ chữ</span>
        <label class="switch"><input type="checkbox" id="tmSubMatch"><span class="slider"></span></label>
      </div>
      <div class="tm-sw">
        <span>Đặt đè lên chữ gốc của game (tắt: đặt ở cuối màn hình)</span>
        <label class="switch"><input type="checkbox" id="tmSubCover"><span class="slider"></span></label>
      </div>
      <div class="tm-sw">
        <span>Hiện thêm câu gốc ở phía trên</span>
        <label class="switch"><input type="checkbox" id="tmSubShowSrc"><span class="slider"></span></label>
      </div>
    </div>
    <div class="grid-2" style="margin-top:16px;">
      <div class="form-group">
        <div class="form-label"><span>Cỡ chữ</span><span class="form-val" id="tmSubSizeVal">32 px</span></div>
        <input type="range" id="tmSubSize" aria-label="Cỡ chữ phụ đề" min="20" max="54" step="1" value="32">
      </div>
      <div class="form-group">
        <div class="form-label"><span>Nền đen (100% là đen kịt)</span><span class="form-val" id="tmSubBgVal">100%</span></div>
        <input type="range" id="tmSubBg" aria-label="Độ đậm nền phụ đề" min="0" max="100" step="5" value="100">
      </div>
      <div class="form-group">
        <div class="form-label"><span>Vị trí: cao hay thấp</span><span class="form-val" id="tmSubYVal">928 px</span></div>
        <input type="range" id="tmSubY" aria-label="Vị trí dọc của phụ đề" min="580" max="1020" step="4" value="928">
      </div>
      <div class="form-group">
        <div class="form-label"><span>Màu chữ phụ đề</span><span class="form-val" id="tmSubColorVal">#FFFFFF</span></div>
        <div class="tm-cswatches" id="tmSubColors">
          <button type="button" class="tm-cswatch on" data-col="#FFFFFF" style="background:#FFFFFF" title="Trắng"></button>
          <button type="button" class="tm-cswatch" data-col="#E5B84B" style="background:#E5B84B" title="Vàng hổ phách"></button>
          <button type="button" class="tm-cswatch" data-col="#4CC38A" style="background:#4CC38A" title="Xanh ngọc"></button>
          <button type="button" class="tm-cswatch" data-col="#79C0FF" style="background:#79C0FF" title="Xanh băng"></button>
          <button type="button" class="tm-cswatch" data-col="#FFB86C" style="background:#FFB86C" title="Cam ấm"></button>
        </div>
      </div>
    </div>
  </div>

  <!-- 5. Kiểm tra dịch & Compare Text 1:1 trực tiếp trên PS5 -->
  <div class="card">
    <div class="card-header">
      <div class="card-title">Thử dịch một câu</div>
    </div>
    <div style="display:flex;gap:8px;flex-wrap:wrap;margin-bottom:8px;" id="tmSamplePills">
      <button type="button" class="tm-pill" data-sample="New Story">Mẫu menu: New Story</button>
      <button type="button" class="tm-pill" data-sample="Kratos: Boy, stay close. The woods ahead are not safe.">Mẫu thoại God of War</button>
      <button type="button" class="tm-pill" data-sample="Jason: Trust?">Mẫu thoại GTA VI</button>
      <button type="button" class="tm-pill" data-sample="Lucia: The only thing that matters is who you know and what you got.">Mẫu OCR GTA VI dài</button>
    </div>
    <div class="hc-bar" style="margin-bottom:8px;">
      <input type="text" class="hc-input" id="tmTestInput" value="Kratos: Boy, stay close. The woods ahead are not safe." placeholder="Nhập câu thoại hoặc câu OCR cần kiểm tra trên PS5...">
    </div>
    <div style="display:flex;gap:8px;flex-wrap:wrap;">
      <button type="button" class="hc-btn primary" id="tmBtnTrTest">Dịch thử và hiện lên TV</button>
      <button type="button" class="hc-btn" id="tmBtnTrSpeak">Dịch và đọc</button>
      <button type="button" class="hc-btn" id="tmBtnCmpTest">Tìm trong câu có sẵn</button>
      <button type="button" class="hc-btn" id="tmBtnCmpSuite">Tự kiểm tra</button>
    </div>
    <div class="tm-test-out" id="tmTestOut" hidden></div>
  </div>
  </div>

  <!-- ==================== TAB 2: THUYẾT MINH (#tm) ==================== -->
  <div class="tabpane" data-tab="tm">
  <!-- 1. Chế độ Thuyết minh & Game đã sẵn Tiếng Việt -->
  <div class="card">
    <div class="card-header" style="margin-bottom:8px;">
      <div>
        <div class="card-title">Bạn muốn PS5 làm gì?</div>
        <div class="cheat-note tm-stage-text" style="margin-top:4px;" aria-live="polite">Đang hỏi PS5…</div>
      </div>
      <span class="form-val" id="tmHwBadge" style="color:var(--text-dim);margin-left:auto;">PS5</span>
    </div>
    <div class="tm-preset-grid tm-modes"></div>
  </div>

  <section class="card tm-voice-studio" aria-labelledby="tmVoiceLabel">
    <div class="card-header">
      <div>
        <div class="card-title" id="tmVoiceLabel">Giọng đọc AI tiếng Việt</div>
        <div class="cheat-note"><span>Đang dùng:</span> <b id="tmVoiceNow">–</b></div>
      </div>
      <span class="form-val" id="tmVoiceCount" style="margin-left:auto;"></span>
    </div>
    <div class="tm-mtabs" id="tmModelTabs">
      <button type="button" class="tm-mtab" data-m="all">Tất cả</button>
      <button type="button" class="tm-mtab" data-m="kokoro">Kokoro 24kHz</button>
      <button type="button" class="tm-mtab" data-m="trada">Trà Đá 24kHz</button>
      <button type="button" class="tm-mtab" data-m="piper">Piper VITS</button>
      <button type="button" class="tm-mtab" data-m="vieneu">VieNeu Stream</button>
    </div>
    <div class="tm-vbar">
      <div class="tm-pills" id="tmVoiceFilter">
        <button type="button" class="tm-pill on" data-g="all">Tất cả</button>
        <button type="button" class="tm-pill" data-g="male">Nam</button>
        <button type="button" class="tm-pill" data-g="female">Nữ</button>
      </div>
      <input type="text" class="hc-input" id="tmVoiceSearch" aria-label="Tìm giọng đọc" placeholder="Tìm tên, vùng miền, phong cách…">
    </div>
    <div class="tm-vgrid" id="tmVoiceGrid"></div>
    <div class="voice-try">
      <input type="text" class="hc-input" id="tmSpeakText" maxlength="300" aria-label="Đọc thử giọng" value="Xin chào, đây là giọng đọc thuyết minh trực tiếp trên PlayStation 5.">
      <button type="button" class="hc-btn primary" id="tmSpeakTest">Nghe thử</button>
      <button type="button" class="hc-btn" id="tmStop">Dừng</button>
    </div>
    <div class="voice-levels">
      <div class="form-group">
        <div class="form-label">
          <span>Tốc độ đọc</span>
          <span class="form-val" id="tmSpeedVal">1.00×</span>
        </div>
        <div class="tm-pills" id="tmSpeedPills" style="margin-bottom:8px;">
          <button type="button" class="tm-pill" data-spd="1">100%</button>
          <button type="button" class="tm-pill" data-spd="1.25">125%</button>
          <button type="button" class="tm-pill" data-spd="1.5">150%</button>
          <button type="button" class="tm-pill" data-spd="1.75">175%</button>
          <button type="button" class="tm-pill" data-spd="2">200%</button>
          <button type="button" class="tm-pill" data-spd="2.5">250%</button>
          <button type="button" class="hc-btn" id="tmSpeak">Đọc lại</button>
        </div>
        <input type="range" id="tmSpeed" aria-label="Tốc độ đọc" min="0.5" max="2.5" step="0.05" value="1">
        <div class="cheat-note" style="margin-top:6px;">Thử giọng Trà Đá ở 125–150% cho hội thoại nhanh. Khi còn câu chờ, tốc độ từ 100% có thể tự tăng tối đa 25%, giới hạn 250%.</div>
        <div class="cheat-note" id="tmSpeechStats" aria-live="polite"></div>
      </div>
      <div class="form-group">
        <div class="form-label">
          <span>Âm lượng giọng đọc</span>
          <span class="form-val" id="tmVolumeVal">100%</span>
        </div>
        <input type="range" id="tmVolume" aria-label="Âm lượng giọng đọc" min="0" max="300" step="5" value="100">
      </div>
    </div>
  </section>

  <!-- 2. Vùng đọc chữ trên màn hình -->
  <div class="card">
    <div class="card-header">
      <div class="card-title">Vùng đọc chữ trên màn hình</div>
      <div class="tm-tools">
        <button type="button" class="hc-btn" id="tmAdd">Thêm vùng</button>
        <button type="button" class="hc-btn" id="tmSave">Lưu vùng</button>
        <button type="button" class="hc-btn" id="tmUndo">Hoàn tác</button>
        <button type="button" class="hc-btn primary" id="tmTv">Chỉnh trên TV</button>
      </div>
    </div>
    <div class="tm-hint">Kéo khung quanh khu vực game hiển thị phụ đề</div>
    <div class="tm-stage" id="tmStage">
      <img id="tmImg" alt="" draggable="false">
      <div class="tm-msg" id="tmMsg">Đang kết nối…</div>
      <div class="tm-layer" id="tmLayer"></div>
    </div>
    <div class="cheat-note warn" id="tmDirty" hidden>Có thay đổi chưa lưu — bấm Lưu vùng</div>
    <div class="cheat-note" data-i18n-html="tmHowto">
      Thuyết minh chụp khung hình game trực tiếp trên PS5, nhận dạng chữ trong vùng đã bật rồi đọc bằng giọng AI.
      Kéo góc để đổi cỡ, kéo giữa để di chuyển, hoặc bấm <b>Chỉnh trên TV</b> để chỉnh bằng tay cầm DualSense.
    </div>
    <div class="tm-list" id="tmList"></div>
    <div class="tm-ocr" id="tmOcr" hidden></div>
  </div>

  <!-- 3. Cài đặt nhận dạng & Tốc độ đọc -->
  <div class="card">
    <div class="card-header">
      <div class="card-title">Nhận dạng chữ</div>
    </div>
    <div class="tm-switches">
      <div class="tm-sw">
        <span>Bỏ tên nhân vật ở đầu câu (ví dụ “Kratos:”)</span>
        <label class="switch"><input type="checkbox" id="tmSkipSpeaker" aria-label="Bỏ qua tên nhân vật" checked><span class="slider"></span></label>
      </div>
      <div class="tm-sw">
        <span>Hiện khung vùng đọc trên TV</span>
        <label class="switch"><input type="checkbox" id="tmDebug" aria-label="Hiện khung vùng đọc"><span class="slider"></span></label>
      </div>
    </div>
    <div class="grid-2" style="margin-top:16px;">
      <div class="form-group">
        <div class="form-label">
          <span>Chỉ nhận chữ rõ từ mức</span>
          <span class="form-val" id="tmConfVal">0.68</span>
        </div>
        <input type="range" id="tmConf" aria-label="Độ tin cậy OCR tối thiểu" min="0.3" max="0.99" step="0.01" value="0.68">
      </div>
      <div class="form-group">
        <div class="form-label">Chờ chữ hiện xong (mili giây)</div>
        <input type="number" id="tmStable" aria-label="Chờ chữ đứng yên (ms)" class="hc-input" min="0" max="350" step="10" value="60">
      </div>
    </div>
  </div>

  <!-- 4. Tình trạng hệ thống & Nhật ký -->
  <div class="card">
    <div class="card-header">
      <div class="card-title">Tình trạng hệ thống &amp; nhật ký</div>
      <div class="tm-tools" style="margin-left:auto;">
        <button type="button" class="hc-btn" id="tmClearLog">Xoá nhật ký</button>
      </div>
    </div>
    <div class="tm-stat" id="tmStat"></div>
    <div class="form-label" style="margin:16px 0 8px;">Các dòng đã nhận dạng gần đây</div>
    <div class="tm-log" id="tmLog"></div>
  </div>
  </div>

  <div class="tabpane" data-tab="net">
  <!-- PSVIETHOA: chan DNS. May chu DNS (tu nanoDNS) chay trong tien trinh
       loader; trang nay chi doc / ghi /data/PSVIETHOA/dns.ini qua /api/dns/. -->
  <div class="card">
    <div class="card-header">
      <div class="card-title">Chặn DNS</div>
      <label class="switch" style="margin-left:auto;">
        <input type="checkbox" id="dnsEnabled">
        <span class="slider"></span>
      </label>
    </div>
    <div class="fan-live">
      <div><small>Trạng thái</small><b id="dnsState">--</b></div>
      <div><small>Truy vấn</small><b id="dnsQueries">--</b></div>
      <div><small>Đã chặn</small><b id="dnsBlocked">--</b></div>
      <div><small>Cho qua</small><b id="dnsForwarded">--</b></div>
    </div>
    <div class="cheat-note warn" id="dnsError" hidden></div>
    <div class="cheat-note" data-i18n-html="dnsHowto">
      Máy chủ DNS nhỏ chạy ngay trên PS5 ở <b>127.0.0.1</b>: tên miền trong danh sách chặn
      (mặc định là máy chủ Sony — cập nhật, PSN) bị trả về 0.0.0.0, còn lại hỏi tiếp DNS
      thật. Bật công tắc xong, vào <b>Cài đặt → Mạng → Cài đặt → Thiết lập kết nối Internet</b>,
      chọn mạng đang dùng → <b>Cài đặt nâng cao → Cài đặt DNS: Thủ công</b>, DNS chính
      <b>127.0.0.1</b>. Lưu ý: khi overlay <b>chưa nạp</b> (vừa bật máy) mà DNS vẫn là
      127.0.0.1 thì máy không vào mạng được — không dùng nữa thì đổi DNS về <b>Tự động</b>.
    </div>
  </div>

  <div class="card">
    <div class="card-header">
      <div class="card-title">Danh sách chặn</div>
    </div>
    <div class="form-group">
      <div class="form-label">Tên miền bị chặn — mỗi dòng một mẫu, dùng * cho phần bất kỳ</div>
      <textarea class="dns-text" id="dnsRules" spellcheck="false"></textarea>
    </div>
    <div class="form-group" style="margin-top:12px;">
      <div class="form-label">Ngoại lệ — luôn cho qua dù khớp danh sách chặn</div>
      <textarea class="dns-text" id="dnsExceptions" spellcheck="false" style="min-height:110px;"></textarea>
    </div>
    <div class="form-group" style="margin-top:12px;">
      <div class="form-label">DNS thật để hỏi tiếp (cách nhau bằng dấu phẩy)</div>
      <input type="text" class="hc-input" id="dnsUpstream" spellcheck="false">
    </div>
    <div style="display:flex;gap:10px;margin-top:14px;flex-wrap:wrap;">
      <button type="button" class="hc-btn primary" id="dnsSave">Áp dụng danh sách</button>
      <button type="button" class="hc-btn" id="dnsDefaults">Về danh sách mặc định</button>
    </div>
  </div>

  <div class="card">
    <div class="card-header">
      <div class="card-title">Truy vấn gần đây</div>
    </div>
    <div class="dns-recent" id="dnsRecent"></div>
  </div>
  </div>

  <div class="tabpane" data-tab="system">
  <!-- PSVIETHOA: chon ngon ngu. "auto" = theo ngon ngu may PS5 -->
  <div class="card">
    <div class="card-header">
      <div class="card-title">Ngôn ngữ</div>
    </div>
    <div class="segment-group" id="langSegment">
      <button type="button" class="segment-btn" data-val="auto">Tự động (theo máy)</button>
      <button type="button" class="segment-btn" data-val="vi">Tiếng Việt</button>
      <button type="button" class="segment-btn" data-val="en">English</button>
    </div>
    <div class="cheat-note" data-i18n-html="langNote" style="margin-top:10px;">
      <b>Tự động</b>: máy PS5 để tiếng Việt thì hiện tiếng Việt, ngôn ngữ khác thì
      hiện tiếng Anh. Áp dụng cho trang này, menu cheat trong game và thông báo.
      Bấm <b>Lưu và áp dụng lên PS5</b> để đổi.
    </div>
  </div>

  <!-- Unload / Exit Overlay Card -->
  <div class="card" style="border-color: rgba(229, 72, 77, 0.25);">
    <div class="card-header">
      <div class="card-title">Gỡ lớp hiển thị khỏi bộ nhớ</div>
    </div>
    <p style="font-size: 13px; color: var(--text-sec); line-height: 1.55; margin-bottom: 16px;">
      Gỡ hoàn toàn module ra khỏi bộ nhớ của SceShellUI, đóng tiến trình nền và trả lại cổng mạng. Gỡ xong có thể nạp bản ELF mới mà không cần khởi động lại PS5.
    </p>
    <button type="button" class="btn-unload" id="btnUnload" onclick="unloadOverlay()">
      Gỡ khỏi SceShellUI
    </button>
  </div>

  </div>

  <!-- Action Bar -->
  <div class="action-bar">
    <button class="btn-save" id="btnSave">Lưu và áp dụng lên PS5</button>
    <button class="btn-reset" id="btnReset">Về mặc định</button>
  </div>
</div>

<div class="toast" id="toast">Đã áp dụng xong</div>

<script>
/* ---------- PSVIETHOA: song ngu Viet / Anh ----------
   Tieng Viet la goc trong HTML. May PS5 khong de tieng Viet (hoac ep "en"
   trong cai dat) thi doi sang tieng Anh. Ngon ngu lay tu /api/config (truong
   "lang") — payload quyet dinh, trang chi lam theo. */
let LANG = 'vi';
let LANG_SETTING_LOADED = 'auto';

const EN = {
  /* translation and narration */
  'Dịch và thuyết minh': 'Translation and narration',
  'Đang hỏi PS5…': 'Asking the PS5…',
  'Bạn muốn PS5 làm gì?': 'What should the PS5 do?',
  'Mọi thứ chạy ngay trên PS5, không cần mạng. Thay đổi được lưu ngay, lần sau bật máy vẫn giữ nguyên.': 'Everything runs on the PS5, no internet needed. Changes are saved right away and kept for next time.',
  'Quét mã để mở trang này trên điện thoại cùng Wi-Fi. Không bắt buộc: menu trên TV cũng có các mục chính.': 'Scan to open this page on a phone on the same Wi-Fi. Optional: the TV menu has the main settings too.',
  'Game có trong danh sách': 'Games in the list',
  'Câu của game này': 'Lines for this game',
  'Lấy từ câu có sẵn': 'From ready-made lines',
  'AI vừa dịch': 'Translated by AI',
  'Câu dịch sẵn theo game': 'Ready-made lines by game',
  'Tự chọn theo game': 'Choose by game',
  'AI dịch trên PS5': 'AI translation on the PS5',
  'Dùng AI cho câu chưa có sẵn': 'Use AI for lines that are not ready-made',
  'PS5 tìm trong câu có sẵn và câu đã lưu trước, không thấy mới dùng AI. Tắt AI thì câu lạ không được dịch.': 'The PS5 looks in the ready-made and saved lines first and uses AI only for the rest. Without AI, unknown lines are not translated.',
  'Cách xưng hô': 'Form of address',
  'Tự nhiên': 'Natural',
  'Cha / con': 'Father / child',
  'Ta / ngươi': 'Archaic',
  'Tôi / bạn': 'Neutral',
  'Đổi từ AI hay dịch sai': 'Replace words the AI gets wrong',
  'Viết từ=từ thay thế, cách nhau bằng dấu chấm phẩy, tối đa 16 cặp. Phân biệt chữ hoa và chữ thường.': 'Write word=replacement, separated by semicolons, up to 16 pairs. Case matters.',
  'Câu đã lưu': 'Saved lines',
  'Câu AI đã dịch được lưu vào PS5 để lần sau hiện ngay. Xóa nếu bạn thấy câu dịch sai, AI sẽ dịch lại. Câu có sẵn theo game không bị xóa.': 'Lines the AI translated are saved on the PS5 and shown at once next time. Delete them if a translation is wrong and the AI will redo it. Ready-made lines stay.',
  'Xóa câu của game này': 'Delete this game\'s lines',
  'Xóa tất cả': 'Delete all',
  'Đặt đè lên chữ gốc của game (tắt: đặt ở cuối màn hình)': 'Place over the game\'s own text (off: bottom of the screen)',
  'Hiện thêm câu gốc ở phía trên': 'Also show the original line above',
  'Nền đen (100% là đen kịt)': 'Black background (100% is solid)',
  'Vị trí: cao hay thấp': 'Position: higher or lower',
  'Thử dịch một câu': 'Try a translation',
  'Dịch thử và hiện lên TV': 'Translate and show on TV',
  'Dịch và đọc': 'Translate and read',
  'Tìm trong câu có sẵn': 'Search ready-made lines',
  'Tự kiểm tra': 'Self-check',
  'Bỏ tên nhân vật ở đầu câu (ví dụ “Kratos:”)': 'Skip the character name at the start (such as “Kratos:”)',
  'Hiện khung vùng đọc trên TV': 'Show the reading area on the TV',
  'Chỉ nhận chữ rõ từ mức': 'Only accept text at least this clear',
  'Chờ chữ hiện xong (mili giây)': 'Wait for the text to finish (milliseconds)',
  'Chưa lưu: hãy chọn một chế độ để bật trước': 'Not saved: choose a mode to switch on first',
  'Đã đổi nhưng PS5 không lưu được. Kiểm tra dung lượng trống.': 'Changed, but the PS5 could not save it. Check free space.',
  'Chỉ phụ đề': 'Subtitles only',
  'Chỉ giọng đọc': 'Voice only',
  'Game có sẵn tiếng Việt': 'Vietnamese game',
  'Tắt': 'Off',
  'Hiện phụ đề tiếng Việt và đọc thành tiếng.': 'Shows Vietnamese subtitles and reads them aloud.',
  'Hiện phụ đề tiếng Việt, không đọc.': 'Shows Vietnamese subtitles, no voice.',
  'Đọc bản dịch thành tiếng, không hiện phụ đề.': 'Reads the translation aloud, no subtitles.',
  'Game đã có phụ đề tiếng Việt: chỉ đọc thành tiếng.': 'The game has Vietnamese subtitles: only read them.',
  'Dịch và đọc đang tắt, bộ nhớ trả hết cho game.': 'Translation and voice are off. The game gets all the memory.',
  'Chưa liên lạc được với PSVietHoa. Nạp lại tệp ELF trên PS5.': 'PSVietHoa does not answer. Load the ELF file on the PS5 again.',
  'Đang tắt. Chọn một chế độ để bật.': 'Off. Choose a mode to switch on.',
  'Chưa chép đủ tệp vào /data/thuyetminh: {f}': 'Files missing or cut off in /data/thuyetminh: {f}',
  'Lần trước PS5 tắt đột ngột nên phần dịch đang tắt. Chọn một chế độ để bật lại.':
    'The PS5 went down during the last run, so translation is off. Choose a mode to switch it on.',
  'Đang khởi động, chờ vài giây…': 'Starting, a few seconds…',
  'Đang cài dữ liệu dịch mới, không cần mạng…': 'Installing new translation data, no network needed…',
  'Thiếu tệp đọc chữ. Chép lại thư mục models/ocr.': 'Text reader missing. Copy models/ocr again.',
  'Đang nạp câu dịch sẵn của game…': 'Loading ready-made lines for this game…',
  'Tệp AI thiếu hoặc hỏng. Chép lại thư mục models/mt.': 'AI file missing or damaged. Copy models/mt again.',
  'Vào game để bắt đầu.': 'Start a game to begin.',
  'Đang chờ game vào cảnh…': 'Waiting for the game to show a scene…',
  'Đang nạp AI dịch…': 'Loading the AI translator…',
  'Đang nạp giọng đọc…': 'Loading the voice…',
  'Không lưu được câu mới. Kiểm tra dung lượng PS5.': 'New lines cannot be saved. Check free space.',
  'Sẵn sàng đọc.': 'Ready to read.',
  'Vừa lưu câu mới. Đã lưu {n} câu.': 'Saved a new line. {n} lines saved.',
  'Sẵn sàng: {a} câu có sẵn, {n} câu đã lưu.': 'Ready: {a} built-in lines, {n} saved.',
  'Sẵn sàng: AI dịch trên PS5, {n} câu đã lưu.': 'Ready: on-device AI, {n} lines saved.',
  'Game này chưa có câu dịch sẵn. Hãy bật AI dịch.': 'No built-in lines for this game. Turn the AI on.',
  'Đang tắt…': 'Switching off…',
  'Đang bật, chờ vài giây…': 'Switching on, a few seconds…',
  'Chưa đổi được chế độ. Thử lại sau vài giây.': 'The mode did not change. Try again in a few seconds.',
  'Chế độ': 'Mode',
  'Đã bật': 'Switched on',
  'Bật một chế độ để xem số câu đã lưu.': 'Switch on a mode to see the saved lines.',
  'Chưa có câu nào.': 'None yet.',
  'Game này: {n} câu. Tất cả: {a} câu của {g} game.': 'This game: {n} lines. In total: {a} lines from {g} games.',
  'Xóa câu đã lưu của mọi game? AI sẽ dịch lại khi gặp.': 'Delete the saved lines of every game? The AI translates them again when needed.',
  'Xóa câu đã lưu của game này? AI sẽ dịch lại khi gặp.': 'Delete the saved lines of this game? The AI translates them again when needed.',
  'Đã xóa {n} câu': '{n} lines deleted',
  'Không xóa được câu đã lưu': 'Could not delete the saved lines',
  'Cần cập nhật tm_engine.elf': 'tm_engine.elf needs an update',
  'Thiếu tệp AI': 'AI file missing',
  'Không nạp được AI': 'The AI did not load',
  'Đã nạp': 'Loaded',
  'Có sẵn, nạp khi cần': 'Available, loads when needed',
  'Vào game, PS5 sẽ tự chọn câu dịch phù hợp.': 'Start a game and the PS5 picks the matching lines.',
  '{n} câu có sẵn': '{n} ready-made lines',
  'chưa có câu sẵn, dùng AI': 'no ready-made lines, uses AI',
  'Lỗi gần nhất': 'Last error',
  'Đang tắt hoặc đang khởi động': 'Off or starting',
  'Chưa có hình. Chọn một chế độ và vào game.': 'No picture yet. Choose a mode and start a game.',
  'Câu có sẵn': 'Ready-made',
  'Chưa dịch': 'Not translated',
  'Phụ đề tiếng Việt trên màn hình TV': 'Vietnamese subtitles on the TV',
  'Màu chữ phụ đề': 'Text colour',
  'Bảng điều khiển lớp hiển thị trên màn hình PS5': 'On-screen overlay control panel for PS5',
  'Đang chạy trong SceShellUI': 'Running inside SceShellUI',
  'Tổng quan': 'Overview',
  'Mục hiển thị': 'Metrics',
  'Làm mát': 'Cooling',
  'Hệ thống': 'System',
  'Xem trước trên màn hình PS5': 'PS5 screen preview',
  'Kiểu xếp': 'Layout',
  'Mẫu 16:9': 'Sample 16:9', 'Hai cột': 'Two columns', 'Chỉ FPS': 'FPS only', 'Thanh sát mép': 'Edge bar',
  'Kiểu chữ FPS': 'FPS font', 'Thường': 'Regular', 'Đậm': 'Bold',
  'Cổ điển': 'Classic', 'Số điện tử': 'Digital', 'Mục tiêu SoC': 'SoC target',
  'Nhiệt CPU': 'CPU temperature', 'Nhiệt SoC': 'SoC temperature', 'Tốc độ quạt': 'Fan speed',
  'Chờ ngưỡng CPU': 'Waiting for CPU threshold', 'Đang làm mát': 'Extra cooling active',
  'Giới hạn hệ thống': 'System limit', 'Mất tín hiệu cảm biến': 'Sensor unavailable',
  'Chưa xác nhận được mức quạt': 'Fan setting unverified',
  'Đang thử trả quạt về hệ thống': 'Retrying system restore',
  'Dữ liệu màn hình': 'Display flips', 'Tệp FPS': 'FPS file',
  'Chưa có dữ liệu': 'No data', 'Không kết nối': 'Disconnected',
  'Chưa lưu': 'Unsaved', 'Đã áp dụng, chưa xác nhận lưu vào máy.': 'Applied. Storage not confirmed.',
  'Cấu hình đã đổi hoặc đang bận. Tải lại trang.': 'Settings changed or busy. Reload this page.',
  'Không tải được cấu hình. Tải lại trang.': 'Could not load settings. Reload this page.',
  'Mạng': 'Network',
  'Chặn DNS': 'DNS blocking',
  'TRẠNG THÁI': 'STATUS',
  'TRUY VẤN': 'QUERIES',
  'ĐÃ CHẶN': 'BLOCKED',
  'CHO QUA': 'PASSED',
  'Danh sách chặn': 'Block list',
  'Tên miền bị chặn — mỗi dòng một mẫu, dùng * cho phần bất kỳ': 'Blocked domains — one pattern per line, * matches anything',
  'Ngoại lệ — luôn cho qua dù khớp danh sách chặn': 'Exceptions — always allowed even if they match the block list',
  'DNS thật để hỏi tiếp (cách nhau bằng dấu phẩy)': 'Real DNS servers to forward to (comma separated)',
  'Áp dụng danh sách': 'Apply list',
  'Về danh sách mặc định': 'Reset to default list',
  'Truy vấn gần đây': 'Recent queries',
  'Đang chạy': 'Running',
  'Đang tắt': 'Off',
  'Lỗi cổng': 'Port error',
  'Đang khởi động': 'Starting',
  'CHẶN': 'BLOCK',
  'QUA': 'PASS',
  'LỖI': 'FAIL',
  'Chưa có truy vấn nào. Đặt DNS của PS5 về 127.0.0.1 để bắt đầu.': 'No queries yet. Set the PS5 DNS to 127.0.0.1 to start.',
  'Đã áp dụng danh sách chặn': 'Block list applied',
  'Đã bật chặn DNS': 'DNS blocking enabled',
  'Đã tắt chặn DNS': 'DNS blocking disabled',
  'Không lưu được cài đặt DNS': 'Could not save the DNS settings',
  'Kho cheat online': 'Online cheat library',
  'Tên game hoặc mã (PPSA…, CUSA…)': 'Game name or ID (PPSA…, CUSA…)',
  'Tất cả': 'All',
  'Game đang chạy': 'Running game',
  'Gõ tên game hoặc bấm Game đang chạy để tìm cheat.': 'Type a game name or press Running game to find cheats.',
  'Đang tải danh sách cheat…': 'Loading the cheat list…',
  'Không tải được danh sách cheat. Kiểm tra mạng của thiết bị đang mở trang này.': 'Could not load the cheat list. Check the network of the device showing this page.',
  'Không thấy game nào.': 'No games found.',
  'Không có game nào đang chạy.': 'No game is running.',
  'phiên bản': 'versions',
  'ĐANG CHẠY': 'RUNNING',
  'ĐÃ CÓ': 'ON CONSOLE',
  'LỖI ĐÃ BÁO': 'KNOWN ISSUE',
  'Tải về máy': 'Download to console',
  'Tải lại': 'Download again',
  'Thay bản trên máy': 'Replace the copy on console',
  'Tải nguyên kho về máy': 'Download the whole library to the console',
  'Bỏ qua file máy đã có': 'Skip files already on the console',
  'Tải nguyên kho': 'Download everything',
  'Dừng': 'Stop',
  'Tải mọi file cheat của nền tảng đã chọn vào /data/PSVIETHOA/cheat. Trùng tên thì giữ file có nhiều cheat nhất. Đừng đóng trang khi đang tải.': 'Downloads every cheat file for the chosen platform into /data/PSVIETHOA/cheat. When names clash the file with the most cheats is kept. Keep this page open while it runs.',
  'Đang lấy danh sách file…': 'Getting the file list…',
  'Không lấy được danh sách file của kho.': 'Could not get the library file list.',
  'Không có file nào cần tải.': 'Nothing to download.',
  'Tải {n} file về máy?': 'Download {n} files to the console?',
  'Đã xong': 'Done',
  'Đã dừng': 'Stopped',
  'lỗi': 'failed',
  'bỏ qua': 'skipped',

  'Đang tải…': 'Downloading…',
  'Đang tải chi tiết…': 'Loading details…',
  'Không tải được chi tiết phiên bản.': 'Could not load the version details.',
  'Xem thêm': 'Show more',
  'Đã lưu': 'Saved',
  'Tải file thất bại': 'Download failed',
  'Người làm': 'Creator',
  'Ghi chú': 'Notes',
  'Máy đã có file {name}. Ghi đè?': 'The console already has {name}. Overwrite?',
  'NHÃN': 'LABEL',
  'SỐ': 'VALUE',
  'Theo nhiệt': 'By temp',
  'Theo tải': 'By load',
  'Cột dọc': 'Vertical column',
  'Hàng ngang': 'Horizontal row',
  'Tỉ lệ 16:9': '16:9 aspect',
  'Vị trí trên màn hình': 'Screen position',
  'Theo chiều dọc': 'Vertical',
  'Trên': 'Top',
  'Dưới': 'Bottom',
  'Theo chiều ngang': 'Horizontal',
  'Trái': 'Left',
  'Giữa': 'Center',
  'Phải': 'Right',
  'Lề ngang': 'Horizontal margin',
  'Lề dọc': 'Vertical margin',
  'Kiểu dáng và kích thước': 'Style and size',
  'Cỡ chữ': 'Font size',
  'Chiều cao dòng': 'Row height',
  'Độ mờ của nền': 'Background opacity',
  'Màu nền (mặc định tắt)': 'Background color (off by default)',
  'Bam de doi mau': 'Click to change the color',
  'Các mục hiển thị và thứ tự': 'Metrics and order',
  'Dùng ▲ / ▼ để sắp xếp': 'Use ▲ / ▼ to reorder',
  'Ghi đè quạt': 'Fan override',
  'SOC HIỆN TẠI': 'SOC NOW',
  'CPU HIỆN TẠI': 'CPU NOW',
  'QUẠT ĐANG GIỮ SOC': 'FAN HOLDS SOC AT',
  'QUẠT THẬT': 'FAN NOW',
  'MỤC TIÊU': 'TARGET',
  'đang để hệ thống tự lo': 'left to the system',
  '50° · quạt mạnh, máy mát': '50° · loud fan, cool console',
  '70° · cân bằng': '70° · balanced',
  '91° · quạt êm, máy nóng': '91° · quiet fan, hot console',
  'Cheat của game đang chạy': 'Cheats for the running game',
  'Đọc lại file': 'Reload file',
  'Tắt hết': 'Turn all off',
  'Đang đọc…': 'Loading…',
  'Mở menu cheat bằng tay cầm': 'Open the cheat menu with the controller',
  'Tổ hợp nút': 'Button combo',
  'Phải giữ bao lâu mới mở': 'Hold time before it opens',
  '0,8 giây': '0.8 s',
  '1,0 giây': '1.0 s',
  'Đang tắt': 'Off',
  'Phím tắt chỉnh vùng dịch': 'Region editor shortcut',
  'Thời gian giữ phím chỉnh vùng': 'Hold time for the region editor',
  'Trùng với tổ hợp mở menu nên sẽ không chạy. Hãy chọn tổ hợp khác.': 'Same as the menu combo, so it will not work. Pick another one.',
  'Tổ hợp một nút rất dễ bấm nhầm khi chơi. Nên chọn từ hai nút trở lên.': 'A single button is easy to hit by accident. Use two or more.',
  'Chọn tổ hợp mà game của bạn không dùng, vì game vẫn nhận phím. Bấm thêm nút khác khi đang giữ thì không mở. Muốn không đụng gameplay, chỉnh vùng ngay trên trang này ở tab Thuyết minh.': 'Pick a combo your game does not use, because the game still receives it. Pressing any extra button cancels it. To avoid gameplay entirely, edit the regions on this page in the Narration tab.',
  'Gỡ lớp hiển thị khỏi bộ nhớ': 'Unload the overlay from memory',
  'Gỡ hẳn module ra khỏi bộ nhớ của SceShellUI, xoá chữ trên màn hình và trả lại cổng mạng. Gỡ xong có thể nạp bản ELF mới mà không phải khởi động lại máy.':
    'Fully removes the module from SceShellUI memory, clears the on-screen text and frees the network port. Afterwards you can load a new ELF without rebooting.',
  'Gỡ khỏi SceShellUI': 'Unload from SceShellUI',
  'Lưu và áp dụng lên PS5': 'Save and apply to PS5',
  'Về mặc định': 'Reset to defaults',
  'Đã áp dụng xong': 'Applied',
  'Ngôn ngữ': 'Language',
  'Tự động (theo máy)': 'Auto (follow console)',
  /* Ten ngon ngu ghi bang chinh ngon ngu do — co y giu nguyen o ca hai ban. */
  'Tiếng Việt': 'Tiếng Việt',

  /* mo ta tung muc HUD */
  'Số khung hình mỗi giây': 'Frames per second',
  'Nhiệt độ CPU (Zen 2 Tctl)': 'CPU temperature (Zen 2 Tctl)',
  'Tổng tải CPU của cả máy': 'Total CPU load',
  'Xung nhịp nhân CPU': 'CPU core clock',
  'Nhiệt độ GPU (cảm biến SoC)': 'GPU temperature (SoC sensor)',
  'Xung nhịp GPU (RDNA 2)': 'GPU clock (RDNA 2)',
  'Bộ nhớ hệ thống đang dùng': 'System memory in use',
  'Bộ nhớ đồ hoạ đang dùng': 'Graphics memory in use',
  'Nhiệt độ ổ M.2 NVMe': 'M.2 NVMe drive temperature',
  'Tốc độ quay của quạt': 'Fan speed',
  'Điện năng SoC tiêu thụ (W)': 'SoC power draw (W)',
  'Địa chỉ IP của máy trong mạng': 'Console IP address on the network',

  /* chu do JS sinh ra */
  'Đang lưu...': 'Saving...',
  'Đã lưu và áp dụng lên PS5': 'Saved and applied to PS5',
  'Lưu thất bại:': 'Save failed:',
  'Lỗi mạng khi lưu': 'Network error while saving',
  'Đưa toàn bộ thiết lập về mặc định?': 'Reset all settings to defaults?',
  'Đã đưa về mặc định': 'Settings reset to defaults',
  'Đã về mặc định': 'Reset to defaults',
  'Gỡ hẳn lớp hiển thị khỏi bộ nhớ SceShellUI?': 'Fully unload the overlay from SceShellUI memory?',
  'HUD sẽ biến mất khỏi màn hình và cổng mạng được trả lại để nạp ELF mới.':
    'The HUD disappears from the screen and the network port is freed so a new ELF can be loaded.',
  'Đang gỡ...': 'Unloading...',
  'Đã gỡ xong lớp hiển thị': 'Overlay unloaded',
  'Module đã dừng trong SceShellUI. Bộ nhớ đã dọn, cổng mạng đã trả lại.':
    'The module has stopped inside SceShellUI. Memory is cleaned up and the network port is free.',
  'Giờ có thể nạp bản ELF mới mà không cần khởi động lại máy.': 'You can now load a new ELF without rebooting.',
  'Đã gửi lệnh gỡ': 'Unload command sent',
  'ưu tiên mát, quạt sẽ kêu hơn': 'cooling first, the fan will be louder',
  'cân bằng giữa mát và ồn': 'balance between cooling and noise',
  'ưu tiên yên tĩnh, máy sẽ nóng hơn': 'quiet first, the console runs hotter',
  'mở ngay khi đủ nút': 'opens as soon as all buttons are held',
  'Không gọi được dịch vụ cheat': 'Cannot reach the cheat service',
  'Nạp lại file ELF rồi thử lại.': 'Run the ELF again, then retry.',
  'Chưa có game nào đang chạy': 'No game is running yet',
  'Mở game lên là danh sách cheat tự hiện ra đây, không cần nhập gì.':
    'Start a game and its cheat list shows up here automatically.',
  'phiên bản': 'version',
  'không rõ phiên bản': 'unknown version',
  'File cheat khác phiên bản game.': 'The cheat file is for another game version.',
  'Xong': 'Done',
  'Không bật được': 'Could not enable',
  'Lỗi mạng khi đổi cheat': 'Network error while toggling the cheat',
  'Lỗi mạng': 'Network error',
  'Đã đọc lại': 'Reloaded',
  'Đã tắt hết': 'All turned off',
  'Phải chọn ít nhất một nút': 'Pick at least one button',
  'Tay cầm: đã kết nối, tổ hợp phím dùng được.': 'Controller: connected, the button combo works.',
  'Tay cầm: chưa mở được. Thường là do đang ở màn hình chính — vào game là tự mở lại (thử lại mỗi 3 giây).':
    'Controller: not opened yet. Usually because you are on the home screen — it reopens once a game starts (retries every 3 seconds).',
  'Đã đổi ngôn ngữ, đang tải lại trang…': 'Language changed, reloading the page…',
  /* PSVIETHOA: tab Thuyet minh */
  'Thuyết minh': 'Narration',
  'Dịch game': 'Translate',
  'Dịch & Thuyết minh': 'Translate & Narration',
  'Vùng đọc chữ': 'Read regions',
  'Thêm vùng': 'Add region',
  'Lưu vùng': 'Save regions',
  'Hoàn tác': 'Undo',
  'Chỉnh trên TV': 'Edit on TV',
  'Kéo khung xanh lá quanh chỗ game hiện chữ': 'Drag the green box around where the game shows text',
  'Đang kết nối…': 'Connecting…',
  'Dịch vụ thuyết minh chưa chạy — chép thư mục thuyetminh vào /data/ (FTP) rồi nạp lại ELF overlay': 'The narration service is not running — copy the thuyetminh folder to /data/ (FTP), then reload the overlay ELF',
  'Có thay đổi chưa lưu — bấm Lưu vùng': 'Unsaved changes — press Save regions',
  'Cài đặt thuyết minh': 'Narration settings',
  'Bật thuyết minh': 'Enable narration',
  'Khung vùng (debug trên màn hình)': 'Region frames (on-screen debug)',
  'Nhận dạng chữ': 'Text recognition',
  'Giọng đọc': 'Voice',
  'Tốc độ đọc': 'Speech rate',
  'Âm lượng': 'Volume',
  'Độ tin cậy tối thiểu': 'Minimum confidence',
  'Chờ chữ đứng yên (ms)': 'Wait for the text to settle (ms)',
  'Đọc thử giọng': 'Test voice',
  'Giọng đọc AI tiếng Việt': 'Vietnamese AI voices',
  'Đang dùng:': 'In use:',
  'Nam': 'Male',
  'Nữ': 'Female',
  'giọng': 'voices',
  'Nghe thử': 'Listen',
  'Tìm giọng đọc': 'Find a voice',
  'Không có giọng nào khớp bộ lọc hoặc dịch vụ Thuyết minh đang tắt.': 'No voice matches, or the narration is off.',
  'Tình trạng và nhật ký': 'Status and log',
  'Xoá nhật ký': 'Clear log',
  'Chữ đã đọc gần đây': 'Recently read text',
  'Đọc thử': 'Test read',
  'Xoá vùng': 'Delete region',
  'Vùng': 'Region',
  'Phụ đề chính': 'Main subtitles',
  'Tối đa 8 vùng': 'At most 8 regions',
  'Đã lưu vùng': 'Regions saved',
  'Không lưu được vùng': 'Could not save the regions',
  'Chưa kết nối được dịch vụ thuyết minh': 'Not connected to the narration service',
  'Không lưu được cài đặt': 'Could not save the settings',
  'Đã bật chỉnh vùng trên TV — vào game, dùng tay cầm để chỉnh khung': 'On-TV region editor opened — go into the game and use the controller to adjust the box',
  'Không mở được trình chỉnh trên TV': 'Could not open the on-TV editor',
  'Đang đọc thử…': 'Reading…',
  'Không đọc được': 'Could not read',
  'Không thấy chữ nào trong vùng này': 'No text found in this region',
  'Đang đọc thử giọng': 'Playing the test voice',
  'Không đọc thử được': 'Could not play the test',
  'Chụp hình game': 'Game capture',
  'Nhận dạng chữ (OCR)': 'Text recognition (OCR)',
  'Hồ sơ vùng': 'Region profile',
  'Màn hình chính': 'Home screen',
  'Đang chỉnh vùng trên TV': 'Editing regions on the TV',
  'Phiên bản dịch vụ': 'Service version',
  'Chưa có chữ nào được đọc.': 'Nothing has been read yet.',
  'Chưa có vùng nào. Bấm Thêm vùng rồi kéo khung quanh chỗ game hiện chữ.': 'No regions yet. Press Add region, then drag the box around where the game shows text.',
  'giây trước': 's ago',
  'phút trước': 'min ago',
  'giờ trước': 'h ago',
  'Gần nhất': 'Last',
  'Đã xoá nhật ký': 'Log cleared',
};

/* Doan co chu dam xen giua: thay ca khoi theo khoa data-i18n-html. */
const EN_HTML = {
  dnsHowto:
    'A small DNS server runs on the PS5 itself at <b>127.0.0.1</b>: domains on the block list ' +
    '(Sony servers by default — updates, PSN) get 0.0.0.0, everything else is forwarded to a ' +
    'real DNS. After turning it on, go to <b>Settings → Network → Settings → Set Up Internet ' +
    'Connection</b>, pick your network → <b>Advanced Settings → DNS Settings: Manual</b>, primary ' +
    'DNS <b>127.0.0.1</b>. Note: while the overlay is <b>not loaded</b> (right after boot) and DNS ' +
    'is still 127.0.0.1, the console has no internet — set DNS back to <b>Automatic</b> when you ' +
    'stop using it.',
  hcHowto:
    'Files are downloaded by <b>the ' +
    'browser showing this page</b> and sent to the console, saved in <b>/data/PSVIETHOA/cheat</b> ' +
    'as <b>&lt;TITLEID&gt;_&lt;version&gt;</b> — open this page from a PC and the PS5 needs no internet. ' +
    'When a version has several files the cheat engine uses <b>.json</b> first, then <b>.shn</b>, ' +
    'then <b>.mc4</b>; two files with the same extension share one name, so only one can be kept.',
  fanExplain:
    'Choose a <b>CPU threshold</b> and save. At the threshold the overlay requests extra cooling. ' +
    'At 3°C below the threshold or on sensor loss it requests system control. The PS5 sets the actual speed.',
  cheatHowto:
    'Copy cheat files into <b>/data/PSVIETHOA/cheat</b>, named ' +
    '<b>&lt;TITLEID&gt;_&lt;version&gt;.json</b> (or <b>.shn</b>, <b>.mc4</b>) — ' +
    'e.g. <b>PPSA04264_01.005.000.mc4</b>. After replacing a file press ' +
    '<b>Reload file</b>; no need to reload the ELF.',
  menuHowto:
    'In game, hold this combo to open the menu. In the menu: <b>up/down</b> select, ' +
    '<b>X</b> toggle, <b>O</b> close, <b>L1/R1</b> page, <b>triangle</b> reload the file.',
  holdWhy:
    'Plain L1+R1 is a combo that shooters and racing games press constantly. With ' +
    '0 seconds the menu would pop up mid-game — a short hold avoids that.',
  langNote:
    '<b>Auto</b>: Vietnamese when the PS5 is set to Vietnamese, English for any ' +
    'other language. Applies to this page, the in-game cheat menu and notifications. ' +
    'Press <b>Save and apply to PS5</b> to switch.',
  tmHowto:
    'Narration runs on the PS5 itself: it captures the game frame, recognises the text inside the ' +
    'enabled regions and reads it aloud with the chosen voice. Drag a corner to resize, drag the ' +
    'middle to move, press <b>✕</b> to delete. <b>Edit on TV</b> shows the boxes on the game screen ' +
    'so you can adjust them with the controller. Every game keeps its own set of regions.',
};

function i18nKey(s) { return String(s).replace(/\s+/g, ' ').trim(); }

/* Dich mot chuoi do JS sinh ra. Tieng Viet thi tra nguyen. */
function t(s) {
  if (LANG !== 'en' || s == null) return s;
  if (Object.prototype.hasOwnProperty.call(EN, s)) return EN[s];
  const k = i18nKey(s);
  return Object.prototype.hasOwnProperty.call(EN, k) ? EN[k] : s;
}

/* Dich chu tinh trong trang. Giu ban goc de doi qua lai duoc. */
function applyI18n() {
  document.documentElement.lang = LANG;
  document.querySelectorAll('[data-i18n-html]').forEach(el => {
    if (el.__vi === undefined) el.__vi = el.innerHTML;
    const en = EN_HTML[el.dataset.i18nHtml];
    el.innerHTML = (LANG === 'en' && en) ? en : el.__vi;
  });
  const walker = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
  let n;
  while ((n = walker.nextNode())) {
    if (n.__vi === undefined) {
      const k = i18nKey(n.nodeValue);
      if (!k || !Object.prototype.hasOwnProperty.call(EN, k)) continue;
      n.__vi = n.nodeValue;
    }
    const lead = n.__vi.match(/^\s*/)[0], trail = n.__vi.match(/\s*$/)[0];
    n.nodeValue = LANG === 'en' ? lead + EN[i18nKey(n.__vi)] + trail : n.__vi;
  }
  document.querySelectorAll('[aria-label]').forEach(el => {
    if (el.__viAria === undefined) el.__viAria = el.getAttribute('aria-label');
    el.setAttribute('aria-label', t(el.__viAria));
  });
  document.querySelectorAll('[title]').forEach(el => {
    if (el.__viTitle === undefined) el.__viTitle = el.getAttribute('title');
    el.setAttribute('title', t(el.__viTitle));
  });
}

/* O chon ngon ngu trong tab He thong. */
function paintLangSegment() {
  const seg = document.getElementById('langSegment');
  if (!seg) return;
  const v = currentConfig.language || 'auto';
  seg.querySelectorAll('.segment-btn').forEach(b =>
    b.classList.toggle('active', b.dataset.val === v));
}

function bindLang() {
  const seg = document.getElementById('langSegment');
  if (!seg) return;
  seg.addEventListener('click', (e) => {
    const b = e.target.closest('.segment-btn');
    if (!b) return;
    currentConfig.language = b.dataset.val;
    paintLangSegment();
  });
}
</script>
<script>
const METRIC_DEFS = {
  fps:  { name: 'FPS',  desc: 'Số khung hình mỗi giây', demoVal: '120' },
  cpu:  { name: 'CPU',  desc: 'Nhiệt độ CPU (Zen 2 Tctl)', demoVal: '62°C' },
  load: { name: 'LOAD', desc: 'Tổng tải CPU của cả máy', demoVal: '28%' },
  cclk: { name: 'CCLK', desc: 'Xung nhịp nhân CPU', demoVal: '3500 MHz' },
  gpu:  { name: 'GPU',  desc: 'Nhiệt độ GPU (cảm biến SoC)', demoVal: '66°C' },
  gclk: { name: 'GCLK', desc: 'Xung nhịp GPU (RDNA 2)', demoVal: '2233 MHz' },
  ram:  { name: 'RAM',  desc: 'Bộ nhớ hệ thống đang dùng', demoVal: '4.8/16 GB' },
  vram: { name: 'VRAM', desc: 'Bộ nhớ đồ hoạ đang dùng', demoVal: '3.4 GB' },
  ssd:  { name: 'SSD',  desc: 'Nhiệt độ ổ M.2 NVMe', demoVal: '44°C' },
  fan:  { name: 'FAN',  desc: 'Tốc độ quay của quạt', demoVal: '38%' },
  pwr:  { name: 'PWR',  desc: 'Điện năng SoC tiêu thụ (W)', demoVal: '185 W' },
  ip:   { name: 'IP',   desc: 'Địa chỉ IP của máy trong mạng', demoVal: '192.168.1.105' }
};

let currentConfig = {
  enabled: true,
  pos_v: 0,
  pos_h: 1,
  offset_x: 12, offset_y: 0, font_size: 20, bar_height: 28, hud_font: 0, layout: 4,
  fan_auto: false, fan_target: 70, bg_visible: true, bg_color: '#000000', bg_opacity: 0.55,
  order: Object.keys(METRIC_DEFS), metrics: {}
};
for (const k of currentConfig.order) currentConfig.metrics[k] = {
  enabled:['fps','cpu','gpu','fan'].includes(k),
  color:({cpu:'#9FE390',gpu:'#CAB2FF',fan:'#FFC578'})[k] || '#68D4FF',
  value_color:k === 'fps' ? '#7CEECF' : '#F4F9FF', value_auto:true
};

/* Muc tu doi mau so lieu theo muc nhiet / tai, va chu tren nut bat/tat. */
const LEVELED = { cpu: 'Theo nhiệt', gpu: 'Theo nhiệt', ssd: 'Theo nhiệt', load: 'Theo tải' };

function renderMetricsList() {
  const container = document.getElementById('metricsList');
  container.innerHTML = '';

  currentConfig.order.forEach((key, index) => {
    const def = METRIC_DEFS[key];
    const mCfg = currentConfig.metrics[key];
    const row = document.createElement('div');
    row.className = 'metric-row mrow2';
    row.innerHTML = `
      <div class="metric-left">
        <div class="order-badge">#${index + 1}</div>
        <div class="metric-info">
          <h4>${def.name}</h4>
          <span>${t(def.desc)}</span>
        </div>
      </div>
      <div class="metric-ctrl">
        <button class="btn-reorder" data-dir="up" data-idx="${index}" ${index === 0 ? 'disabled' : ''}>▲</button>
        <button class="btn-reorder" data-dir="down" data-idx="${index}" ${index === currentConfig.order.length - 1 ? 'disabled' : ''}>▼</button>
        <label class="switch">
          <input type="checkbox" data-key="${key}" ${mCfg.enabled ? 'checked' : ''}>
          <span class="slider"></span>
        </label>
      </div>
      <div class="metric-colors">
        <div class="color-input-wrapper color-pair">
          <small>${t('NHÃN')}</small>
          <button type="button" class="swatch" data-key="${key}" style="background:${mCfg.color}" title="Bam de doi mau"></button>
          <input type="text" class="color-hex" data-key="${key}" value="${mCfg.color}" maxlength="7">
        </div>
        <div class="color-input-wrapper color-pair ${LEVELED[key] && mCfg.value_auto !== false ? 'off' : ''}" data-vpair="${key}">
          <small>${t('SỐ')}</small>
          <button type="button" class="swatch" data-vkey="${key}" style="background:${mCfg.value_color || '#FFD93D'}" title="Bam de doi mau"></button>
          <input type="text" class="color-hex" data-vkey="${key}" value="${mCfg.value_color || '#FFD93D'}" maxlength="7">
        </div>
        ${LEVELED[key] ? `<button type="button" class="lvl-btn ${mCfg.value_auto !== false ? 'on' : ''}" data-lkey="${key}">${t(LEVELED[key])}</button>` : ''}
      </div>
    `;
    container.appendChild(row);
  });

  // Attach event handlers
  container.querySelectorAll('input[type="checkbox"]').forEach(cb => {
    cb.addEventListener('change', (e) => {
      currentConfig.metrics[e.target.dataset.key].enabled = e.target.checked;
      updatePreview();
    });
  });

  /* PSVIETHOA: mau so lieu. Bam o mau la tu dong tat "theo muc" de mau
     vua chon thay ngay. */
  const setValueColor = (key, hex) => {
    currentConfig.metrics[key].value_color = hex;
    const sw = container.querySelector(`button.swatch[data-vkey="${key}"]`);
    if (sw) sw.style.background = hex;
    if (LEVELED[key] && currentConfig.metrics[key].value_auto !== false) {
      currentConfig.metrics[key].value_auto = false;
      const lb = container.querySelector(`.lvl-btn[data-lkey="${key}"]`);
      if (lb) lb.classList.remove('on');
      const pair = container.querySelector(`[data-vpair="${key}"]`);
      if (pair) pair.classList.remove('off');
    }
    updatePreview();
  };
  container.querySelectorAll('button.swatch[data-vkey]').forEach(sw => {
    sw.addEventListener('click', (e) => {
      const key = e.currentTarget.dataset.vkey;
      const cur = (currentConfig.metrics[key].value_color || '#FFD93D').toUpperCase();
      const i = SWATCH_PALETTE.indexOf(cur);
      const hex = SWATCH_PALETTE[(i + 1) % SWATCH_PALETTE.length];
      container.querySelector(`input.color-hex[data-vkey="${key}"]`).value = hex;
      setValueColor(key, hex);
    });
  });
  container.querySelectorAll('input.color-hex[data-vkey]').forEach(inp => {
    inp.addEventListener('input', (e) => {
      let val = e.target.value.trim();
      if (!val.startsWith('#')) val = '#' + val;
      if (/^#[0-9A-Fa-f]{6}$/.test(val)) setValueColor(e.target.dataset.vkey, val.toUpperCase());
    });
  });
  container.querySelectorAll('.lvl-btn[data-lkey]').forEach(b => {
    b.addEventListener('click', (e) => {
      const key = e.currentTarget.dataset.lkey;
      const on = currentConfig.metrics[key].value_auto === false;
      currentConfig.metrics[key].value_auto = on;
      e.currentTarget.classList.toggle('on', on);
      const pair = container.querySelector(`[data-vpair="${key}"]`);
      if (pair) pair.classList.toggle('off', on);
      updatePreview();
    });
  });

  container.querySelectorAll('button.swatch[data-key]').forEach(sw => {
    sw.addEventListener('click', (e) => {
      const key = e.target.dataset.key;
      const cur = (currentConfig.metrics[key].color || '').toUpperCase();
      const i = SWATCH_PALETTE.indexOf(cur);
      const hex = SWATCH_PALETTE[(i + 1) % SWATCH_PALETTE.length];
      currentConfig.metrics[key].color = hex;
      e.target.style.background = hex;
      container.querySelector(`input.color-hex[data-key="${key}"]`).value = hex;
      updatePreview();
    });
  });

  container.querySelectorAll('input.color-hex[data-key]').forEach(inp => {
    inp.addEventListener('input', (e) => {
      const key = e.target.dataset.key;
      let val = e.target.value.trim();
      if (!val.startsWith('#')) val = '#' + val;
      if (/^#[0-9A-Fa-f]{6}$/.test(val)) {
        currentConfig.metrics[key].color = val.toUpperCase();
        const sw = container.querySelector(`button.swatch[data-key="${key}"]`);
        if (sw) sw.style.background = val;
        updatePreview();
      }
    });
  });

  container.querySelectorAll('.btn-reorder').forEach(btn => {
    btn.addEventListener('click', (e) => {
      const dir = e.currentTarget.dataset.dir;
      const idx = parseInt(e.currentTarget.dataset.idx, 10);
      const targetIdx = dir === 'up' ? idx - 1 : idx + 1;
      if (targetIdx >= 0 && targetIdx < currentConfig.order.length) {
        const tmp = currentConfig.order[idx];
        currentConfig.order[idx] = currentConfig.order[targetIdx];
        currentConfig.order[targetIdx] = tmp;
        renderMetricsList();
        updatePreview();
      }
    });
  });
}

// Mirror hud::arrange in scene units, then scale the entire canvas including the text.
function updatePreview() {
  const bar = document.getElementById('previewBar');
  const preview = document.getElementById('previewContainer');
  const c = currentConfig, fs = c.font_size;
  bar.textContent = '';
  if (!c.enabled || !preview.clientWidth) return;
  const keys = c.layout === 3 ? ['fps'] : c.order.filter(k => c.metrics[k].enabled);
  if (!keys.length) return;
  bar.style.transform = 'scale(' + preview.clientWidth / 1920 + ')';
  bar.style.fontSize = fs + 'px';
  bar.style.lineHeight = '1.28';
  bar.style.fontWeight = [400,700,900,700][c.hud_font] || 700;
  bar.style.fontStyle = c.hud_font === 2 ? 'italic' : 'normal';
  const edge = c.layout === 4, strip = c.layout === 1 || edge;
  const ox = edge ? 8 : Math.min(400, Math.max(0,c.offset_x));
  const available = 1920 - 2*ox, gap = 0.35*fs, gutter = 0.80*fs;
  const lengths = {fps:3,cpu:5,load:5,cclk:9,gpu:5,gclk:9,ram:10,vram:7,ssd:5,fan:5,pwr:6,ip:15};
  const items = keys.map(k => ({k, title:METRIC_DEFS[k].name.length*fs*0.70, value:lengths[k]*fs*0.60}));
  const width = (list, prop) => Math.max(0, ...list.map(i => i[prop]));
  const cols = [items.filter((_,i) => !(i%2)),items.filter((_,i) => i%2)];
  const grid = c.layout === 2 && cols.reduce((w,col) =>
    w + width(col,'title') + width(col,'value') + gap,gutter) <= available;
  const widths = [0];
  let row = 0;
  items.forEach((it,i) => {
    const col = grid ? cols[i%2] : items;
    it.dx = (strip ? it.title : width(col,'title')) + gap;
    const w = it.dx + (strip ? it.value : width(col,'value'));
    if (!strip) row = grid ? Math.floor(i/2) : i;
    else if (widths[row] && widths[row]+gutter+w > available) row++;
    it.row = row;
    it.x = widths[row] ? widths[row]+gutter : 0;
    widths[row] = it.x+w;
  });
  const rowH = edge ? 1.28*fs : Math.max(1.28*fs, c.bar_height), h = widths.length*rowH, w = Math.max(...widths);
  const align = c.pos_h / 2;
  const x = ox + (available-w)*align, inset = edge ? 0 : Math.max(0, Math.min(200,c.offset_y,1080-h));
  const y = c.pos_v ? 1080-h-inset : inset;
  function place(tag, x, y, color, text, w, h) {
    const el = document.createElement(tag);
    el.style.left = x+'px'; el.style.top = y+'px';
    if (tag === 'i') {
      el.style.backgroundColor = color;
      el.style.width = w+'px'; el.style.height = h+'px';
    } else { el.style.color = color; el.textContent = text; }
    bar.appendChild(el);
    return el;
  }
  if (c.bg_visible) {
    place('i',edge ? x-8 : x-12,edge ? y : y-6,c.bg_color,'',edge ? w+16 : w+24,edge ? h : h+12).style.opacity = c.bg_opacity;
  }
  items.forEach((it,i) => {
    const key = it.k, cfg = c.metrics[key], def = METRIC_DEFS[key];
    const left = x + it.x + (strip ? (w-widths[it.row])*align : 0);
    const top = y + it.row*rowH + (rowH-fs*1.28)/2;
    if (edge && i && items[i-1].row === it.row)
      place('i',left-.4*fs,top+.28*fs,'#FFFFFF','',1,.72*fs).style.opacity = .43;
    place('span',left,top,cfg.color,def.name);
    let color = cfg.value_color;
    if (LEVELED[key] && cfg.value_auto) {
      const n = parseFloat(def.demoVal), load = key === 'load';
      color = n < (load ? 40 : 60) ? '#7CEECD' : n < 70 ? '#FFD17E' : n < (load ? 90 : 80) ? '#FF9744' : '#FF5656';
    }
    if (key !== 'fps' || c.hud_font !== 3) {
      place('span',left+it.dx,top,color,def.demoVal);
      return;
    }
    const seg = [[1,0,4,1],[5,1,1,4],[5,6,1,4],[1,10,4,1],[0,6,1,4],[0,1,1,4],[1,5,4,1]];
    const unit = fs*0.085;
    Array.from(def.demoVal).forEach((d,i) => seg.forEach(([dx,dy,dw,dh],j) => {
      if ([63,6,91,79,102,109,125,7,127,111][d] & (1<<j))
        place('i',left+it.dx+(8*i+dx)*unit,top+(1.28*fs-11*unit)/2+dy*unit,color,'',dw*unit,dh*unit);
    }));
  });
}

function paintRange(input) {
  if (!input || input.type !== 'range') return;
  const min = Number(input.getAttribute('min'));
  const span = Number(input.getAttribute('max')) - min;
  if (!(span > 0)) return;
  const level = Math.min(100, Math.max(0, (input.value - min) * 100 / span)).toFixed(2) + '%';
  if (input.style.getPropertyValue('--level') !== level) input.style.setProperty('--level', level);
}
document.addEventListener('input', event => paintRange(event.target));
document.querySelectorAll('input[type="range"]').forEach(paintRange);

function syncInputsFromConfig() {
  document.getElementById('inputHud').checked = currentConfig.enabled;
  document.querySelectorAll('#fontSegment .segment-btn').forEach(btn => {
    btn.classList.toggle('active', +btn.dataset.val === currentConfig.hud_font);
  });
  document.querySelectorAll('#layoutSegment .segment-btn').forEach(btn => {
    btn.classList.toggle('active', parseInt(btn.dataset.val, 10) === (currentConfig.layout | 0));
  });
  document.querySelectorAll('#posVSegment .segment-btn').forEach(btn => {
    btn.classList.toggle('active', parseInt(btn.dataset.val, 10) === currentConfig.pos_v);
  });
  document.querySelectorAll('#posHSegment .segment-btn').forEach(btn => {
    btn.classList.toggle('active', parseInt(btn.dataset.val, 10) === currentConfig.pos_h);
  });

  document.getElementById('inputOffsetX').value = currentConfig.offset_x;
  document.getElementById('valOffsetX').textContent = `${currentConfig.offset_x} px`;
  document.getElementById('inputOffsetY').value = currentConfig.offset_y;
  document.getElementById('valOffsetY').textContent = `${currentConfig.offset_y} px`;

  document.getElementById('inputFontSize').value = currentConfig.font_size;
  document.getElementById('valFontSize').textContent = `${currentConfig.font_size} pt`;
  document.getElementById('inputBarHeight').value = currentConfig.bar_height;
  document.getElementById('valBarHeight').textContent = `${currentConfig.bar_height} px`;

  document.getElementById('inputBgOpacity').value = Math.round(currentConfig.bg_opacity * 100);
  document.getElementById('valBgOpacity').textContent = `${Math.round(currentConfig.bg_opacity * 100)}%`;

  document.getElementById('inputBgColor').style.background = currentConfig.bg_color;
  document.getElementById('inputBgColorHex').value = currentConfig.bg_color.toUpperCase();
  document.getElementById('inputBgVisible').checked = currentConfig.bg_visible;
  const fanSwitch = document.getElementById('inputFanAuto');
  if (fanSwitch) fanSwitch.checked = !!currentConfig.fan_auto;
  if (typeof fanPaint === 'function') { fanPaint(); fanPollTelemetry(); }
  if (typeof cheatPaint === 'function') { cheatPaint(); cheatRefresh(); padRefresh(); }
  document.querySelectorAll('input[type="range"]').forEach(paintRange);

  renderMetricsList();
  updatePreview();
}

function bindControls() {
  document.getElementById('inputHud').addEventListener('change', e => {
    currentConfig.enabled = e.target.checked;
    updatePreview();
  });
  for (const [id,key] of [['fontSegment','hud_font'],['layoutSegment','layout'],['posVSegment','pos_v'],['posHSegment','pos_h']]) {
    const group = document.getElementById(id);
    group.addEventListener('click', e => {
      const btn = e.target.closest('.segment-btn');
      if (!btn) return;
      currentConfig[key] = +btn.dataset.val;
      group.querySelectorAll('.segment-btn').forEach(b => b.classList.toggle('active',b === btn));
      updatePreview();
    });
  }

  document.getElementById('inputOffsetX').addEventListener('input', (e) => {
    currentConfig.offset_x = parseFloat(e.target.value);
    document.getElementById('valOffsetX').textContent = `${currentConfig.offset_x} px`;
    updatePreview();
  });

  document.getElementById('inputOffsetY').addEventListener('input', (e) => {
    currentConfig.offset_y = parseFloat(e.target.value);
    document.getElementById('valOffsetY').textContent = `${currentConfig.offset_y} px`;
    updatePreview();
  });

  document.getElementById('inputFontSize').addEventListener('input', (e) => {
    currentConfig.font_size = parseInt(e.target.value, 10);
    document.getElementById('valFontSize').textContent = `${currentConfig.font_size} pt`;
    updatePreview();
  });

  document.getElementById('inputBarHeight').addEventListener('input', (e) => {
    currentConfig.bar_height = parseFloat(e.target.value);
    document.getElementById('valBarHeight').textContent = `${currentConfig.bar_height} px`;
    updatePreview();
  });

  document.getElementById('inputBgOpacity').addEventListener('input', (e) => {
    currentConfig.bg_opacity = parseFloat(e.target.value) / 100.0;
    document.getElementById('valBgOpacity').textContent = `${e.target.value}%`;
    updatePreview();
  });

  document.getElementById('inputBgColor').addEventListener('click', (e) => {
    const cur = (currentConfig.bg_color || '').toUpperCase();
    const i = SWATCH_PALETTE.indexOf(cur);
    const hex = SWATCH_PALETTE[(i + 1) % SWATCH_PALETTE.length];
    currentConfig.bg_color = hex;
    e.target.style.background = hex;
    document.getElementById('inputBgColorHex').value = hex;
    updatePreview();
  });
  document.getElementById('inputBgColorHex').addEventListener('input', (e) => {
    let val = e.target.value.trim();
    if (!val.startsWith('#')) val = '#' + val;
    if (/^#[0-9A-Fa-f]{6}$/.test(val)) {
      currentConfig.bg_color = val.toUpperCase();
      document.getElementById('inputBgColor').style.background = val;
      updatePreview();
    }
  });

  document.getElementById('inputBgVisible').addEventListener('change', (e) => {
    currentConfig.bg_visible = e.target.checked;
    updatePreview();
  });

  window.addEventListener('resize', updatePreview);
  document.getElementById('btnSave').addEventListener('click', saveConfigToServer);
  document.getElementById('btnReset').addEventListener('click', resetConfig);
}

/* ok = false thi doi sang mau do va hien lau hon: loi cua tab Cheat ("sai ban
   game, khong ghi") la thu nguoi dung phai doc het, khong phai bao thanh cong
   luot qua. */
function showToast(msg, ok) {
  const toast = document.getElementById('toast');
  toast.textContent = msg;
  toast.classList.toggle('bad', ok === false);
  toast.classList.add('show');
  clearTimeout(showToast._t);
  showToast._t = setTimeout(() => toast.classList.remove('show'),
                            ok === false ? 6000 : 2800);
}

async function loadConfigFromServer() {
  try {
    const res = await fetch('/api/config', {cache:'no-store'});
    if (!res.ok) throw Error();
    const data = await res.json();
    currentConfig = data;
    LANG = data.lang === 'en' ? 'en' : 'vi';
    LANG_SETTING_LOADED = data.language || 'auto';
  } catch (err) {
    currentConfig.revision = 0;
    showToast(t('Không tải được cấu hình. Tải lại trang.'),false);
  }
  syncInputsFromConfig();
  applyI18n();
  paintLangSegment();
}

async function saveConfigToServer() {
  const btn = document.getElementById('btnSave');
  if (btn && btn.disabled) return;
  if (!currentConfig.revision) return showToast(t('Không tải được cấu hình. Tải lại trang.'),false);
  if (btn) {
    btn.disabled = true;
    btn.textContent = t('Đang lưu...');
  }
  try {
    const res = await fetch('/api/config', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(currentConfig)
    });
    if (res.ok) {
      const result = await res.json();
      currentConfig.revision = result.revision;
      setTimeout(fanPollTelemetry, 1100);
      if (!result.saved) return showToast(t('Đã áp dụng, chưa xác nhận lưu vào máy.'),false);
      /* Doi ngon ngu thi tai lai trang: payload da doi g_psvh_lang, trang
         lay lai truong "lang" moi tu /api/config. */
      if ((currentConfig.language || 'auto') !== LANG_SETTING_LOADED) {
        showToast(t('Đã đổi ngôn ngữ, đang tải lại trang…'));
        setTimeout(() => location.reload(), 900);
      } else {
        showToast(t('Đã lưu và áp dụng lên PS5'));
      }
    } else {
      showToast(res.status === 409 ? t('Cấu hình đã đổi hoặc đang bận. Tải lại trang.') : t('Lưu thất bại:') + ' ' + res.status,false);
    }
  } catch (err) {
    showToast(t('Lỗi mạng khi lưu'), false);
  } finally {
    if (btn) {
      setTimeout(() => {
        btn.disabled = false;
        btn.textContent = t('Lưu và áp dụng lên PS5');
      }, 600);
    }
  }
}

async function resetConfig() {
  if (!confirm(t('Đưa toàn bộ thiết lập về mặc định?'))) return;
  try {
    const res = await fetch('/api/reset', { method:'POST' });
    if (!res.ok) return showToast(t('Cấu hình đã đổi hoặc đang bận. Tải lại trang.'),false);
    const result = await res.json();
    await loadConfigFromServer();
    showToast(t(result.saved ? 'Đã đưa về mặc định' : 'Đã áp dụng, chưa xác nhận lưu vào máy.'),result.saved);
  } catch (err) { showToast(t('Lỗi mạng khi lưu'),false); }
}

async function unloadOverlay() {
  if (!confirm(t('Gỡ hẳn lớp hiển thị khỏi bộ nhớ SceShellUI?') + '\n\n' +
               t('HUD sẽ biến mất khỏi màn hình và cổng mạng được trả lại để nạp ELF mới.'))) return;
  const btn = document.getElementById('btnUnload');
  if (btn) {
    btn.disabled = true;
    btn.textContent = t('Đang gỡ...');
  }
  try {
    await fetch('/api/unload', { method: 'POST' });
    showToast(t('Đã gỡ xong lớp hiển thị'));
    setTimeout(() => {
      document.body.innerHTML = '<div style="display:flex;flex-direction:column;align-items:center;justify-content:center;height:100vh;color:#fff;text-align:center;padding:24px;font-family:sans-serif;">' +
        '<div style="width:54px;height:54px;margin:0 auto 16px;border-radius:50%;' + 'border:4px solid #ff5252;position:relative">' + '<div style="position:absolute;left:12px;top:23px;width:26px;height:4px;' + 'background:#ff5252"></div></div>' +
        '<h1 style="color:#00e676;margin-bottom:12px;font-size:24px;">' + t('Đã gỡ xong lớp hiển thị') + '</h1>' +
        '<p style="color:#8b9bb4;max-width:540px;font-size:16px;line-height:1.5;">' + t('Module đã dừng trong SceShellUI. Bộ nhớ đã dọn, cổng mạng đã trả lại.') + '<br><br>' + t('Giờ có thể nạp bản ELF mới mà không cần khởi động lại máy.') + '</p>' +
        '</div>';
    }, 1000);
  } catch (err) {
    showToast(t('Đã gửi lệnh gỡ'));
  }
}

window.addEventListener('DOMContentLoaded', () => {
  bindControls();
  bindLang();
  loadConfigFromServer();
});

/* ---------- PSVIETHOA: chuyen tab ---------- */
(function initTabs() {
  const bar = document.getElementById('tabBar');
  if (!bar) return;
  for (const b of bar.querySelectorAll('button'))
    b.setAttribute('aria-pressed', String(b.classList.contains('on')));
  bar.addEventListener('click', (e) => {
    const btn = e.target.closest('button[data-tab]');
    if (!btn) return;
    const want = btn.dataset.tab;
    for (const b of bar.querySelectorAll('button')) {
      b.classList.toggle('on', b === btn);
      b.setAttribute('aria-pressed', String(b === btn));
    }
    for (const pane of document.querySelectorAll('.tabpane'))
      pane.classList.toggle('on', pane.dataset.tab === want);
    window.scrollTo(0, 0);
    if (want === 'overview') updatePreview();
    if (want === 'overview' || want === 'cooling') setTimeout(fanPollTelemetry, 0);
    /* PSVIETHOA: giu ten tab tren dia chi (#tm ...) de tai lai trang van o
       dung tab, va bao cho tab nao can bat/tat viec nen (luong hinh song). */
    try { history.replaceState(null, '', '#' + want); } catch (err) { /* bo qua */ }
    /* These two pages save every change by themselves. */
    document.querySelector('.action-bar').hidden = want === 'translate' || want === 'tm';
    if (typeof window.psvhTabChanged === 'function') window.psvhTabChanged(want);
  });
  /* Tile "Thuyet Minh" mo thang http://127.0.0.1:8386/#tm. */
  function fromHash() {
    const h = (location.hash || '').replace(/^#/, '');
    if (!/^[a-z]+$/.test(h)) return;
    const b = bar.querySelector('button[data-tab="' + h + '"]');
    if (b && !b.classList.contains('on')) b.click();
  }
  fromHash();
  window.addEventListener('hashchange', fromHash);
})();

/* ---------- PSVIETHOA: kho cheat online ---------- */
const HC_WEB = 'https://hencheats.vercel.app';
/* Web khong tu luu file cheat: nut tai tren web cung lay file o dia chi nay
   (hang so trong ma cua web). Tai y het cach web tai. */
const HC_FILES = 'https://raw.githubusercontent.com/TeeKay87/HEN-Cheats-Collection/master/cheats';
const hc = { entries: null, covers: {}, mode: '', plat: 'All', shown: 30, files: new Set(),
             running: null, open: null, loading: null };
/* File nao (sourceId) dang nam tren may duoi moi ten — nhieu file cung phien
   ban cung dinh dang chi giu duoc MOT ten <TITLE>_<ver>.<ext>. */
function hcSavedMap() { try { return JSON.parse(localStorage.getItem('psvh_hc_saved') || '{}'); } catch (e) { return {}; } }
function hcRemember(name, sid) {
  const m = hcSavedMap(); m[name.toLowerCase()] = sid || '';
  try { localStorage.setItem('psvh_hc_saved', JSON.stringify(m)); } catch (e) {}
}

function hcPlatOf(id) { return /^PPSA/.test(id) ? 'PS5' : /^CUSA/.test(id) ? 'PS4' : 'Other'; }
function hcEsc(v) {
  return String(v == null ? '' : v).replace(/[&<>"']/g, c =>
    ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' })[c]);
}
function hcSetStatus(msg) { const e = document.getElementById('hcStatus'); if (e) e.textContent = msg; }
function hcSaveName(file, sourceId) {
  /* Bo hau to _<ma 8 so hex> giong cach web dat ten khi tai ve. */
  const dot = file.lastIndexOf('.');
  const base = dot < 0 ? file : file.slice(0, dot), ext = dot < 0 ? '' : file.slice(dot);
  const suf = '_' + (sourceId || '');
  if (sourceId && base.endsWith(suf)) return base.slice(0, -suf.length) + ext;
  return base.replace(/_[0-9a-f]{8}$/i, '') + ext;
}
function hcCmpVer(a, b) {
  const pa = String(a).split(/[._]/).map(Number), pb = String(b).split(/[._]/).map(Number);
  for (let i = 0; i < Math.max(pa.length, pb.length); i++) {
    const d = (pa[i] || 0) - (pb[i] || 0);
    if (d) return d;
  }
  return 0;
}

async function hcEnsureCatalog() {
  if (hc.entries) return true;
  if (hc.loading) return hc.loading;
  hcSetStatus(t('Đang tải danh sách cheat…'));
  hc.loading = (async () => {
    try {
      const cat = await (await fetch(`${HC_WEB}/data/catalog.json`)).json();
      hc.entries = cat.entries.filter(e => !e.hidden);
      fetch(`${HC_WEB}/data/covers.json`).then(r => r.json())
        .then(c => { hc.covers = c.titles || {}; hcRender(); }).catch(() => {});
    } catch (e) {
      hcSetStatus(t('Không tải được danh sách cheat. Kiểm tra mạng của thiết bị đang mở trang này.'));
      hc.loading = null;
      return false;
    }
    hc.loading = null;
    if (!(document.getElementById('hcSearch').value || '').trim())
      hcSetStatus(`${hc.entries.length} game · ` + t('Gõ tên game hoặc bấm Game đang chạy để tìm cheat.'));
    return true;
  })();
  return hc.loading;
}

async function hcRefreshFiles() {
  try {
    const d = await (await fetch('/api/cheat/files', { cache: 'no-store' })).json();
    hc.files = new Set((d.files || []).map(f => f.toLowerCase()));
  } catch (e) { /* bo qua */ }
}

async function hcRefreshRunning() {
  try {
    const d = await (await fetch('/api/cheat/state', { cache: 'no-store' })).json();
    hc.running = d && d.title_id ? { id: d.title_id, version: d.version || '' } : null;
  } catch (e) { hc.running = null; }
}

function hcMatches() {
  const q = (document.getElementById('hcSearch').value || '').trim().toLowerCase();
  if (!hc.entries || !q) return [];
  const out = [];
  for (const e of hc.entries) {
    if (hc.plat !== 'All' && hcPlatOf(e.id) !== hc.plat) continue;
    const id = e.id.toLowerCase(), title = (e.title || '').toLowerCase();
    let score = 0;
    if (id === q) score = 100;
    else if (id.startsWith(q)) score = 80;
    else if (title.startsWith(q)) score = 60;
    else if (title.includes(q)) score = 40;
    else if (q.length > 2 && (e.versions || []).some(v => (v.creators || []).join(' ').toLowerCase().includes(q))) score = 10;
    if (score) out.push({ e, score });
  }
  out.sort((a, b) => b.score - a.score || a.e.title.localeCompare(b.e.title));
  return out.map(x => x.e);
}

function hcRender() {
  const box = document.getElementById('hcResults');
  if (!box || !hc.entries) return;
  const q = (document.getElementById('hcSearch').value || '').trim();
  if (!q) { box.innerHTML = ''; return; }
  const list = hcMatches();
  hcSetStatus(list.length ? `${list.length} game` : t('Không thấy game nào.'));
  box.innerHTML = '';
  list.slice(0, hc.shown).forEach(e => {
    const plat = hcPlatOf(e.id);
    const vers = (e.versions || []).slice().sort((a, b) => hcCmpVer(b.version, a.version));
    const creators = Array.from(new Set(vers.flatMap(v => v.creators || []))).slice(0, 2).join(', ');
    const cover = hc.covers[(e.title || '').trim().toLowerCase()];
    const isRun = hc.running && hc.running.id === e.id;
    const g = document.createElement('div');
    g.className = 'hc-game';
    g.innerHTML = `
      <button type="button" class="hc-game-head">
        ${cover ? `<img class="hc-cover" src="${hcEsc(cover)}" alt="" loading="lazy" onerror="this.style.visibility='hidden'">` : '<span class="hc-cover"></span>'}
        <span class="hc-meta">
          <span class="hc-title" style="display:block">${hcEsc(e.title)}</span>
          <span class="hc-sub" style="display:block">${hcEsc(e.id)} · ${vers.length} ${t('phiên bản')}${vers[0] ? ' · ' + hcEsc(vers[0].version) : ''}${creators ? ' · ' + hcEsc(creators) : ''}</span>
        </span>
        ${isRun ? `<span class="hc-run">${t('ĐANG CHẠY')}</span>` : ''}
        <span class="hc-plat ${plat === 'PS4' ? 'ps4' : ''}">${plat}</span>
      </button>
      <div class="hc-detail" hidden></div>`;
    g.querySelector('.hc-game-head').addEventListener('click', () => hcToggle(e, g));
    box.appendChild(g);
    if (hc.open && hc.open.id === e.id) hcToggle(e, g, hc.open.version);
  });
  if (list.length > hc.shown) {
    const more = document.createElement('button');
    more.type = 'button'; more.className = 'hc-btn hc-more'; more.textContent = t('Xem thêm');
    more.addEventListener('click', () => { hc.shown += 30; hcRender(); });
    box.appendChild(more);
  }
}

function hcToggle(e, g, forceVer) {
  const det = g.querySelector('.hc-detail');
  if (!forceVer && !det.hidden) { det.hidden = true; hc.open = null; return; }
  const vers = (e.versions || []).slice().sort((a, b) => hcCmpVer(b.version, a.version));
  let ver = forceVer || (hc.running && hc.running.id === e.id &&
            vers.some(v => v.version === hc.running.version) ? hc.running.version
            : (vers[0] ? vers[0].version : ''));
  hc.open = { id: e.id, version: ver };
  det.hidden = false;
  det.innerHTML = '<div class="hc-vers"></div><div class="hc-files"></div>';
  const vb = det.querySelector('.hc-vers');
  vers.forEach(v => {
    const b = document.createElement('button');
    b.type = 'button';
    b.className = 'hc-btn' + (v.version === ver ? ' on' : '');
    const run = hc.running && hc.running.id === e.id && hc.running.version === v.version;
    b.textContent = v.version + (run ? ' ●' : '');
    b.addEventListener('click', () => hcToggle(e, g, v.version));
    vb.appendChild(b);
  });
  hcShowFiles(e, vers.find(v => v.version === ver), det.querySelector('.hc-files'));
}

async function hcVersionFiles(e, v) {
  if (v.files) return v.files;
  const d = await (await fetch(`${HC_WEB}/data/games/${encodeURIComponent(e.id)}/${encodeURIComponent(v.version)}.json`)).json();
  v.files = (d.files || []).filter(f => !f.hidden && f.path && /^(json|mc4|shn)$/.test(f.format || ''));
  return v.files;
}

async function hcShowFiles(e, v, box) {
  if (!v) return;
  let files = v.files;
  if (!files) {
    box.innerHTML = `<div class="cheat-note">${t('Đang tải chi tiết…')}</div>`;
    try {
      files = await hcVersionFiles(e, v);
    } catch (err) {
      box.innerHTML = `<div class="cheat-note warn">${t('Không tải được chi tiết phiên bản.')}</div>`;
      return;
    }
  }
  box.innerHTML = '';
  files.forEach(f => {
    const name = hcSaveName(f.file, f.sourceId);
    const onDisk = hc.files.has(name.toLowerCase());
    const rec = hcSavedMap()[name.toLowerCase()];
    const have = onDisk && (rec === undefined || rec === (f.sourceId || ''));
    const other = onDisk && !have;
    const cheats = f.cheats || [];
    const row = document.createElement('div');
    row.className = 'hc-file';
    row.innerHTML = `
      <div style="min-width:0">
        <div><span class="hc-fmt">${hcEsc((f.format || '').toUpperCase())}</span>${f.issue ? `<span class="hc-issue">${t('LỖI ĐÃ BÁO')}</span>` : ''}${have ? `<span class="hc-have">${t('ĐÃ CÓ')}</span>` : ''}<b>${hcEsc(name)}</b></div>
        ${(f.creators || []).length ? `<div class="hc-sub">${t('Người làm')}: ${hcEsc(f.creators.join(', '))}</div>` : ''}
        ${f.notes ? `<div class="hc-sub" style="white-space:normal">${t('Ghi chú')}: ${hcEsc(f.notes)}</div>` : ''}
      </div>
      <button type="button" class="hc-btn ${have ? '' : 'primary'}">${have ? t('Tải lại') : other ? t('Thay bản trên máy') : t('Tải về máy')}</button>
      ${cheats.length ? `<div class="hc-cheats">${cheats.slice(0, 10).map(hcEsc).join(' · ')}${cheats.length > 10 ? ` · +${cheats.length - 10}` : ''}</div>` : ''}`;
    const btn = row.querySelector('button');
    btn.addEventListener('click', () => hcDownload(e, f, name, btn));
    box.appendChild(row);
  });
}

async function hcFetchFile(path) {
  const rel = path.split('/').map(encodeURIComponent).join('/');
  /* Thu lai mot lan khi loi mang / qua tai — tai nguyen kho goi hang nghin lan. */
  for (let attempt = 0; attempt < 2; attempt++) {
    try {
      const r = await fetch(`${HC_FILES}/${rel}`);
      if (r.ok) return await r.arrayBuffer();
      if (r.status !== 429 && r.status < 500) throw new Error(String(r.status));
    } catch (err) {
      if (attempt) throw err;
    }
    await new Promise(res => setTimeout(res, 1500));
  }
  throw new Error('fetch');
}

async function hcDownload(e, f, name, btn) {
  if (hc.files.has(name.toLowerCase()) &&
      !confirm(t('Máy đã có file {name}. Ghi đè?').replace('{name}', name))) return;
  const label = btn.textContent;
  btn.disabled = true;
  btn.textContent = t('Đang tải…');
  try {
    const data = await hcFetchFile(f.path);
    const r = await fetch('/api/cheat/upload?name=' + encodeURIComponent(name), {
      method: 'POST', headers: { 'Content-Type': 'application/octet-stream' }, body: data });
    const d = await r.json();
    if (!d.ok) throw new Error(d.msg || 'upload');
    hc.files.add(name.toLowerCase());
    hcRemember(name, f.sourceId);
    showToast(`${t('Đã lưu')} ${name}`);
    if (hc.running && hc.running.id === e.id) {
      await fetch('/api/cheat/reload', { method: 'POST' }).catch(() => {});
      if (typeof cheatRefresh === 'function') cheatRefresh();
    }
    /* Ve lai ca danh sach phien ban: file cung ten khac nguon doi nhan. */
    const box = btn.closest('.hc-files');
    const v = (e.versions || []).find(x => (x.files || []).indexOf(f) >= 0);
    if (box && v) hcShowFiles(e, v, box);
  } catch (err) {
    showToast(`${t('Tải file thất bại')}: ${err.message || err}`, false);
    btn.textContent = label;
  } finally {
    btn.disabled = false;
  }
}

/* ---------- PSVIETHOA: tai nguyen kho ---------- */
const hcBulk = { running: false, stop: false };

/* Danh sach file cua ca kho, lay TU WEB: catalog -> chi tiet tung phien ban
   (6 yeu cau song song). `plat` loc truoc de khoi hoi phien ban khong can. */
async function hcBulkList(plat, onProgress) {
  if (!(await hcEnsureCatalog())) throw new Error('catalog');
  const pairs = [];
  for (const e of hc.entries) {
    const p = hcPlatOf(e.id);
    if (p === 'Other' || (plat !== 'All' && p !== plat)) continue;
    for (const v of e.versions || []) pairs.push([e, v]);
  }
  const out = [];
  let next = 0, seen = 0;
  const worker = async () => {
    while (!hcBulk.stop && next < pairs.length) {
      const [e, v] = pairs[next++];
      try {
        for (const f of await hcVersionFiles(e, v)) out.push({ e, f });
      } catch (err) { /* bo qua phien ban loi, dem o cuoi */ }
      seen++;
      if (onProgress) onProgress(seen, pairs.length);
    }
  };
  await Promise.all(Array.from({ length: 6 }, worker));
  return out;
}

function hcBulkUi(running) {
  document.getElementById('hcBulkGo').hidden = running;
  document.getElementById('hcBulkStop').hidden = !running;
  document.getElementById('hcBulkBar').hidden = false;
}

async function hcBulkRun() {
  if (hcBulk.running) return;
  const st = document.getElementById('hcBulkStatus');
  const bar = document.querySelector('#hcBulkBar i');
  const plat = (document.querySelector('#hcBulkPlat .segment-btn.active') || {}).dataset.val || 'PS5';
  const skip = document.getElementById('hcBulkSkip').checked;
  st.textContent = t('Đang lấy danh sách file…');
  hcBulk.stop = false;
  let list;
  try {
    await hcRefreshFiles();
    list = await hcBulkList(plat, (n, total) => {
      st.textContent = `${t('Đang lấy danh sách file…')} ${n} / ${total}`;
    });
  } catch (e) {
    st.textContent = t('Không lấy được danh sách file của kho.');
    return;
  }
  /* Chi PS5 (PPSA) / PS4 (CUSA) — cheat engine khong dung duoc file PS2.
     Trung ten <TITLE>_<ver>.<ext>: giu file nhieu cheat nhat, file bi bao loi
     xep sau. */
  const score = f => (f.issue ? 0 : 1e6) + (f.cheats || []).length;
  const best = new Map();
  for (const { f } of list) {
    const name = hcSaveName(f.file, f.sourceId);
    const k = name.toLowerCase();
    const cur = best.get(k);
    if (!cur || score(f) > score(cur.f)) best.set(k, { f, path: f.path, name, sid: f.sourceId || '' });
  }
  let jobs = Array.from(best.values());
  const skipped = skip ? jobs.filter(j => hc.files.has(j.name.toLowerCase())).length : 0;
  if (skip) jobs = jobs.filter(j => !hc.files.has(j.name.toLowerCase()));
  if (!jobs.length) { st.textContent = t('Không có file nào cần tải.'); return; }
  if (!confirm(t('Tải {n} file về máy?').replace('{n}', jobs.length))) {
    st.textContent = '';
    return;
  }

  hcBulk.running = true;
  hcBulk.stop = false;
  hcBulkUi(true);
  let done = 0, failed = 0, bytes = 0, next = 0;
  const t0 = Date.now();
  const paint = () => {
    const pct = Math.round((done + failed) * 100 / jobs.length);
    bar.style.width = pct + '%';
    const secs = (Date.now() - t0) / 1000;
    const rate = (done + failed) / Math.max(secs, 1);
    const left = rate > 0 ? Math.round((jobs.length - done - failed) / rate) : 0;
    st.textContent = `${done + failed} / ${jobs.length} · ${(bytes / 1e6).toFixed(1)} MB`
      + (failed ? ` · ${failed} ${t('lỗi')}` : '') + (skipped ? ` · ${skipped} ${t('bỏ qua')}` : '')
      + (left ? ` · ≈ ${Math.floor(left / 60)}:${String(left % 60).padStart(2, '0')}` : '');
  };
  const worker = async () => {
    while (!hcBulk.stop && next < jobs.length) {
      const j = jobs[next++];
      try {
        const data = await hcFetchFile(j.path);
        const r = await fetch('/api/cheat/upload?name=' + encodeURIComponent(j.name), {
          method: 'POST', headers: { 'Content-Type': 'application/octet-stream' }, body: data });
        const d = await r.json();
        if (!d.ok) throw new Error(d.msg || 'upload');
        hc.files.add(j.name.toLowerCase());
        hcRemember(j.name, j.sid);
        bytes += data.byteLength;
        done++;
      } catch (e) {
        failed++;
      }
      paint();
    }
  };
  await Promise.all([worker(), worker(), worker(), worker()]);
  hcBulk.running = false;
  hcBulkUi(false);
  paint();
  st.textContent = `${t(hcBulk.stop ? 'Đã dừng' : 'Đã xong')}: ` + st.textContent;
  showToast(t(hcBulk.stop ? 'Đã dừng' : 'Đã xong'));
  if (hc.running) {
    await fetch('/api/cheat/reload', { method: 'POST' }).catch(() => {});
    if (typeof cheatRefresh === 'function') cheatRefresh();
  }
}

(function initHenBulk() {
  const go = document.getElementById('hcBulkGo');
  if (!go) return;
  go.addEventListener('click', hcBulkRun);
  document.getElementById('hcBulkStop').addEventListener('click', () => { hcBulk.stop = true; });
  document.getElementById('hcBulkPlat').addEventListener('click', (ev) => {
    const b = ev.target.closest('.segment-btn');
    if (!b || hcBulk.running) return;
    document.querySelectorAll('#hcBulkPlat .segment-btn').forEach(x => x.classList.toggle('active', x === b));
  });
  addEventListener('beforeunload', (ev) => { if (hcBulk.running) { ev.preventDefault(); ev.returnValue = ''; } });
})();

(function initHenCheats() {
  const input = document.getElementById('hcSearch');
  if (!input) return;
  input.placeholder = t(input.getAttribute('placeholder'));
  let timer = 0;
  const go = async () => {
    if (!(await hcEnsureCatalog())) return;
    hc.shown = 30;
    hcRender();
  };
  input.addEventListener('focus', () => { hcRefreshFiles(); hcRefreshRunning(); });
  input.addEventListener('input', () => { clearTimeout(timer); timer = setTimeout(go, 250); });
  input.addEventListener('keydown', (ev) => { if (ev.key === 'Enter') { ev.preventDefault(); go(); } });
  document.getElementById('hcPlat').addEventListener('click', (ev) => {
    const b = ev.target.closest('.segment-btn');
    if (!b) return;
    hc.plat = b.dataset.val;
    document.querySelectorAll('#hcPlat .segment-btn').forEach(x => x.classList.toggle('active', x === b));
    go();
  });
  document.getElementById('hcRunning').addEventListener('click', async () => {
    await Promise.all([hcRefreshRunning(), hcRefreshFiles()]);
    if (!hc.running) { hcSetStatus(t('Không có game nào đang chạy.')); return; }
    input.value = hc.running.id;
    hc.plat = 'All';
    document.querySelectorAll('#hcPlat .segment-btn').forEach(x => x.classList.toggle('active', x.dataset.val === 'All'));
    await go();
    const first = document.querySelector('#hcResults .hc-game');
    const det = first && first.querySelector('.hc-detail');
    if (first && det && det.hidden) first.querySelector('.hc-game-head').click();
  });
})();

/* ---------- PSVIETHOA: tab Mang — chan DNS ---------- */
const DNS_DEFAULT_RULES = ['*.playstation.com', '*.playstation.com.*', 'playstation.com',
  '*.playstation.net', '*.playstation.net.*', '*.psndl.net', 'playstation.net', 'psndl.net'];
const DNS_DEFAULT_EXC = ['feature.api.playstation.com', '*.stun.playstation.net',
  'stun.*.playstation.net', 'ena.net.playstation.net', 'post.net.playstation.net',
  'gst.prod.dl.playstation.net'];
const dnsState = { general: [], upstream: [], timeout: '1500', loaded: false };

function dnsParse(text) {
  const out = { general: [], upstream: [], timeout: '1500', rules: [], exceptions: [] };
  let sec = '';
  for (const raw of String(text).split(/\r?\n/)) {
    const line = raw.trim();
    if (!line || line[0] === '#' || line[0] === ';') continue;
    const m = line.match(/^\[(.+)\]$/);
    if (m) { sec = m[1].trim().toLowerCase(); continue; }
    if (sec === 'exceptions' || sec === 'exception') { out.exceptions.push(line.split('=')[0].trim()); continue; }
    const eq = line.indexOf('=');
    if (eq < 0) continue;
    const k = line.slice(0, eq).trim(), v = line.slice(eq + 1).trim();
    if (sec === 'general' || sec === 'settings') out.general.push([k, v]);
    else if (sec === 'upstream' || sec === 'upstreams') {
      if (k.toLowerCase() === 'server') out.upstream.push(v);
      else if (k.toLowerCase() === 'timeout_ms') out.timeout = v;
    } else if (sec === 'overrides' || sec === 'override') {
      out.rules.push(v === '0.0.0.0' ? k : `${k}=${v}`);
    }
  }
  return out;
}

function dnsBuild(enabled) {
  const gen = dnsState.general.filter(([k]) => k.toLowerCase() !== 'enabled');
  const lines = ['# PSVIETHOA: sua tu tab Mang cua trang overlay', '', '[general]',
                 `enabled=${enabled ? 1 : 0}`];
  if (!gen.some(([k]) => k.toLowerCase() === 'bind')) gen.push(['bind', '127.0.0.1']);
  gen.forEach(([k, v]) => lines.push(`${k}=${v}`));
  lines.push('', '[upstream]');
  const ups = (document.getElementById('dnsUpstream').value || '').split(/[,\s]+/).filter(Boolean);
  (ups.length ? ups : ['1.1.1.1', '8.8.8.8']).forEach(u => lines.push(`server=${u}`));
  lines.push(`timeout_ms=${dnsState.timeout || 1500}`, '', '[overrides]');
  (document.getElementById('dnsRules').value || '').split(/\r?\n/).map(x => x.trim()).filter(Boolean)
    .forEach(r => lines.push(r.includes('=') ? r : `${r}=0.0.0.0`));
  lines.push('', '[exceptions]');
  (document.getElementById('dnsExceptions').value || '').split(/\r?\n/).map(x => x.trim()).filter(Boolean)
    .forEach(x => lines.push(x));
  return lines.join('\n') + '\n';
}

async function dnsLoad() {
  try {
    const text = await (await fetch('/api/dns/ini', { cache: 'no-store' })).text();
    const p = dnsParse(text);
    dnsState.general = p.general;
    dnsState.upstream = p.upstream;
    dnsState.timeout = p.timeout;
    dnsState.loaded = true;
    const en = p.general.find(([k]) => k.toLowerCase() === 'enabled');
    document.getElementById('dnsEnabled').checked = !!(en && +en[1]);
    document.getElementById('dnsRules').value = p.rules.join('\n');
    document.getElementById('dnsExceptions').value = p.exceptions.join('\n');
    document.getElementById('dnsUpstream').value = p.upstream.join(', ');
  } catch (e) { /* dich vu chua san sang */ }
}

async function dnsSave(msg) {
  try {
    const r = await fetch('/api/dns/ini', { method: 'POST', headers: { 'Content-Type': 'text/plain' },
      body: dnsBuild(document.getElementById('dnsEnabled').checked) });
    const d = await r.json();
    if (!d.ok) throw new Error(d.msg || '');
    showToast(t(msg));
    setTimeout(dnsPoll, 800);
  } catch (e) {
    showToast(t('Không lưu được cài đặt DNS'), false);
  }
}

async function dnsPoll() {
  const pane = document.querySelector('.tabpane[data-tab="net"]');
  if (!pane || !pane.classList.contains('on')) return;
  if (!dnsState.loaded) await dnsLoad();
  try {
    const d = await (await fetch('/api/dns/status', { cache: 'no-store' })).json();
    const st = document.getElementById('dnsState');
    st.textContent = !d.enabled ? t('Đang tắt') : d.listening ? t('Đang chạy')
                   : d.error ? t('Lỗi cổng') : t('Đang khởi động');
    st.style.color = !d.enabled ? 'var(--text-dim)' : d.listening ? '#7bdc54' : '#ff6b5a';
    document.getElementById('dnsQueries').textContent = d.queries != null ? d.queries : '--';
    document.getElementById('dnsBlocked').textContent = d.blocked != null ? d.blocked : '--';
    document.getElementById('dnsForwarded').textContent = d.forwarded != null ? d.forwarded : '--';
    const er = document.getElementById('dnsError');
    er.hidden = !(d.enabled && d.error);
    er.textContent = d.error || '';
    const rec = document.getElementById('dnsRecent');
    const items = d.recent || [];
    rec.innerHTML = items.length ? items.map(x =>
      `<div class="k${x.k}"><b>${t(x.k === 1 ? 'CHẶN' : x.k === 0 ? 'QUA' : 'LỖI')}</b><span>${hcEsc(x.n)}</span></div>`).join('')
      : `<div class="cheat-note">${t('Chưa có truy vấn nào. Đặt DNS của PS5 về 127.0.0.1 để bắt đầu.')}</div>`;
  } catch (e) { /* bo qua, lan sau thu lai */ }
}

(function initDns() {
  const sw = document.getElementById('dnsEnabled');
  if (!sw) return;
  sw.addEventListener('change', () => dnsSave(sw.checked ? 'Đã bật chặn DNS' : 'Đã tắt chặn DNS'));
  document.getElementById('dnsSave').addEventListener('click', () => dnsSave('Đã áp dụng danh sách chặn'));
  document.getElementById('dnsDefaults').addEventListener('click', () => {
    document.getElementById('dnsRules').value = DNS_DEFAULT_RULES.join('\n');
    document.getElementById('dnsExceptions').value = DNS_DEFAULT_EXC.join('\n');
    document.getElementById('dnsUpstream').value = '1.1.1.1, 8.8.8.8, 77.88.8.8';
  });
  setInterval(dnsPoll, 2000);
  document.getElementById('tabBar').addEventListener('click', () => setTimeout(dnsPoll, 50));
})();

/* ---------- PSVIETHOA: dong ho muc tieu quat ---------- */
let fanLast = null, fanPending = false;
const FAN_MIN = 50, FAN_MAX = 91;
const FAN_ARC_LEN = 314;   // do dai cung ban nguyet trong SVG

function fanPaint() {
  const target = currentConfig.fan_target || 70;
  const ratio = (target - FAN_MIN) / (FAN_MAX - FAN_MIN);
  const arc = document.getElementById('fanArc');
  const big = document.getElementById('fanTargetBig');
  const slider = document.getElementById('inputFanTarget');
  const state = document.getElementById('fanState');
  if (arc) {
    arc.setAttribute('stroke-dashoffset', String(FAN_ARC_LEN * (1 - ratio)));
    /* Mau doc theo NHIET DO may, khong phai theo tieng quat: muc tieu
       thap = may giu mat = xanh lanh; muc tieu cao = may nong = do. */
    arc.setAttribute('stroke',
      ratio < 0.34 ? '#4fd4ff' : ratio < 0.67 ? '#ffd93d' : '#ff6b5a');
  }
  if (big) big.textContent = target + '\u00B0';
  if (slider && Number(slider.value) !== target) slider.value = target;
  paintRange(slider);
  if (state) {
    const pending = fanLast && (fanLast.fan_auto !== !!currentConfig.fan_auto ||
                                 fanLast.fan_threshold !== target);
    state.textContent = pending ? t('Chưa lưu') : currentConfig.fan_auto
      ? t(ratio < 0.34 ? 'ưu tiên mát, quạt sẽ kêu hơn'
        : ratio < 0.67 ? 'cân bằng giữa mát và ồn'
        : 'ưu tiên yên tĩnh, máy sẽ nóng hơn')
      : t('đang để hệ thống tự lo');
  }
}

(function initFan() {
  const sw = document.getElementById('inputFanAuto');
  const slider = document.getElementById('inputFanTarget');
  if (sw) sw.addEventListener('change', (e) => {
    currentConfig.fan_auto = e.target.checked; fanPaint();
  });
  if (slider) slider.addEventListener('input', (e) => {
    currentConfig.fan_target = parseInt(e.target.value, 10); fanPaint();
  });
})();

// One request serves both pages. Keep live hardware state separate from the draft.
async function fanPollTelemetry() {
  const pane = document.querySelector('.tabpane.on');
  if (!pane || !['overview','cooling'].includes(pane.dataset.tab) || document.hidden || fanPending) return;
  fanPending = true;
  const actual = document.getElementById('fanActual');
  const live = document.getElementById('hudLive');
  const put = (id,text) => { document.getElementById(id).textContent = text; };
  try {
    const res = await fetch('/api/telemetry', {cache:'no-store'});
    if (!res.ok) throw Error();
    const d = await res.json();
    fanLast = d;
    const temp = n => n > 0 ? n+'°C' : '--';
    put('fanSocNow',temp(d.soc_c));
    put('fanCpuNow',temp(d.cpu_c));
    put('fanServo',temp(d.fan_target));
    put('fanPctNow',d.fan_pct >= 0 ? d.fan_pct+'%' : '--');
    const states = ['Hệ thống','Chờ ngưỡng CPU','Đang làm mát','Giới hạn hệ thống',
                    'Mất tín hiệu cảm biến','Chưa xác nhận được mức quạt','Đang thử trả quạt về hệ thống'];
    actual.textContent = t(states[d.fan_status] || 'Chưa có dữ liệu') +
      (d.fan_auto ? ' · CPU '+temp(d.fan_threshold) : '');
    actual.style.color = d.fan_status >= 4 ? '#ff836f' : '';
    const source = d.fps_source === 3 ? 'Dữ liệu màn hình' : d.fps_source ? 'Tệp FPS' : 'Chưa có dữ liệu';
    live.textContent = 'FPS '+(d.fps || '--')+' · '+t(source);
  } catch (err) {
    fanLast = null;
    for (const id of ['fanSocNow','fanCpuNow','fanServo','fanPctNow']) put(id,'--');
    actual.textContent = live.textContent = t('Không kết nối');
  } finally {
    fanPending = false;
    fanPaint();
  }
}
setInterval(fanPollTelemetry, 2000);

/* PSVIETHOA: tab Cheat.
   Trang nay KHONG tu doc file cheat. Danh sach den tu dich vu cheat chay trong
   tien trinh loader, qua /api/cheat/state. Game duoc nhan dang TU DONG ben do:
   no do tien trinh eboot.bin moi 2 giay, lay title id bang sceKernelGetAppInfo,
   doc phien ban tu param.json, roi tu tim file cheat khop trong
   /data/PSVIETHOA/cheat. O day chi viec hoi va ve. */
const COMBO_BUTTONS = ['L1', 'R1', 'L2', 'R2', 'L3', 'R3', 'TOUCHPAD',
  'OPTIONS', 'SQUARE', 'TRIANGLE', 'CIRCLE', 'CROSS',
  'UP', 'DOWN', 'LEFT', 'RIGHT'];

function cheatEsc(s) {
  return String(s == null ? '' : s).replace(/[&<>"]/g,
    c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
}

function comboList() {
  return String(currentConfig.cheat_combo || 'L1+R1')
    .toUpperCase().split('+').map(s => s.trim()).filter(Boolean);
}

/* "OFF" (mac dinh) = khong dung phim tat chinh vung. */
function editComboList() {
  return String(currentConfig.edit_combo || 'OFF')
    .toUpperCase().split('+').map(s => s.trim()).filter(b => COMBO_BUTTONS.includes(b));
}

function comboButtons(id, on) {
  const box = document.getElementById(id);
  if (!box) return;
  box.innerHTML = COMBO_BUTTONS.map(b =>
    '<button type="button" class="segment-btn' + (on.includes(b) ? ' active' : '') +
    '" data-btn="' + b + '">' + b + '</button>').join('');
}

function holdText(ms) {
  return ms === 0 ? t('mở ngay khi đủ nút')
    : LANG === 'en' ? (ms / 1000).toFixed(1) + ' s'
    : (ms / 1000).toFixed(1).replace('.', ',') + ' giây';
}

function editComboNote(edit, menu) {
  if (edit.length && edit.length === menu.length && edit.every(b => menu.includes(b)))
    return t('Trùng với tổ hợp mở menu nên sẽ không chạy. Hãy chọn tổ hợp khác.');
  if (edit.length === 1)
    return t('Tổ hợp một nút rất dễ bấm nhầm khi chơi. Nên chọn từ hai nút trở lên.');
  return t('Chọn tổ hợp mà game của bạn không dùng, vì game vẫn nhận phím. Bấm thêm nút khác khi đang giữ thì không mở. Muốn không đụng gameplay, chỉnh vùng ngay trên trang này ở tab Thuyết minh.');
}

function renderComboPicker() {
  const edit = editComboList();
  comboButtons('comboPicker', comboList());
  comboButtons('editComboPicker', edit);
  const val = document.getElementById('editComboVal');
  if (val) val.textContent = edit.length ? edit.join(' + ') : t('Đang tắt');
  const note = document.getElementById('editComboNote');
  if (note) note.textContent = editComboNote(edit, comboList());
}

function cheatPaint() {
  const sw = document.getElementById('inputCheatMenu');
  if (sw) sw.checked = !!currentConfig.cheat_menu;

  const hold = (currentConfig.cheat_hold_ms == null) ? 800 : currentConfig.cheat_hold_ms;
  const hs = document.getElementById('inputCheatHold');
  if (hs && Number(hs.value) !== hold) hs.value = hold;
  const hv = document.getElementById('cheatHoldVal');
  if (hv) hv.textContent = holdText(hold);

  const editHold = (currentConfig.edit_hold_ms == null) ? 1000 : currentConfig.edit_hold_ms;
  const es = document.getElementById('inputEditHold');
  if (es && Number(es.value) !== editHold) es.value = editHold;
  const ev = document.getElementById('editHoldVal');
  if (ev) ev.textContent = holdText(editHold);
  renderComboPicker();
}

let cheatBusy = false;

async function cheatRefresh() {
  const info = document.getElementById('cheatGameInfo');
  const note = document.getElementById('cheatNote');
  const list = document.getElementById('cheatList');
  if (!info || !note || !list) return;

  let d;
  try {
    d = await (await fetch('/api/cheat/state', { cache: 'no-store' })).json();
  } catch (e) {
    return; /* may ban thi bo qua, lan sau thu lai */
  }

  if (d.ok === false) {
    info.innerHTML = '<b>' + t('Không gọi được dịch vụ cheat') + '</b>';
    note.className = 'cheat-note warn';
    note.textContent = d.msg || t('Nạp lại file ELF rồi thử lại.');
    list.innerHTML = '';
    return;
  }

  if (!d.pid) {
    info.innerHTML = '<b>' + t('Chưa có game nào đang chạy') + '</b>';
    note.className = 'cheat-note';
    note.textContent = t('Mở game lên là danh sách cheat tự hiện ra đây, không cần nhập gì.');
    list.innerHTML = '';
    return;
  }

  const head = ['<b>' + cheatEsc(d.game || d.title_id) + '</b>'];
  head.push(cheatEsc(d.title_id) +
    (d.version ? ' &middot; ' + t('phiên bản') + ' ' + cheatEsc(d.version)
               : ' &middot; ' + t('không rõ phiên bản')));
  if (d.file) head.push('<span style="color:var(--text-dim)">' + cheatEsc(d.file) + '</span>');
  info.innerHTML = head.join('<br>');

  const cheats = d.cheats || [];
  if (d.mismatch) {
    note.className = 'cheat-note warn';
    note.textContent = d.note || t('File cheat khác phiên bản game.');
  } else if (d.note && !cheats.length) {
    note.className = 'cheat-note warn';
    note.textContent = d.note;
  } else {
    note.className = 'cheat-note';
    note.textContent = '';
  }

  list.innerHTML = cheats.map(c =>
    '<div class="metric-row">' +
      '<div class="cheat-name">' +
        '<span class="nm">' + cheatEsc(c.name) + '</span>' +
        (c.desc ? '<span class="sub">' + cheatEsc(c.desc) + '</span>' : '') +
      '</div>' +
      (c.master ? '<span class="cheat-master">mastercode</span>' : '') +
      '<label class="switch" style="margin-left:auto;">' +
        '<input type="checkbox" data-cheat="' + c.i + '"' + (c.on ? ' checked' : '') + '>' +
        '<span class="slider"></span>' +
      '</label>' +
    '</div>').join('');
}

(function initCheat() {
  const list = document.getElementById('cheatList');
  if (list) {
    list.addEventListener('change', async (e) => {
      const box = e.target.closest('input[data-cheat]');
      if (!box) return;
      if (cheatBusy) { box.checked = !box.checked; return; }
      cheatBusy = true;
      try {
        const r = await fetch('/api/cheat/set', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ i: Number(box.dataset.cheat), on: box.checked }),
        });
        const d = await r.json();
        showToast(d.msg || t(d.ok ? 'Xong' : 'Không bật được'), d.ok !== false);
      } catch (err) {
        showToast(t('Lỗi mạng khi đổi cheat'), false);
      }
      cheatBusy = false;
      cheatRefresh();
    });
  }

  async function post(path, okMsg) {
    try {
      const d = await (await fetch(path, { method: 'POST' })).json();
      showToast(d.msg || okMsg, d.ok !== false);
    } catch (e) {
      showToast(t('Lỗi mạng'), false);
    }
    cheatRefresh();
  }

  const rl = document.getElementById('cheatReload');
  if (rl) rl.addEventListener('click', () => post('/api/cheat/reload', t('Đã đọc lại')));
  const ao = document.getElementById('cheatAllOff');
  if (ao) ao.addEventListener('click', () => post('/api/cheat/alloff', t('Đã tắt hết')));

  const picker = document.getElementById('comboPicker');
  if (picker) {
    picker.addEventListener('click', (e) => {
      const btn = e.target.closest('button[data-btn]');
      if (!btn) return;
      const name = btn.dataset.btn;
      let on = comboList();
      on = on.includes(name) ? on.filter(x => x !== name) : on.concat([name]);
      /* Combo rong thi menu khong con cach nao mo ra — giu lai it nhat mot nut. */
      if (!on.length) { showToast(t('Phải chọn ít nhất một nút')); return; }
      /* Giu dung thu tu trong COMBO_BUTTONS de chuoi luon on dinh. */
      currentConfig.cheat_combo = COMBO_BUTTONS.filter(b => on.includes(b)).join('+');
      renderComboPicker();
    });
  }

  const editPicker = document.getElementById('editComboPicker');
  if (editPicker) {
    editPicker.addEventListener('click', (e) => {
      const btn = e.target.closest('button[data-btn]');
      if (!btn) return;
      const name = btn.dataset.btn, on = editComboList();
      currentConfig.edit_combo = COMBO_BUTTONS
        .filter(b => b === name ? !on.includes(b) : on.includes(b)).join('+') || 'OFF';
      renderComboPicker();
    });
  }
  const editHold = document.getElementById('inputEditHold');
  if (editHold) editHold.addEventListener('input', (e) => {
    currentConfig.edit_hold_ms = parseInt(e.target.value, 10);
    cheatPaint();
  });

  const sw = document.getElementById('inputCheatMenu');
  if (sw) sw.addEventListener('change', (e) => {
    currentConfig.cheat_menu = e.target.checked;
  });

  const hold = document.getElementById('inputCheatHold');
  if (hold) hold.addEventListener('input', (e) => {
    currentConfig.cheat_hold_ms = parseInt(e.target.value, 10);
    cheatPaint();
  });
})();

/* Danh sach cheat lam moi khi dang mo tab Cheat, de trang thai khop voi cai
   nguoi dung vua bam trong menu tren TV. */
/* Tay cam mo duoc chua. Noi thang ra thay vi de nguoi dung ngoi bam L1+R1
   roi tu hoi sao khong len: scePadOpen co the bi tu choi o man hinh chinh ma
   vao game lai mo duoc, nen payload thu lai moi 3 giay. */
async function padRefresh() {
  const el = document.getElementById('padStatus');
  if (!el) return;
  try {
    const d = await (await fetch('/api/telemetry', { cache: 'no-store' })).json();
    if (d.pad_ok) {
      el.className = 'cheat-note';
      el.textContent = t('Tay cầm: đã kết nối, tổ hợp phím dùng được.');
    } else {
      el.className = 'cheat-note warn';
      el.textContent = t('Tay cầm: chưa mở được. Thường là do đang ở màn hình chính — '
        + 'vào game là tự mở lại (thử lại mỗi 3 giây).');
    }
  } catch (e) { /* bo qua */ }
}

setInterval(() => {
  const pane = document.querySelector('.tabpane[data-tab="cheat"]');
  if (pane && pane.classList.contains('on')) { cheatRefresh(); padRefresh(); }
}, 2000);

/* PSVIETHOA: bang mau cho nut o mau. Bam mot phat la nhay sang mau ke tiep —
   tren PS5 khong co bang chon mau nen phai lam kieu xoay vong. */
const SWATCH_PALETTE = [
  '#FFFFFF', '#FFEB3B', '#FFA726', '#FF5252', '#FF80D8',
  '#B366FF', '#80D8FF', '#4FD4FF', '#66FF66', '#7CFC3C',
  '#C3CCD8', '#000000',
];

/* Chuyen tab bang L1 / R1.
   Trinh duyet PS5 gui L1 va R1 xuong trang duoi dang BrowserBack /
   BrowserForward (keyCode 166 / 167) — khong co Gamepad API. Luu y O cung
   gui BrowserBack giong het L1, khong phan biet duoc, nen bam O o day se
   lui mot tab chu khong thoat. */
(function initTabKeys() {
  const order = ['overview', 'translate', 'tm', 'cheat', 'metrics', 'cooling', 'net', 'system'];
  function hop(step) {
    const bar = document.getElementById('tabBar');
    if (!bar) return;
    const cur = document.querySelector('.tabpane.on');
    let i = order.indexOf(cur ? cur.dataset.tab : 'overview');
    if (i < 0) i = 0;
    const want = order[(i + step + order.length) % order.length];
    const btn = bar.querySelector(`button[data-tab="${want}"]`);
    if (btn) btn.click();
  }
  /* Ma phim ĐO THẬT trên PS5 FW 10.01 bằng bộ bắt phím, không phải đoán:
   *     L1 -> F5 (keyCode 116)
   *     R1 -> F6 (keyCode 117)
   * Trước đó gán BrowserBack/BrowserForward (166/167) theo bình luận trong
   * mã nguồn SM+ thì bấm không ăn. Giữ thêm 166/167 làm dự phòng cho
   * firmware khác, vô hại.
   *
   * F5 bình thường là tải lại trang nên bắt buộc phải preventDefault, nếu
   * không mỗi lần bấm L1 là trang nạp lại. Dùng capture để chặn trước khi
   * trình duyệt kịp xử lý. */
  addEventListener('keydown', (e) => {
    const k = e.key || '';
    const c = e.keyCode || e.which || 0;
    if (k === 'F5' || c === 116 || k === 'BrowserBack' || c === 166) {
      e.preventDefault(); hop(-1);
    } else if (k === 'F6' || c === 117 || k === 'BrowserForward' || c === 167) {
      e.preventDefault(); hop(1);
    }
  }, true);
})();

/* ---------- PSVIETHOA: tab Thuyet minh ----------
   Dich vu thuyet minh (chup hinh game, OCR, giong doc) chay trong tien trinh
   LOADER, cong 8390 — trang nay goi thang sang do. Than POST la JSON nhung
   gui Content-Type text/plain de trinh duyet khong phai hoi truoc (CORS).
   Toa do vung luon theo khung 1920x1080 cua game. */
const TM_W = 1920, TM_H = 1080, TM_MAX = 8, TM_MIN = 24;
const TM_BASE = '';
const TM_BLANK = 'data:image/gif;base64,R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7';
const tm = {
  regions: [],      /* ban dang sua tren trang */
  server: '',       /* dau van tay vung cua dich vu lan cuoi nhan */
  dirty: false, sel: -1, drag: null, state: null,
  streaming: false, gotFrame: false, retry: 0,
  loaded: false, cfgHold: 0, cfgTimer: 0, voicesKey: '', polling: false,
};

function tmEl(id) { return document.getElementById(id); }
function tmEsc(s) {
  return String(s == null ? '' : s).replace(/[&<>"']/g, c =>
    ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' })[c]);
}
function tmClamp(v, lo, hi) { return v < lo ? lo : v > hi ? hi : v; }
function tmPane() { return document.querySelector('.tabpane[data-tab="tm"]'); }
function trPane() { return document.querySelector('.tabpane[data-tab="translate"]'); }
function tmVisible() {
  const p = tmPane();
  return !!(p && p.classList.contains('on')) && !document.hidden;
}
function trVisible() {
  const p = trPane();
  return !!(p && p.classList.contains('on')) && !document.hidden;
}

async function tmPost(path, obj) {
  const r = await fetch(TM_BASE + path, {
    method: 'POST', cache: 'no-store',
    headers: { 'Content-Type': 'text/plain' },
    body: JSON.stringify(obj || {}),
  });
  return r.json();
}

async function tmEnsureService() {
  try {
    let s = await (await fetch('/api/tm/service', { cache: 'no-store' })).json();
    if (s && s.running) return true;
    await tmPost('/api/tm/service', { enabled: true });
    for (let i = 0; i < 20; i++) {
      await new Promise(resolve => setTimeout(resolve, 250));
      s = await (await fetch('/api/tm/service', { cache: 'no-store' })).json();
      if (s && s.running) return true;
    }
  } catch (e) {}
  return false;
}

/* ---- khung xem truoc song (MJPEG) ---- */
function tmMsg(text) {
  const m = tmEl('tmMsg');
  if (!m) return;
  m.textContent = text || '';
  m.style.display = text ? '' : 'none';
}

function tmNextFrame() {
  const img = tmEl('tmImg');
  if (!img || !tm.streaming || !tmVisible()) return;
  img.src = TM_BASE + '/frame.jpg?s=2&q=70&t=' + Date.now();
}

function tmStream(on) {
  const img = tmEl('tmImg');
  if (!img) return;
  clearTimeout(tm.retry);
  if (on) {
    if (tm.streaming) return;
    tm.streaming = true;
    tm.gotFrame = false;
    if (!tm.loaded) tmMsg(t('Đang kết nối…'));
    tmNextFrame();
  } else {
    if (!tm.streaming) return;
    tm.streaming = false;
    img.src = TM_BLANK;
  }
}

(function initTmImg() {
  const img = tmEl('tmImg');
  if (!img) return;
  img.addEventListener('load', () => {
    if (!tm.streaming || img.src.indexOf('frame.jpg') < 0) return;
    tm.gotFrame = true;
    tmMsg('');
    clearTimeout(tm.retry);
    tm.retry = setTimeout(tmNextFrame, 100);
  });
  img.addEventListener('error', () => {
    if (!tm.streaming) return;
    if (!tm.gotFrame) tmMsg(t('Chưa có khung hình game hoặc dịch vụ thuyết minh đang tắt'));
    clearTimeout(tm.retry);
    tm.retry = setTimeout(tmNextFrame, 1500);
  });
})();

/* ---- ve khung vung tren anh ---- */
function tmBoxStyle(r) {
  return 'left:' + (r.x / TM_W * 100) + '%;top:' + (r.y / TM_H * 100) +
         '%;width:' + (r.w / TM_W * 100) + '%;height:' + (r.h / TM_H * 100) + '%';
}

function tmName(r, i) {
  return r && r.name ? r.name : t('Vùng') + ' ' + (i + 1);
}

function tmRenderBoxes() {
  const layer = tmEl('tmLayer');
  if (!layer) return;
  const hs = ['nw', 'n', 'ne', 'e', 'se', 's', 'sw', 'w'];
  layer.innerHTML = tm.regions.map((r, i) => {
    const cls = 'tm-box' + (i === tm.sel ? ' sel' : '') + (r.on ? '' : ' off') +
                (r.y < 70 ? ' top' : '');
    return `<div class="${cls}" data-i="${i}" style="${tmBoxStyle(r)}">` +
      `<span class="tm-chip">${tmEsc(tmName(r, i))}</span>` +
      `<button type="button" class="tm-del" data-i="${i}" title="${tmEsc(t('Xoá vùng'))}">✕</button>` +
      hs.map(h => `<i class="tm-h ${h}" data-h="${h}"></i>`).join('') +
      `</div>`;
  }).join('');
}

function tmMarkSel() {
  document.querySelectorAll('#tmLayer .tm-box').forEach(b =>
    b.classList.toggle('sel', +b.dataset.i === tm.sel));
  document.querySelectorAll('#tmList .tm-row').forEach(b =>
    b.classList.toggle('sel', +b.dataset.i === tm.sel));
}

/* ---- danh sach vung duoi anh ---- */
function tmRenderList() {
  const list = tmEl('tmList');
  if (!list) return;
  if (!tm.regions.length) {
    list.innerHTML = `<div class="cheat-note">${t('Chưa có vùng nào. Bấm Thêm vùng rồi kéo khung quanh chỗ game hiện chữ.')}</div>`;
    return;
  }
  list.innerHTML = tm.regions.map((r, i) =>
    `<div class="tm-row${i === tm.sel ? ' sel' : ''}" data-i="${i}">` +
      `<span class="order-badge">${i + 1}</span>` +
      `<input type="text" class="hc-input tm-name" data-i="${i}" maxlength="40" value="${tmEsc(r.name)}">` +
      `<label class="switch"><input type="checkbox" class="tm-on" data-i="${i}"${r.on ? ' checked' : ''}><span class="slider"></span></label>` +
      `<div class="tm-nums">` + ['x', 'y', 'w', 'h'].map(k =>
        `<label>${k.toUpperCase()}<input type="number" class="tm-num" data-i="${i}" data-k="${k}" min="0" max="${k === 'x' || k === 'w' ? TM_W : TM_H}" value="${r[k]}"></label>`).join('') +
      `</div>` +
      `<button type="button" class="hc-btn tm-try" data-i="${i}">${t('Đọc thử')}</button>` +
      `<div class="tm-last" id="tmLast${i}"></div>` +
    `</div>`).join('');
  tmPaintLast();
}

function tmRenderAll() {
  tmRenderBoxes();
  tmRenderList();
}

function tmSyncRowNums(i) {
  const r = tm.regions[i];
  document.querySelectorAll(`#tmList .tm-num[data-i="${i}"]`).forEach(inp => {
    if (document.activeElement !== inp) inp.value = r[inp.dataset.k];
  });
}

function tmSetDirty(on) {
  tm.dirty = on;
  const d = tmEl('tmDirty');
  if (d) d.hidden = !on;
  const b = tmEl('tmSave');
  if (b) b.classList.toggle('dirty', on);
}

/* Giu vung nam trong khung hinh va khong nho hon TM_MIN. */
function tmFix(r) {
  r.w = tmClamp(Math.round(+r.w || 0), TM_MIN, TM_W);
  r.h = tmClamp(Math.round(+r.h || 0), TM_MIN, TM_H);
  r.x = tmClamp(Math.round(+r.x || 0), 0, TM_W - r.w);
  r.y = tmClamp(Math.round(+r.y || 0), 0, TM_H - r.h);
  return r;
}

/* Chu doc gan nhat cua tung vung (lay tu dich vu, khop theo id). */
function tmServerRegion(id) {
  const s = tm.state;
  if (!s || !s.regions || id == null) return null;
  for (const r of s.regions) if (r.id === id) return r;
  return null;
}

function tmAgo(ms) {
  const s = Math.max(0, Math.round((+ms || 0) / 1000));
  if (s < 60) return s + ' ' + t('giây trước');
  if (s < 3600) return Math.round(s / 60) + ' ' + t('phút trước');
  return Math.round(s / 3600) + ' ' + t('giờ trước');
}

function tmPaintLast() {
  tm.regions.forEach((r, i) => {
    const el = tmEl('tmLast' + i);
    if (!el) return;
    const sr = tmServerRegion(r.id);
    if (sr && sr.text) {
      const conf = sr.conf != null ? ' · ' + Math.round(sr.conf * 100) + '%' : '';
      el.innerHTML = `${t('Gần nhất')}: <b>${tmEsc(sr.text)}</b>${conf} · ${tmAgo(sr.age_ms)}`;
    } else {
      el.textContent = '';
    }
  });
}

/* ---- keo tha: chuot, cam ung va but deu qua day ---- */
function tmPoint(e) {
  const p = e.touches && e.touches.length ? e.touches[0]
          : e.changedTouches && e.changedTouches.length ? e.changedTouches[0] : e;
  return { x: p.clientX, y: p.clientY };
}

function tmDown(e) {
  if (e.button != null && e.button > 0) return;
  if (e.target.closest('.tm-del')) return; /* de click xu ly */
  const box = e.target.closest('.tm-box');
  if (!box) {
    if (tm.sel !== -1) { tm.sel = -1; tmMarkSel(); }
    return;
  }
  e.preventDefault();
  const i = +box.dataset.i;
  const hd = e.target.closest('.tm-h');
  const rect = tmEl('tmStage').getBoundingClientRect();
  const p = tmPoint(e);
  tm.drag = {
    i: i, mode: hd ? hd.dataset.h : 'move', sx: p.x, sy: p.y,
    kx: TM_W / Math.max(1, rect.width), ky: TM_H / Math.max(1, rect.height),
    r0: Object.assign({}, tm.regions[i]), el: box,
  };
  if (tm.sel !== i) { tm.sel = i; tmMarkSel(); }
}

function tmMove(e) {
  const d = tm.drag;
  if (!d) return;
  if (e.cancelable) e.preventDefault();
  const p = tmPoint(e);
  const dx = (p.x - d.sx) * d.kx, dy = (p.y - d.sy) * d.ky;
  const r0 = d.r0;
  let x = r0.x, y = r0.y, w = r0.w, h = r0.h;
  if (d.mode === 'move') {
    x = tmClamp(r0.x + dx, 0, TM_W - w);
    y = tmClamp(r0.y + dy, 0, TM_H - h);
  } else {
    if (d.mode.indexOf('w') >= 0) { x = tmClamp(r0.x + dx, 0, r0.x + r0.w - TM_MIN); w = r0.x + r0.w - x; }
    if (d.mode.indexOf('e') >= 0) { w = tmClamp(r0.w + dx, TM_MIN, TM_W - r0.x); }
    if (d.mode.indexOf('n') >= 0) { y = tmClamp(r0.y + dy, 0, r0.y + r0.h - TM_MIN); h = r0.y + r0.h - y; }
    if (d.mode.indexOf('s') >= 0) { h = tmClamp(r0.h + dy, TM_MIN, TM_H - r0.y); }
  }
  const r = tm.regions[d.i];
  if (!r) { tm.drag = null; return; }
  const nx = Math.round(x), ny = Math.round(y), nw = Math.round(w), nh = Math.round(h);
  if (nx === r.x && ny === r.y && nw === r.w && nh === r.h) return;
  r.x = nx; r.y = ny; r.w = nw; r.h = nh;
  d.el.setAttribute('style', tmBoxStyle(r));
  d.el.classList.toggle('top', r.y < 70);
  tmSyncRowNums(d.i);
  tmSetDirty(true);
}

function tmAutoSave() {
  clearTimeout(tm.autoSaveTimer);
  tm.autoSaveTimer = setTimeout(() => { if (tm.dirty && !tm.drag) tmSave(true); }, 250);
}

function tmUp() {
  const was = !!tm.drag;
  tm.drag = null;
  if (was && tm.dirty) tmAutoSave();
}

(function initTmDrag() {
  const layer = tmEl('tmLayer');
  if (!layer) return;
  if (window.PointerEvent) {
    layer.addEventListener('pointerdown', tmDown);
    window.addEventListener('pointermove', tmMove);
    window.addEventListener('pointerup', tmUp);
    window.addEventListener('pointercancel', tmUp);
  } else {
    layer.addEventListener('mousedown', tmDown);
    window.addEventListener('mousemove', tmMove);
    window.addEventListener('mouseup', tmUp);
    layer.addEventListener('touchstart', tmDown, { passive: false });
    window.addEventListener('touchmove', tmMove, { passive: false });
    window.addEventListener('touchend', tmUp);
    window.addEventListener('touchcancel', tmUp);
  }
  layer.addEventListener('click', (e) => {
    const del = e.target.closest('.tm-del');
    if (!del) return;
    e.preventDefault();
    tm.regions.splice(+del.dataset.i, 1);
    tm.sel = -1;
    tmSetDirty(true);
    tmRenderAll();
    tmAutoSave();
  });
})();

/* ---- cac o nhap trong danh sach ---- */
(function initTmList() {
  const list = tmEl('tmList');
  if (!list) return;
  list.addEventListener('input', (e) => {
    const el = e.target;
    const i = +el.dataset.i;
    const r = tm.regions[i];
    if (!r) return;
    if (el.classList.contains('tm-name')) {
      r.name = el.value;
      const chip = document.querySelector(`#tmLayer .tm-box[data-i="${i}"] .tm-chip`);
      if (chip) chip.textContent = tmName(r, i);
      tmSetDirty(true);
    } else if (el.classList.contains('tm-num')) {
      const v = parseInt(el.value, 10);
      if (isNaN(v)) return;
      r[el.dataset.k] = v;
      tmFix(r);
      const box = document.querySelector(`#tmLayer .tm-box[data-i="${i}"]`);
      if (box) { box.setAttribute('style', tmBoxStyle(r)); box.classList.toggle('top', r.y < 70); }
      tmSetDirty(true);
    }
  });
  list.addEventListener('change', (e) => {
    const el = e.target;
    const i = +el.dataset.i;
    const r = tm.regions[i];
    if (!r) return;
    if (el.classList.contains('tm-on')) {
      r.on = el.checked;
      tmSetDirty(true);
      tmRenderBoxes();
      tmAutoSave();
    } else if (el.classList.contains('tm-num')) {
      tmFix(r);
      el.value = r[el.dataset.k];
      tmSyncRowNums(i);
      tmAutoSave();
    }
  });
  list.addEventListener('click', (e) => {
    const tryBtn = e.target.closest('.tm-try');
    if (tryBtn) { tmTry(+tryBtn.dataset.i); return; }
    const row = e.target.closest('.tm-row');
    if (row && +row.dataset.i !== tm.sel) { tm.sel = +row.dataset.i; tmMarkSel(); }
  });
})();

function tmListFocused() {
  const a = document.activeElement;
  return !!(a && a.closest && a.closest('#tmList'));
}

/* Nhan danh sach vung tu dich vu. Khong de len thu nguoi dung dang sua. */
function tmTakeRegions(s, force) {
  const src = (s && s.regions) || [];
  const key = JSON.stringify(src.map(r => [r.id, r.name, r.x, r.y, r.w, r.h, !!r.on]));
  if (!force && (key === tm.server || tm.dirty || tm.drag || tmListFocused())) return;
  tm.server = key;
  tm.regions = src.map(r => tmFix({
    id: r.id, name: r.name || '', x: +r.x || 0, y: +r.y || 0,
    w: +r.w || TM_MIN, h: +r.h || TM_MIN, on: !!r.on,
  }));
  if (tm.sel >= tm.regions.length) tm.sel = -1;
  tmSetDirty(false);
  tmRenderAll();
}

/* ---- nut tren thanh cong cu ---- */
function tmAdd() {
  const n = tm.regions.length;
  if (n >= TM_MAX) { showToast(t('Tối đa 8 vùng'), false); return; }
  const r = tmFix({
    name: n === 0 ? t('Phụ đề chính') : t('Vùng') + ' ' + (n + 1),
    x: 320, y: 860 - 60 * n, w: 1280, h: 150, on: true,
  });
  tm.regions.push(r);
  tm.sel = n;
  tmSetDirty(true);
  tmRenderAll();
}

async function tmSave(quiet) {
  if (!tm.loaded) { showToast(t('Chưa kết nối được dịch vụ thuyết minh'), false); return false; }
  const body = { regions: tm.regions.map(r => ({
    name: r.name, x: r.x, y: r.y, w: r.w, h: r.h, on: !!r.on })) };
  try {
    const d = await tmPost('/api/tm/regions', body);
    if (!d.ok) throw new Error(d.msg || '');
    tmSetDirty(false);
    tm.server = '';
    if (!quiet) showToast(t('Đã lưu vùng'));
    tmPoll(true);
    return true;
  } catch (e) {
    showToast(t('Không lưu được vùng') + (e.message ? ': ' + e.message : ''), false);
    return false;
  }
}

async function tmUndo() {
  tmSetDirty(false);
  tm.server = '';
  await tmPoll(true);
}

async function tmTv() {
  if (tm.dirty && !(await tmSave(true))) return;
  try {
    const d = await tmPost('/api/tm/edit', { on: true });
    if (!d.ok) throw new Error(d.msg || '');
    showToast(t('Đã bật chỉnh vùng trên TV — vào game, dùng tay cầm để chỉnh khung'));
  } catch (e) {
    showToast(t('Không mở được trình chỉnh trên TV'), false);
  }
}

async function tmTry(i) {
  const r = tm.regions[i];
  const box = tmEl('tmOcr');
  if (!r || !box) return;
  box.hidden = false;
  box.innerHTML = `<div class="tm-ocr-head">${tmEsc(tmName(r, i))} — ${t('Đang đọc thử…')}</div>`;
  try {
    const d = await tmPost('/api/tm/ocr', { x: r.x, y: r.y, w: r.w, h: r.h });
    if (!d.ok) throw new Error(d.msg || '');
    const lines = d.lines || [];
    const ms = (d.det_ms != null ? 'det ' + Number(d.det_ms).toFixed(1) + ' ms' : '') +
               (d.rec_ms != null ? ' · rec ' + Number(d.rec_ms).toFixed(1) + ' ms' : '');
    let html = `<div class="tm-ocr-head">${tmEsc(tmName(r, i))} · ${r.x},${r.y} ${r.w}×${r.h}${ms ? ' · ' + ms : ''}</div>`;
    if (!lines.length) {
      html += `<div class="tm-ocr-line">${t('Không thấy chữ nào trong vùng này')}</div>`;
    } else {
      html += `<div class="tm-ocr-text">${tmEsc(d.text || lines.map(l => l.text).join(' '))}</div>`;
      html += lines.map(l =>
        `<div class="tm-ocr-line">${tmEsc(l.text)} · ${Math.round((+l.conf || 0) * 100)}%</div>`).join('');
    }
    box.innerHTML = html;
  } catch (e) {
    box.innerHTML = `<div class="tm-ocr-head">${tmEsc(tmName(r, i))}</div>` +
      `<div class="tm-ocr-line" style="color:#ff9a9a">${t('Không đọc được')}${e.message ? ': ' + tmEsc(e.message) : ''}</div>`;
  }
}

/* ---- cai dat ---- */
function tmPaintCfgVals() {
  ['tmSpeed','tmVolume','tmConf'].forEach(id => paintRange(tmEl(id)));
  const spd = Number(tmEl('tmSpeed').value);
  tmEl('tmSpeedVal').textContent = Math.round(spd * 100) + '% (' + spd.toFixed(2) + '×)';
  tmEl('tmVolumeVal').textContent = Math.round(+tmEl('tmVolume').value) + '%';
  tmEl('tmConfVal').textContent = Number(tmEl('tmConf').value).toFixed(2);
  const pills = tmEl('tmSpeedPills');
  if (pills) {
    pills.querySelectorAll('[data-spd]').forEach(b => {
      b.classList.toggle('on', Math.abs(Number(b.dataset.spd) - spd) < 0.03);
    });
  }
}

function tmVoiceMatchesModel(v, mf) {
  if (!mf || mf === 'all') return true;
  const id = (v.id || '').toLowerCase();
  if (mf === 'kokoro') return id.startsWith('kokoro:');
  if (mf === 'trada') return id.startsWith('trada:');
  if (mf === 'piper') return id.startsWith('piper:');
  if (mf === 'vieneu') return !id.includes(':');
  return true;
}

function tmVoiceTitle(v) { return (v.name || v.id).split(' — ')[0]; }

/* Marks the voice in use. The cards stay, so the focus stays on the pressed one. */
function tmMarkVoice() {
  const now = (tm.voices || []).find(v => v.id === tm.voice);
  tmEl('tmVoiceNow').textContent = now ? tmVoiceTitle(now) : '–';
  tmEl('tmVoiceGrid').querySelectorAll('[data-vid]').forEach(c => {
    const on = c.dataset.vid === tm.voice;
    c.classList.toggle('on', on);
    c.querySelector('.tm-vcard-info').setAttribute('aria-pressed', on);
  });
}

function tmRenderVoices() {
  const grid = tmEl('tmVoiceGrid');
  if (!grid) return;
  const voices = tm.voices || [];
  const gf = tm.voiceFilter || 'all';
  const q = tmEl('tmVoiceSearch').value.trim().toLowerCase();
  /* Until a group is chosen: the one of the voice in use, or all while searching. */
  const mf = tm.modelFilter || (!q && ['kokoro', 'trada', 'piper', 'vieneu'].find(m =>
    voices.some(v => v.id === tm.voice && tmVoiceMatchesModel(v, m)))) || 'all';

  /* Update counts on model tabs */
  const mt = tmEl('tmModelTabs');
  if (mt) {
    const lbls = { all: 'Tất cả', kokoro: 'Kokoro 24kHz', trada: 'Trà Đá 24kHz', piper: 'Piper VITS', vieneu: 'VieNeu Stream' };
    mt.querySelectorAll('[data-m]').forEach(b => {
      const k = b.dataset.m;
      const n = voices.filter(v => tmVoiceMatchesModel(v, k)).length;
      b.textContent = t(lbls[k] || k) + ' (' + n + ')';
      b.classList.toggle('on', k === mf);
    });
  }

  const list = voices.filter(v => {
    if (!tmVoiceMatchesModel(v, mf)) return false;
    if (gf !== 'all' && (v.gender || '') !== gf) return false;
    if (q) {
      const hay = ((v.id || '') + ' ' + (v.desc || '') + ' ' + (v.name || '')).toLowerCase();
      if (!hay.includes(q)) return false;
    }
    return true;
  });
  const cnt = tmEl('tmVoiceCount');
  if (cnt) cnt.textContent = list.length + '/' + voices.length + ' ' + t('giọng');
  if (!list.length) {
    grid.innerHTML = `<div class="cheat-note" style="grid-column:1/-1;background:none;padding:0">${t('Không có giọng nào khớp bộ lọc hoặc dịch vụ Thuyết minh đang tắt.')}</div>`;
    return;
  }
  grid.innerHTML = list.map(v => {
    const title = tmVoiceTitle(v), listen = t('Nghe thử');
    return `<div class="tm-vcard" data-vid="${tmEsc(v.id)}">` +
      `<button type="button" class="tm-vcard-info"><div class="tm-vcard-name">${tmEsc(title)}</div>` +
      `<div class="tm-vcard-desc">${tmEsc(v.desc || v.name || '')}</div></button>` +
      `<button type="button" class="tm-vplay" data-vplay="${tmEsc(v.id)}" title="${listen}" aria-label="${listen}: ${tmEsc(title)}"><svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><polygon points="6 4 20 12 6 20 6 4"></polygon></svg></button></div>`;
  }).join('');
  tmMarkVoice();
}

/* Which setting each control changes, and how to read it. */
const TM_FIELDS = {
  tmDebug: ['debug_frames', e => e.checked],
  tmSkipSpeaker: ['skip_speaker', e => e.checked],
  tmMenuTr: ['menu_tr', e => e.checked],
  tmSubMatch: ['sub_match', e => e.checked],
  tmSubCover: ['sub_cover', e => e.checked],
  tmSubShowSrc: ['sub_show_src', e => e.checked],
  tmAi: ['ai_on', e => e.checked],
  tmSpeed: ['speed', e => +e.value],
  tmVolume: ['volume', e => Math.round(+e.value)],
  tmConf: ['min_conf', e => +e.value],
  tmStable: ['stable_ms', e => tmClamp(parseInt(e.value, 10) || 0, 0, 350)],
  tmSubSize: ['sub_size', e => +e.value],
  tmSubBg: ['sub_bg', e => +e.value],
  tmSubY: ['sub_y', e => +e.value],
  tmExtraPrompt: ['extra_prompt', e => e.value.trim()],
};

/* Sends only the fields that changed. Sending the whole page would undo what
 * was just changed with the controller or on another phone. */
function tmSet(fields) {
  tmPaintCfgVals();
  tmPaintSubVals();
  if (!tm.alive) {
    showToast(t('Chưa lưu: hãy chọn một chế độ để bật trước'), false);
    return;
  }
  tm.pending = Object.assign(tm.pending || {}, fields);
  tm.cfgHold = Date.now() + 2500;
  clearTimeout(tm.cfgTimer);
  tm.cfgTimer = setTimeout(tmFlush, 300);
}

async function tmFlush() {
  const send = tm.pending || {};
  tm.pending = {};
  try {
    const d = await tmPost('/api/tm/config', send);
    if (!d.ok) throw new Error(d.msg || '');
    if (d.saved === false) showToast(t('Đã đổi nhưng PS5 không lưu được. Kiểm tra dung lượng trống.'), false);
  } catch (e) {
    showToast(t('Không lưu được cài đặt'), false);
    tm.cfgHold = 0;   /* show what the PS5 really has */
  }
  tmPoll(true);
}

function tmChanged(e) {
  const f = TM_FIELDS[e.target.id];
  if (f) tmSet({ [f[0]]: f[1](e.target) });
}

/* ---- one choice for everything, the same five as in the TV menu ---- */
const TM_MODES = [
  ['both', 'Dịch và đọc', 'Hiện phụ đề tiếng Việt và đọc thành tiếng.'],
  ['subs', 'Chỉ phụ đề', 'Hiện phụ đề tiếng Việt, không đọc.'],
  ['voice', 'Chỉ giọng đọc', 'Đọc bản dịch thành tiếng, không hiện phụ đề.'],
  ['vi', 'Game có sẵn tiếng Việt', 'Game đã có phụ đề tiếng Việt: chỉ đọc thành tiếng.'],
  ['off', 'Tắt', 'Dịch và đọc đang tắt, bộ nhớ trả hết cho game.'],
];

function tmMode() {
  if (Date.now() < (tm.modeHold || 0)) return tm.mode;
  if (tm.svc && tm.svc.mode === false) return 'off';
  return (tm.state && tm.state.play_mode) || '';
}

/* One line about what is going on, in the words of the TV menu. */
function tmStageText() {
  const svc = tm.svc, s = tm.state, mode = tmMode();
  if (tm.switching) return t(tm.switching);
  if (svc && svc.reachable === false && !tm.alive)
    return t('Chưa liên lạc được với PSVietHoa. Nạp lại tệp ELF trên PS5.');
  if (mode === 'off' && svc && svc.crashed)
    return t('Lần trước PS5 tắt đột ngột nên phần dịch đang tắt. Chọn một chế độ để bật lại.');
  if (svc && svc.ok === false && (svc.missing || []).length && !tm.alive)
    return t('Chưa chép đủ tệp vào /data/thuyetminh: {f}').replace('{f}', svc.missing.map(m => m.file).join(', '));
  if (mode === 'off') return t('Đang tắt. Chọn một chế độ để bật.');
  if (!tm.alive || !s) return t('Đang khởi động, chờ vài giây…');
  const tr = s.translate || {};
  const fixed = {
    install: 'Đang cài dữ liệu dịch mới, không cần mạng…',
    start: 'Đang khởi động, chờ vài giây…',
    no_ocr: 'Thiếu tệp đọc chữ. Chép lại thư mục models/ocr.',
    pack: 'Đang nạp câu dịch sẵn của game…',
    no_ai: 'Tệp AI thiếu hoặc hỏng. Chép lại thư mục models/mt.',
    home: 'Vào game để bắt đầu.',
    wait: 'Đang chờ game vào cảnh…',
    ai: 'Đang nạp AI dịch…',
    voice: 'Đang nạp giọng đọc…',
  }[s.stage];
  if (fixed) return t(fixed);
  if (tr.save_failed) return t('Không lưu được câu mới. Kiểm tra dung lượng PS5.');
  if (mode === 'vi') return t('Sẵn sàng đọc.');
  const saved = tmFmtNum(tr.cache_lines), lines = +tr.viethoa_lines || 0;
  if (tr.saved_age_ms >= 0 && tr.saved_age_ms < 4000)
    return t('Vừa lưu câu mới. Đã lưu {n} câu.').replace('{n}', saved);
  if (lines) return t('Sẵn sàng: {a} câu có sẵn, {n} câu đã lưu.').replace('{a}', tmFmtNum(lines)).replace('{n}', saved);
  if (tr.ai_on) return t('Sẵn sàng: AI dịch trên PS5, {n} câu đã lưu.').replace('{n}', saved);
  return t('Game này chưa có câu dịch sẵn. Hãy bật AI dịch.');
}

function tmPaintMode() {
  const mode = tmMode(), text = tmStageText();
  document.querySelectorAll('.tm-stage-text').forEach(e => { if (e.textContent !== text) e.textContent = text; });
  document.querySelectorAll('.tm-modes').forEach(box => {
    if (box.dataset.lang !== LANG) {
      box.dataset.lang = LANG;
      box.innerHTML = TM_MODES.map(m =>
        `<button type="button" class="tm-preset-card" data-pm="${m[0]}"><strong>${tmEsc(t(m[1]))}</strong>` +
        `<span>${tmEsc(t(m[2]))}</span></button>`).join('');
    }
    box.querySelectorAll('[data-pm]').forEach(b => {
      const on = b.dataset.pm === mode;
      b.classList.toggle('on', on);
      b.setAttribute('aria-pressed', on ? 'true' : 'false');
      b.disabled = !!tm.switching;
    });
  });
  const sw = tmEl('tmSvcOverview');
  if (sw && !tm.switching) sw.checked = mode !== 'off';
}

async function tmPollService() {
  try { tm.svc = await (await fetch('/api/tm/service', { cache: 'no-store' })).json(); }
  catch (e) { tm.svc = { reachable: false }; }
  tmPaintMode();
}

/* `mode` '' switches on with the mode used last. */
async function tmSetMode(mode) {
  if (tm.switching) return;
  tm.switching = mode === 'off' ? 'Đang tắt…' : 'Đang bật, chờ vài giây…';
  if (mode) { tm.mode = mode; tm.modeHold = Date.now() + 15000; }
  tmPaintMode();
  let ok = false, saved = true;
  try {
    if (mode === 'off') {
      const d = await tmPost('/api/tm/service', { enabled: false });
      ok = d.reachable !== false && d.ok !== false;
      if (ok) tm.alive = false;
    } else if (await tmEnsureService()) {
      ok = !mode;
      /* The engine needs a moment before it answers. */
      for (let i = 0; i < 16 && !ok; i++) {
        try {
          const d = await tmPost('/api/tm/config', { play_mode: mode });
          ok = !!d.ok; saved = d.saved !== false;
        } catch (e) {}
        if (!ok) await new Promise(r => setTimeout(r, 500));
      }
    }
  } catch (e) {}
  tm.switching = '';
  tm.modeHold = 0;
  await tmPollService();
  await tmPoll(true);
  tmLoadSaved();
  const name = (TM_MODES.find(m => m[0] === (mode || tmMode())) || [])[1];
  if (!ok) showToast(t('Chưa đổi được chế độ. Thử lại sau vài giây.'), false);
  else if (!saved) showToast(t('Đã đổi nhưng PS5 không lưu được. Kiểm tra dung lượng trống.'), false);
  else showToast(name ? t('Chế độ') + ': ' + t(name) : t('Đã bật'));
}

/* ---- machine translations kept on the console ---- */
async function tmLoadSaved() {
  const el = tmEl('tmSavedText');
  if (!el) return;
  let d = null;
  try { d = await (await fetch('/api/tm/saved', { cache: 'no-store' })).json(); } catch (e) {}
  const ok = !!(d && d.ok);
  tmEl('tmSavedClear').disabled = !ok || !d.active_lines;
  tmEl('tmSavedClearAll').disabled = !ok || !d.lines;
  el.textContent = !ok ? t('Bật một chế độ để xem số câu đã lưu.')
    : !d.lines ? t('Chưa có câu nào.')
    : t('Game này: {n} câu. Tất cả: {a} câu của {g} game.').replace('{n}', tmFmtNum(d.active_lines))
        .replace('{a}', tmFmtNum(d.lines)).replace('{g}', d.games.length);
}

async function tmClearSaved(all) {
  if (!confirm(t(all ? 'Xóa câu đã lưu của mọi game? AI sẽ dịch lại khi gặp.'
                     : 'Xóa câu đã lưu của game này? AI sẽ dịch lại khi gặp.'))) return;
  try {
    const d = await tmPost('/api/tm/saved/clear', { all: !!all });
    if (!d.ok) throw new Error('');
    showToast(t('Đã xóa {n} câu').replace('{n}', tmFmtNum(d.removed)));
  } catch (e) {
    showToast(t('Không xóa được câu đã lưu'), false);
  }
  tmLoadSaved();
  tmPoll(true);
}

function tmPaintSubVals() {
  ['tmSubSize','tmSubBg','tmSubY'].forEach(id => paintRange(tmEl(id)));
  if (tmEl('tmSubSize') && tmEl('tmSubSizeVal')) tmEl('tmSubSizeVal').textContent = tmEl('tmSubSize').value + ' px';
  if (tmEl('tmSubBg') && tmEl('tmSubBgVal')) tmEl('tmSubBgVal').textContent = tmEl('tmSubBg').value + '%';
  if (tmEl('tmSubY') && tmEl('tmSubYVal')) tmEl('tmSubYVal').textContent = tmEl('tmSubY').value + ' px';
  const colBtn = document.querySelector('#tmSubColors .tm-cswatch.on');
  if (colBtn && tmEl('tmSubColorVal')) tmEl('tmSubColorVal').textContent = colBtn.dataset.col;
}

function tmFmtNum(n) {
  return Number(n || 0).toLocaleString(LANG === 'en' ? 'en-US' : 'vi-VN');
}

function tmRenderProfiles() {
  const box = tmEl('tmProfList');
  if (!box) return;
  const games = tm.catalogGames || [];
  if (!games.length) {
    box.innerHTML = '<div class="cheat-note">Chưa tải được catalog_ui.json — kiểm tra /data/thuyetminh/viethoa/ trên PS5.</div>';
    return;
  }
  const q = (tmEl('tmProfSearch') ? tmEl('tmProfSearch').value : '').trim().toLowerCase();
  const pf = tm.profFilter || 'all';
  const tr = (tm.state && tm.state.translate) || {};
  const activeId = tr.active_id || tr.catalog_id || '';

  const filtered = games.filter(g => {
    if (pf === 'vh' && !g.vh_badge && !(g.viethoa > 0)) return false;
    if (pf === 'local' && !(g.viethoa > 0)) return false;
    if (q) {
      const tids = (g.title_ids || []).join(' ');
      const hay = (g.id + ' ' + g.name + ' ' + (g.genre || '') + ' ' + tids + ' ' + (g.vh_source || '')).toLowerCase();
      if (!hay.includes(q)) return false;
    }
    return true;
  });

  if (!filtered.length) {
    box.innerHTML = '<div class="cheat-note">Không tìm thấy hồ sơ game nào khớp bộ lọc.</div>';
    return;
  }

  /* Sort active game first, then games with local lines, then vh_badge */
  const sorted = filtered.slice().sort((a, b) => {
    const aa = a.id === activeId ? 1 : 0, bb = b.id === activeId ? 1 : 0;
    if (aa !== bb) return bb - aa;
    const al = a.viethoa > 0 ? 1 : 0, bl = b.viethoa > 0 ? 1 : 0;
    if (al !== bl) return bl - al;
    return 0;
  }).slice(0, 80);

  box.innerHTML = sorted.map(g => {
    const isAct = g.id === activeId;
    const vhBadge = g.vh_badge ? '<span class="tm-badge-vh">· Việt hóa</span>' : '';
    const lineBadge = g.viethoa > 0 ? `<span class="tm-badge-cnt">${tmFmtNum(g.viethoa)} câu sẵn</span>` : '';

    const meta = [g.genre, g.vh_scope, g.vh_source].filter(Boolean).join(' · ');
    return `<div class="tm-prof-item${isAct ? ' on' : ''}">` +
      `<div class="tm-prof-main">` +
        `<div class="tm-prof-title"><span>${tmEsc(g.name)}</span>${vhBadge}${lineBadge}</div>` +
        `<div class="tm-prof-sub">${tmEsc(meta || g.summary || '')}</div>` +
      `</div>` +
      `<button type="button" class="hc-btn${isAct ? ' primary' : ''}" data-apply-prof="${tmEsc(g.id)}">${isAct ? 'Đang dùng' : 'Áp dụng'}</button>` +
    `</div>`;
  }).join('');
}

async function tmLoadProfiles() {
  try {
    const ni = await (await fetch('/api/netinfo', { cache: 'no-store' })).json();
    if (ni && ni.url && tmEl('tmQrUrl')) tmEl('tmQrUrl').textContent = ni.url;
  } catch (e) {}
  try {
    const d = await (await fetch(TM_BASE + '/api/tm/profiles', { cache: 'no-store' })).json();
    if (d && Array.isArray(d.games)) {
      tm.catalogGames = d.games;
      tm.catalogMeta = d;
      const fAll = document.querySelector('#tmProfFilter [data-pf="all"]');
      const fVh = document.querySelector('#tmProfFilter [data-pf="vh"]');
      if (fAll) fAll.textContent = `Tất cả (${d.count || d.games.length})`;
      if (fVh && d.vh_badge_count) fVh.textContent = `Nhãn Việt hóa (${d.vh_badge_count})`;
      tmRenderProfiles();
    }
  } catch (e) {}
}

function tmPaintCfg(s) {
  const st = s.settings || {};
  const tr = s.translate || {};
  const voices = s.voices || [];
  const vkey = JSON.stringify(voices);
  if (vkey !== tm.voicesKey) {
    tm.voicesKey = vkey;
    tm.voices = voices;
    if (!tm.voice) tm.voice = st.voice || '';
    tmRenderVoices();
  }

  /* Update live translation counters & active profile banner */
  if (tmEl('tmCntGames')) tmEl('tmCntGames').textContent = (tr.catalog_games || 223) + ' game';
  if (tmEl('tmCntLines')) {
    const tot = (+tr.viethoa_lines || 0) + (+tr.cache_lines || 0);
    tmEl('tmCntLines').textContent = tmFmtNum(tot) + ' câu';
  }
  if (tmEl('tmCntHits')) tmEl('tmCntHits').textContent = tmFmtNum((+tr.hits_viethoa || 0) + (+tr.hits_cache || 0));
  if (tmEl('tmCntLocal')) tmEl('tmCntLocal').textContent = tmFmtNum(+tr.hits_local || 0);
  const badge = tmEl('tmModelBadge');
  if (badge) {
    badge.textContent = !tr.local_only ? t('Cần cập nhật tm_engine.elf')
      : !tr.local_model_exists ? t('Thiếu tệp AI')
      : tr.local_model_failed ? t('Không nạp được AI')
      : tr.local_model_loaded ? t('Đã nạp') : t('Có sẵn, nạp khi cần');
    badge.style.color = tr.local_model_loaded || (tr.local_model_exists && !tr.local_model_failed)
      ? 'var(--accent-green)' : 'var(--accent)';
  }
  if (tmEl('tmHwBadge') && s.hw) {
    tmEl('tmHwBadge').textContent = s.hw + (st.hz ? ' · ' + st.hz + ' Hz' : '');
  }
  const stats = tmEl('tmSpeechStats');
  if (stats) {
    const speech = s.tts || {};
    const wait = speech.start_ms >= 0 ? 'Chờ phát câu gần nhất ' + speech.start_ms + ' ms' : '';
    const full = speech.overflow > 0 ? 'Số câu vượt hàng đợi ' + speech.overflow : '';
    stats.textContent = [wait, full].filter(Boolean).join(' · ');
    stats.style.color = full ? 'var(--accent)' : 'var(--text-dim)';
  }
  if (tmEl('tmActiveGameBanner')) {
    tmEl('tmActiveGameBanner').textContent = !s.title ? t('Vào game, PS5 sẽ tự chọn câu dịch phù hợp.')
      : (tr.active_name || s.title) + ': ' + (+tr.viethoa_lines
        ? t('{n} câu có sẵn').replace('{n}', tmFmtNum(tr.viethoa_lines)) : t('chưa có câu sẵn, dùng AI'));
  }
  if (tmEl('tmLastTrErr')) {
    tmEl('tmLastTrErr').textContent = tr.last_error ? t('Lỗi gần nhất') + ': ' + tr.last_error : '';
  }

  if (tm.lastActiveProf !== (tr.active_id || '')) {
    tm.lastActiveProf = tr.active_id || '';
    tmRenderProfiles();
  }

  /* Nguoi dung vua cham vao thi de yen vai giay, khong keo thanh truot ve. */
  if (Date.now() < tm.cfgHold) return;
  const a = document.activeElement;
  if (a && a.closest && a.closest('.tabpane[data-tab="tm"], .tabpane[data-tab="translate"]') &&
      (a.tagName === 'INPUT' || a.tagName === 'TEXTAREA' || a.tagName === 'SELECT')) return;

  tmEl('tmDebug').checked = !!s.debug_frames;
  if (tmEl('tmSkipSpeaker') && st.skip_speaker != null) tmEl('tmSkipSpeaker').checked = !!st.skip_speaker;
  if (tmEl('tmAi') && tr.ai_on != null) tmEl('tmAi').checked = !!tr.ai_on;
  if (tmEl('tmMenuTr') && st.menu_tr != null) tmEl('tmMenuTr').checked = !!st.menu_tr;
  if (tmEl('tmSubMatch') && st.sub_match != null) tmEl('tmSubMatch').checked = !!st.sub_match;
  if (tmEl('tmSubCover') && st.sub_cover != null) tmEl('tmSubCover').checked = !!st.sub_cover;
  if (tmEl('tmSubShowSrc') && st.sub_show_src != null) tmEl('tmSubShowSrc').checked = !!st.sub_show_src;
  if (tmEl('tmSubSize') && st.sub_size != null) tmEl('tmSubSize').value = st.sub_size;
  if (tmEl('tmSubBg') && st.sub_bg != null) tmEl('tmSubBg').value = st.sub_bg;
  if (tmEl('tmSubY') && st.sub_y != null) tmEl('tmSubY').value = st.sub_y;
  if (st.sub_color && tmEl('tmSubColors')) {
    const up = String(st.sub_color).toUpperCase();
    tmEl('tmSubColors').querySelectorAll('.tm-cswatch').forEach(b =>
      b.classList.toggle('on', b.dataset.col.toUpperCase() === up));
  }
  if (tr.tr_style != null && tmEl('tmStylePills')) {
    tmEl('tmStylePills').querySelectorAll('.tm-pill').forEach(b =>
      b.classList.toggle('on', +b.dataset.style === +tr.tr_style));
  }
  if (tmEl('tmExtraPrompt') && tr.extra_prompt != null) tmEl('tmExtraPrompt').value = tr.extra_prompt;

  if (voices.length) {
    const want = st.voice || voices[0].id;
    if (tm.voice !== want) { tm.voice = want; tmRenderVoices(); }
  }
  if (st.speed != null) tmEl('tmSpeed').value = st.speed;
  if (st.volume != null) tmEl('tmVolume').value = st.volume;
  if (st.min_conf != null) tmEl('tmConf').value = st.min_conf;
  if (st.stable_ms != null) tmEl('tmStable').value = st.stable_ms;
  tmPaintCfgVals();
  tmPaintSubVals();
}

(function initTmCfg() {
  if (!tmEl('tmDebug')) return;
  Object.keys(TM_FIELDS).forEach(id => {
    const el = tmEl(id);
    if (!el) return;
    el.addEventListener('change', tmChanged);
    if (el.type === 'range') el.addEventListener('input', tmChanged);
  });
  document.querySelectorAll('.tm-modes').forEach(box => box.addEventListener('click', e => {
    const btn = e.target.closest('[data-pm]');
    if (btn && !btn.disabled) tmSetMode(btn.dataset.pm);
  }));
  if (tmEl('tmSvcOverview')) tmEl('tmSvcOverview').addEventListener('change', e => tmSetMode(e.target.checked ? '' : 'off'));
  tmPollService();
  tmEl('tmSavedClear').addEventListener('click', () => tmClearSaved(false));
  tmEl('tmSavedClearAll').addEventListener('click', () => tmClearSaved(true));
  if (tmEl('tmSubColors')) {
    tmEl('tmSubColors').addEventListener('click', e => {
      const btn = e.target.closest('.tm-cswatch');
      if (!btn) return;
      tmEl('tmSubColors').querySelectorAll('.tm-cswatch').forEach(b => b.classList.toggle('on', b === btn));
      tmSet({ sub_color: btn.dataset.col });
    });
  }
  tmEl('tmStylePills').addEventListener('click', e => {
    const btn = e.target.closest('[data-style]');
    if (!btn) return;
    tmEl('tmStylePills').querySelectorAll('.tm-pill').forEach(b => b.classList.toggle('on', b === btn));
    tmSet({ tr_style: +btn.dataset.style });
  });
  /* QR & Link helpers */
  if (tmEl('tmShowQrTv')) {
    tmEl('tmShowQrTv').addEventListener('click', async () => {
      try {
        await tmPost('/api/tm/show_qr', {});
        showToast('Đã bật mã QR lên màn hình TV (30 giây)');
      } catch (e) { showToast('Không gửi được lệnh hiện QR', false); }
    });
  }
  if (tmEl('tmCopyUrl')) {
    tmEl('tmCopyUrl').addEventListener('click', async () => {
      const u = tmEl('tmQrUrl') ? tmEl('tmQrUrl').textContent : location.href;
      try { await navigator.clipboard.writeText(u); showToast('Đã sao chép: ' + u); }
      catch (e) { prompt('Sao chép địa chỉ cấu hình:', u); }
    });
  }

  /* 223-game ps5tiengviet Profile Picker & .TSV Upload */
  if (tmEl('tmProfSearch')) tmEl('tmProfSearch').addEventListener('input', tmRenderProfiles);
  if (tmEl('tmProfFilter')) {
    tmEl('tmProfFilter').addEventListener('click', e => {
      const btn = e.target.closest('[data-pf]');
      if (!btn) return;
      tm.profFilter = btn.dataset.pf;
      tmEl('tmProfFilter').querySelectorAll('[data-pf]').forEach(b => b.classList.toggle('on', b === btn));
      tmRenderProfiles();
    });
  }
  if (tmEl('tmProfList')) {
    tmEl('tmProfList').addEventListener('click', async e => {
      const btn = e.target.closest('[data-apply-prof]');
      if (!btn) return;
      const id = btn.dataset.applyProf;
      btn.disabled = true;
      btn.textContent = 'Đang nạp...';
      try {
        if (!(await tmEnsureService())) throw new Error('engine-offline');
        const d = await tmPost('/api/tm/apply_profile', { id: id, apply_regions: true });
        if (!d.ok) throw new Error(d.msg || '');
        tm.server = '';
        showToast(`Đã áp dụng hồ sơ ${id} (${tmFmtNum(d.viethoa_lines)} câu Việt hóa)`);
        await tmPoll(true);
        tmRenderProfiles();
      } catch (err) {
        showToast('Không áp dụng được hồ sơ game', false);
      } finally {
        btn.disabled = false;
      }
    });
  }
  if (tmEl('tmProfAuto')) {
    tmEl('tmProfAuto').addEventListener('click', async () => {
      try {
        if (!(await tmEnsureService())) throw new Error('engine-offline');
        const d = await tmPost('/api/tm/apply_profile', { id: 'auto', apply_regions: false });
        if (d.ok) { showToast('Đã chuyển về chế độ tự nhận diện theo TITLE_ID game'); tmPoll(true); }
      } catch (e) {}
    });
  }
  if (tmEl('tmTsvUpload')) {
    tmEl('tmTsvUpload').addEventListener('click', async () => {
      const fi = tmEl('tmTsvFile');
      if (!fi || !fi.files || !fi.files[0]) { showToast('Hãy chọn file .tsv trước', false); return; }
      const file = fi.files[0];
      const tr = (tm.state && tm.state.translate) || {};
      const targetId = tr.active_id || tr.catalog_id || file.name.replace(/\.(tsv|txt)$/i, '');
      const stEl = tmEl('tmTsvStatus');
      if (stEl) stEl.textContent = `Đang tải ${file.name} lên PS5 cho hồ sơ "${targetId}"...`;
      try {
        const text = await file.text();
        const r = await fetch(`/api/tm/upload_viethoa?id=${encodeURIComponent(targetId)}`, {
          method: 'POST', headers: { 'Content-Type': 'text/plain; charset=utf-8' }, body: text
        });
        const d = await r.json();
        if (!d.ok) throw new Error(d.msg || 'Lỗi ghi file');
        if (stEl) stEl.textContent = `Đã nạp ${tmFmtNum(d.lines)} câu Việt hóa cho "${d.id}".`;
        showToast(`Đã nạp ${tmFmtNum(d.lines)} câu Việt hóa vào PS5`);
        await tmLoadProfiles();
        tmPoll(true);
      } catch (err) {
        if (stEl) stEl.textContent = 'Lỗi nạp TSV: ' + (err.message || err);
        showToast('Không nạp được file TSV', false);
      }
    });
  }

  /* Live Translate & Compare-Text 1:1 Test Panel */
  if (tmEl('tmSamplePills')) {
    tmEl('tmSamplePills').addEventListener('click', e => {
      const btn = e.target.closest('[data-sample]');
      if (btn && tmEl('tmTestInput')) tmEl('tmTestInput').value = btn.dataset.sample;
    });
  }
  const runTrTest = async (speak) => {
    const out = tmEl('tmTestOut');
    const txt = tmEl('tmTestInput') ? tmEl('tmTestInput').value.trim() : '';
    if (!txt || !out) return;
    out.hidden = false;
    out.innerHTML = 'Đang dịch trực tiếp trên PS5…';
    try {
      const d = await tmPost('/api/tm/translate_test', { text: txt, show_tv: true, speak: !!speak });
      const cls = (d.source === 'viethoa' || d.source === 'common_ui') ? 'tm-badge-src vh' : 'tm-badge-src ok';
      out.innerHTML =
        `<div><span class="${cls}">${tmEsc(d.source || 'none')}</span>` +
        `Kiểu khớp: <b>${tmEsc(d.match_kind || '--')}</b> · Điểm: <b>${Number(d.score || 0).toFixed(2)}</b>` +
        (d.pos >= 0 ? ` · Vị trí kịch bản: <b>#${d.pos}</b>` : '') +
        ` · Thời gian PS5: <b>${Number(d.ms || 0).toFixed(2)} ms</b></div>` +
        `<div class="tm-test-vi">${tmEsc(d.text || '(Trống)')}</div>` +
        `<div style="font-size:12px;color:var(--text-dim);">Gốc: ${tmEsc(txt)}` +
        (d.error ? ` · <span style="color:var(--danger)">Lỗi: ${tmEsc(d.error)}</span>` : ' · Đã gửi hiển thị lên màn hình TV') + `</div>`;
      tmPoll(true);
    } catch (err) {
      out.innerHTML = `<span style="color:var(--danger)">Không gọi được /api/tm/translate_test: ${tmEsc(err.message || err)}</span>`;
    }
  };
  if (tmEl('tmBtnTrTest')) tmEl('tmBtnTrTest').addEventListener('click', () => runTrTest(false));
  if (tmEl('tmBtnTrSpeak')) tmEl('tmBtnTrSpeak').addEventListener('click', () => runTrTest(true));
  if (tmEl('tmBtnCmpTest')) {
    tmEl('tmBtnCmpTest').addEventListener('click', async () => {
      const out = tmEl('tmTestOut');
      const txt = tmEl('tmTestInput') ? tmEl('tmTestInput').value.trim() : '';
      if (!txt || !out) return;
      out.hidden = false;
      out.innerHTML = 'Đang chạy thuật toán Compare text 1:1 (FrozenMemory) trên PS5…';
      try {
        const d = await tmPost('/api/tm/compare_test', { text: txt });
        out.innerHTML =
          `<div><span class="tm-badge-src ${d.hit ? 'vh' : ''}">${d.hit ? 'Khớp 1:1' : 'Không khớp'}</span>` +
          `Hồ sơ: <b>${tmEsc(d.pack_id || 'common_ui')}</b> (${tmFmtNum(d.pack_lines || 0)} câu) · ` +
          `Kiểu khớp: <b>${tmEsc(d.kind || '--')}</b> · Độ gần: <b>${Number(d.score || 0).toFixed(3)}</b> · ` +
          `Vị trí: <b>#${d.pos}</b> · Tốc độ PS5: <b>${Number(d.ms || 0).toFixed(3)} ms</b></div>` +
          `<div class="tm-test-vi">${tmEsc(d.vi || '(Không tìm thấy câu khớp trong gói Việt hóa đang nạp)')}</div>` +
          `<div style="font-size:12px;color:var(--text-dim);">Khóa chuẩn hóa OCR: <code>${tmEsc(d.query_key || d.key || '')}</code>` +
          (d.matched_key ? ` → Khớp khóa: <code>${tmEsc(d.matched_key)}</code>` : '') + `</div>`;
      } catch (err) {
        out.innerHTML = `<span style="color:var(--danger)">Lỗi Compare text: ${tmEsc(err.message || err)}</span>`;
      }
    });
  }
  if (tmEl('tmBtnCmpSuite')) {
    tmEl('tmBtnCmpSuite').addEventListener('click', async () => {
      const out = tmEl('tmTestOut');
      if (!out) return;
      out.hidden = false;
      out.innerHTML = 'Đang chạy bộ kiểm tra TranslationMemoryChecks và benchmark 400 câu trên CPU PS5…';
      try {
        const d = await tmPost('/api/tm/compare_test', { suite: true });
        const casesHtml = (d.cases || []).map(c =>
          `<div style="display:flex;gap:8px;align-items:baseline;">` +
          `<span class="tm-badge-src ${c.ok ? 'ok' : ''}" style="min-width:36px;text-align:center;">${c.ok ? 'Đạt' : 'Lỗi'}</span>` +
          `<span><b>${tmEsc(c.name)}</b>: <span style="color:var(--text-sec)">${tmEsc(c.info || '')}</span></span></div>`
        ).join('');
        out.innerHTML =
          `<div><span class="tm-badge-src ok">${d.passed}/${d.total} bài đạt</span>` +
          (d.bench_queries ? `Benchmark thực tế trên <b>${tmFmtNum(d.pack_lines)}</b> câu (${tmEsc(d.pack_id)}): ` +
            `<b>${d.bench_hits}/${d.bench_queries}</b> câu khớp · Trung bình <b>${Number((d.avg_ms || 0) * 1000).toFixed(1)} µs/câu</b> (${Number(d.avg_ms || 0).toFixed(4)} ms)` : '') +
          `</div><div style="margin-top:10px;display:grid;gap:6px;font-size:12px;">${casesHtml}</div>`;
      } catch (err) {
        out.innerHTML = `<span style="color:var(--danger)">Lỗi chạy bài kiểm tra: ${tmEsc(err.message || err)}</span>`;
      }
    });
  }
  const doSpeak = async (voiceOverride) => {
    const text = tmEl('tmSpeakText').value.trim();
    if (!text) return;
    try {
      const payload = { text, voice: voiceOverride || tm.voice || '',
                        speed: +tmEl('tmSpeed').value, volume: +tmEl('tmVolume').value };
      const d = await tmPost('/api/tm/speak', payload);
      if (!d.ok) throw new Error(d.msg || '');
      showToast(t('Đang đọc thử giọng'));
    } catch (e) {
      showToast(t('Không đọc thử được') + (e.message ? ': ' + e.message : ''), false);
    }
  };
  tmEl('tmSpeak').addEventListener('click', () => doSpeak(''));
  if (tmEl('tmSpeakTest')) tmEl('tmSpeakTest').addEventListener('click', () => doSpeak(''));
  if (tmEl('tmStop')) tmEl('tmStop').addEventListener('click', async () => {
    try { await tmPost('/api/tm/stop', {}); showToast(t('Đã dừng đọc')); } catch (e) {}
  });
  if (tmEl('tmSpeedPills')) {
    tmEl('tmSpeedPills').addEventListener('click', e => {
      const btn = e.target.closest('[data-spd]');
      if (!btn) return;
      tmEl('tmSpeed').value = btn.dataset.spd;
      tmSet({ speed: +btn.dataset.spd });
    });
  }
  if (tmEl('tmModelTabs')) {
    tmEl('tmModelTabs').addEventListener('click', e => {
      const btn = e.target.closest('[data-m]');
      if (!btn) return;
      tm.modelFilter = btn.dataset.m;
      tmRenderVoices();
    });
  }
  if (tmEl('tmVoiceFilter')) {
    tmEl('tmVoiceFilter').addEventListener('click', e => {
      const btn = e.target.closest('[data-g]');
      if (!btn) return;
      tm.voiceFilter = btn.dataset.g;
      tmEl('tmVoiceFilter').querySelectorAll('[data-g]').forEach(b => b.classList.toggle('on', b === btn));
      tmRenderVoices();
    });
  }
  tmEl('tmVoiceSearch').addEventListener('input', tmRenderVoices);
  if (tmEl('tmVoiceGrid')) {
    tmEl('tmVoiceGrid').addEventListener('click', e => {
      const pbtn = e.target.closest('[data-vplay]');
      if (pbtn) { e.stopPropagation(); doSpeak(pbtn.dataset.vplay); return; }
      const card = e.target.closest('[data-vid]');
      if (!card) return;
      if (tm.alive) { tm.voice = card.dataset.vid; tmMarkVoice(); }
      tmSet({ voice: card.dataset.vid });
    });
  }
  tmEl('tmAdd').addEventListener('click', tmAdd);
  tmEl('tmSave').addEventListener('click', () => tmSave(false));
  tmEl('tmUndo').addEventListener('click', tmUndo);
  tmEl('tmTv').addEventListener('click', tmTv);
  tmEl('tmClearLog').addEventListener('click', async () => {
    try {
      const d = await tmPost('/api/tm/clearlog', {});
      if (!d.ok) throw new Error('');
      showToast(t('Đã xoá nhật ký'));
      tmPoll(true);
    } catch (e) {
      showToast(t('Chưa kết nối được dịch vụ thuyết minh'), false);
    }
  });
})();

/* ---- tinh trang + nhat ky ---- */
function tmStatLine(ok, label, detail) {
  const cls = ok === true ? 'ok' : ok === false ? 'bad' : '';
  return `<div><i class="${cls}"></i><b>${tmEsc(label)}</b><span>${tmEsc(detail || '')}</span></div>`;
}

function tmMs(v) { return v != null && !isNaN(+v) ? Number(v).toFixed(1) + ' ms' : '--'; }

function tmPaintStatus(s) {
  const el = tmEl('tmStat');
  if (!el) return;
  const cap = s.capture || {}, ocr = s.ocr || {}, tts = s.tts || {};
  const rows = [];
  if (s.hw) rows.push(tmStatLine(true, 'Phần cứng PS5', s.hw + (s.settings && s.settings.hz ? ' · Quét ' + s.settings.hz + ' Hz' : '')));
  rows.push(tmStatLine(!!cap.ok, t('Chụp hình game'), cap.status));
  rows.push(tmStatLine(!!ocr.ready, t('Nhận dạng chữ (OCR)'),
    (ocr.status ? ocr.status + ' · ' : '') + 'det ' + tmMs(ocr.det_ms) + ' · rec ' + tmMs(ocr.rec_ms)));
  rows.push(tmStatLine(!!tts.ready, t('Giọng đọc'), tts.status));
  rows.push(tmStatLine(null, 'Game',
    (s.title || t('Màn hình chính')) + ' · ' + t('Hồ sơ vùng') + ': ' + (s.profile || 'default')));
  if (s.editing) rows.push(tmStatLine(true, t('Đang chỉnh vùng trên TV'), ''));
  rows.push(tmStatLine(null, t('Phiên bản dịch vụ'), s.version || '--'));
  el.innerHTML = rows.join('');
}

function tmPaintDead() {
  const el = tmEl('tmStat');
  if (el) el.innerHTML = tmStatLine(false, t('Đang tắt hoặc đang khởi động'), TM_BASE);
  if (!tm.gotFrame) tmMsg(t('Chưa có hình. Chọn một chế độ và vào game.'));
}

function tmPaintLog(s) {
  const el = tmEl('tmLog');
  if (!el) return;
  const log = s.log || [];
  if (!log.length) {
    el.innerHTML = `<div class="cheat-note" style="background:none;padding:0">${t('Chưa có chữ nào được đọc.')}</div>`;
    return;
  }
  el.innerHTML = log.map(x => {
    const sr = tmServerRegion(x.region);
    const name = sr ? tmName(sr, x.region) : t('Vùng') + ' ' + ((+x.region || 0) + 1);
    const conf = x.conf != null ? ' · ' + Math.round(x.conf * 100) + '%' : '';
    const ecls = (x.engine === 'viethoa' || x.engine === 'common_ui') ? ' vh' : (x.engine === 'vi_ready' ? ' ok' : '');
    const from = { viethoa: 'Câu có sẵn', common_ui: 'Câu có sẵn', cache: 'Đã lưu', opus_mt: 'AI', vi_ready: 'Tiếng Việt' }[x.engine] || 'Chưa dịch';
    const eng = x.engine ? `<span class="tm-badge-src${ecls}">${tmEsc(t(from))}</span>` : '';
    const srcDiff = (x.src && x.src !== x.text) ? `<div style="font-size:11px;color:var(--text-dim);margin-top:2px;">Gốc: ${tmEsc(x.src)}</div>` : '';
    return `<div><b>${tmEsc(name)}</b><span>${eng}${tmEsc(x.text)}${srcDiff}</span><small>${tmAgo(x.ago_ms)}${conf}</small></div>`;
  }).join('');
}

async function tmPoll(force) {
  const active = tmVisible() || trVisible();
  if ((!active && !force) || (tm.polling && !force)) return;
  tm.polling = true;
  try {
    const r = await fetch(TM_BASE + '/api/tm/state', { cache: 'no-store' });
    const s = await r.json();
    if (!r.ok || !s.settings) throw new Error('off');   /* the proxy answers for a stopped engine */
    tm.state = s;
    if (!tm.alive) { tm.alive = true; tmPollService(); tmLoadSaved(); }
    const kept = (s.translate || {}).cache_lines;
    if (kept !== tm.kept) { tm.kept = kept; if (trVisible()) tmLoadSaved(); }
    tmPaintMode();
    const first = !tm.loaded;
    tm.loaded = true;
    tmTakeRegions(s, first || force === true && !tm.dirty);
    tmPaintCfg(s);
    tmPaintStatus(s);
    tmPaintLog(s);
    tmPaintLast();
    if (!tm.streaming && tmVisible()) tmStream(true);
  } catch (e) {
    if (tm.alive) { tm.alive = false; tmLoadSaved(); }
    tmPaintDead();
    if (!tm.switching) await tmPollService();
  } finally {
    tm.polling = false;
  }
}

/* Tab Dịch game chỉ tải danh sách 223 hồ sơ & trạng thái JSON (siêu nhẹ trên điện thoại);
   chỉ khi sang tab Thuyết minh mới bật luồng ảnh /frame.jpg. */
function trEnter() {
  tmStream(false);
  if (!tm.catalogGames) tmLoadProfiles();
  tmPoll(true);
  tmLoadSaved();
}
function tmEnter() {
  if (!tm.catalogGames) tmLoadProfiles();
  tmStream(true);
  tmPoll(true);
}
function tmLeave() {
  tm.drag = null;
  tmStream(false);
}

window.psvhTabChanged = function (want) {
  if (want === 'tm') tmEnter();
  else if (want === 'translate') trEnter();
  else tmLeave();
};

document.addEventListener('visibilitychange', () => {
  if (document.hidden) tmStream(false);
  else if (tmVisible()) tmEnter();
  else if (trVisible()) trEnter();
});

setInterval(() => { if (tmVisible() || trVisible()) tmPoll(false); }, 1000);
tmRenderAll();
tmPaintMode();
if (tmVisible()) tmEnter();
else if (trVisible()) trEnter();
else tmLoadProfiles();
</script>
</body>
</html>
)rawhtml";

// ---------------------------------------------------------------------------
// Socket helper: write all bytes
// ---------------------------------------------------------------------------
long psvh_cheat_stream(const char* head, const char* first, unsigned first_len,
                       long src_fd, unsigned remaining, char* out,
                       unsigned out_size);

static void socket_send_all(long fd, const char* data, size_t len) {
    size_t total = 0;
    while (total < len) {
        long written = __syscall(SYS_write, fd, data + total, len - total);
        if (written <= 0) break;
        total += (size_t)written;
    }
}

/* The game catalog is static data.  Keep it available from the light overlay
 * even when tm_engine.elf is intentionally stopped to save CPU and RAM. */
static void serve_tm_catalog(long client_fd) {
    /* SceShellUI can be sandboxed away from /data on some firmware builds.
     * Keep the catalog in the payload as a last-resort fallback so the game
     * picker remains usable even when the engine is stopped or the file open
     * is denied. The on-disk JSON is still preferred when it is readable. */
    FILE* f = fopen("/data/thuyetminh/viethoa/catalog_ui.json", "rb");
    if (!f) {
        const char* body = psvh::kEmbeddedCatalogJson;
        const size_t body_size = psvh::kEmbeddedCatalogJsonSize;
        char hdr[256];
        int n = snprintf(hdr, sizeof hdr,
            "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\n"
            "Cache-Control: no-store\r\nAccess-Control-Allow-Origin: *\r\n"
            "Content-Length: %zu\r\nConnection: close\r\n\r\n", body_size);
        socket_send_all(client_fd, hdr, (size_t)n);
        socket_send_all(client_fd, body, body_size);
        return;
    }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return; }
    long size = ftell(f);
    if (size < 0 || size > (16L * 1024L * 1024L)) { fclose(f); return; }
    rewind(f);
    char hdr[256];
    int n = snprintf(hdr, sizeof hdr,
        "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\n"
        "Cache-Control: no-store\r\nAccess-Control-Allow-Origin: *\r\n"
        "Content-Length: %ld\r\nConnection: close\r\n\r\n", size);
    socket_send_all(client_fd, hdr, (size_t)n);
    char buf[8192];
    size_t got;
    while ((got = fread(buf, 1, sizeof buf, f)) > 0)
        socket_send_all(client_fd, buf, got);
    fclose(f);
}

/* PSVIETHOA: POST /api/cheat/upload?name=<TITLE>_<ver>.<json|shn|mc4> voi than
 * la nguyen file cheat. Ten duoc dich vu kiem lai lan nua. */
static void handle_cheat_upload(long cfd, const char* req, size_t total_read,
                                size_t body_off, int content_len) {
    static const char k_json_head[] =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/json\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n\r\n";
    char name[128] = {0};
    const char* q = strstr(req, "name=");
    const char* line_end = strstr(req, "\r\n");
    if (q && line_end && q < line_end) {
        q += 5;
        size_t i = 0;
        while (q < line_end && *q != ' ' && *q != '&' && i + 1 < sizeof(name)) {
            char ch = *q++;
            bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                      (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-';
            if (!ok) { i = 0; break; }
            name[i++] = ch;
        }
        name[i] = '\0';
    }
    if (!name[0] || content_len <= 0 || content_len > 4 * 1024 * 1024) {
        static const char bad[] =
            "{\"ok\":false,\"msg\":\"Tên file hoặc kích thước không hợp lệ\"}";
        socket_send_all(cfd, k_json_head, sizeof(k_json_head) - 1);
        socket_send_all(cfd, bad, sizeof(bad) - 1);
        return;
    }
    size_t have = total_read > body_off ? total_read - body_off : 0;
    if (have > (size_t)content_len) have = (size_t)content_len;

    char head[192];
    snprintf(head, sizeof(head), "CHTPUT %s %d\n", name, content_len);
    char reply[512];
    long n = psvh_cheat_stream(head, req + body_off, (unsigned)have, cfd,
                               (unsigned)((size_t)content_len - have),
                               reply, sizeof(reply));
    socket_send_all(cfd, k_json_head, sizeof(k_json_head) - 1);
    if (n > 0) {
        socket_send_all(cfd, reply, (size_t)n);
    } else {
        static const char dead[] =
            "{\"ok\":false,\"msg\":\"Không gọi được dịch vụ trong loader. "
            "Nạp lại file ELF.\"}";
        socket_send_all(cfd, dead, sizeof(dead) - 1);
    }
}

/* Stream large POST /api/tm/upload_viethoa (.tsv up to 8 MB) directly to tm_engine.elf (127.0.0.1:8390) */
static void handle_tm_upload_stream(long cfd, const char* req, size_t total_read,
                                    size_t body_off, int content_len) {
    if (content_len <= 0 || content_len > 8 * 1024 * 1024) {
        static const char bad[] =
            "HTTP/1.1 400 Bad Request\r\nContent-Type: application/json; charset=utf-8\r\n"
            "Access-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n"
            "{\"ok\":false,\"msg\":\"Kích thước file không hợp lệ (tối đa 8 MB)\"}";
        socket_send_all(cfd, bad, sizeof(bad) - 1);
        return;
    }
    long s = __syscall(SYS_socket, AF_INET, SOCK_STREAM, 0);
    if (s >= 0) {
        struct bsd_timeval tv = { 20, 0 };
        __syscall(SYS_setsockopt, s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        __syscall(SYS_setsockopt, s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        struct bsd_sockaddr_in a;
        memset(&a, 0, sizeof(a));
        a.sin_len = sizeof(a);
        a.sin_family = AF_INET;
        a.sin_port = (uint16_t)(((8390u & 0xFFu) << 8) | ((8390u >> 8) & 0xFFu));
        a.sin_addr = 0x0100007Fu;
        if (__syscall(SYS_connect, s, &a, sizeof(a)) == 0) {
            socket_send_all(s, req, total_read);
            size_t have = total_read > body_off ? total_read - body_off : 0;
            size_t rem = (size_t)content_len > have ? (size_t)content_len - have : 0;
            char* buf = (char*)malloc(16384);
            if (buf) {
                while (rem > 0) {
                    size_t chunk = rem > 16384 ? 16384 : rem;
                    long rn = __syscall(SYS_read, cfd, buf, chunk);
                    if (rn <= 0) break;
                    socket_send_all(s, buf, (size_t)rn);
                    rem -= (size_t)rn;
                }
                for (;;) {
                    long rn = __syscall(SYS_read, s, buf, 16384);
                    if (rn <= 0) break;
                    socket_send_all(cfd, buf, (size_t)rn);
                }
                free(buf);
            }
            __syscall(SYS_close, s);
            return;
        }
        __syscall(SYS_close, s);
    }
    static const char dead[] =
        "HTTP/1.1 503 Service Unavailable\r\nContent-Type: application/json; charset=utf-8\r\n"
        "Access-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n"
        "{\"ok\":false,\"msg\":\"Dịch vụ thuyết minh đang tắt\"}";
    socket_send_all(cfd, dead, sizeof(dead) - 1);
}

static void resolve_ps5_lan_ip(const char* req, char* out_ip, size_t cap) {
    if (!out_ip || cap < 8) return;
    extern char g_psvh_live_ip[24];
    if (g_psvh_live_ip[0] && strcmp(g_psvh_live_ip, "127.0.0.1") != 0 &&
        strcmp(g_psvh_live_ip, "0.0.0.0") != 0) {
        snprintf(out_ip, cap, "%s", g_psvh_live_ip);
        return;
    }
    snprintf(out_ip, cap, "127.0.0.1");
    /* Fallback to HTTP Host: header if accessed over LAN */
    if (req) {
        const char* p = req;
        while (p && *p) {
            if (strncasecmp(p, "Host:", 5) == 0) {
                const char* h = p + 5;
                while (*h == ' ' || *h == '\t') h++;
                char host[64] = {0};
                size_t i = 0;
                while (*h && *h != '\r' && *h != '\n' && *h != ':' && i + 1 < sizeof(host)) {
                    host[i++] = *h++;
                }
                host[i] = '\0';
                if (host[0] && strcmp(host, "127.0.0.1") != 0 && strcasecmp(host, "localhost") != 0) {
                    snprintf(out_ip, cap, "%s", host);
                }
                break;
            }
            p = strchr(p, '\n');
            if (p) p++;
        }
    }
}

// ---------------------------------------------------------------------------
// Lightweight JSON helper routines
// ---------------------------------------------------------------------------
static void serialize_config_json(const OverlayConfig* cfg, char* out, size_t max_len) {
    if (!cfg || !out || max_len == 0) return;
    int len = snprintf(out, max_len,
        "{"
        "\"enabled\":%s,"
        "\"pos_v\":%d,"
        "\"pos_h\":%d,"
        "\"offset_x\":%.1f,"
        "\"offset_y\":%.1f,"
        "\"revision\":%d,"
        "\"hud_font\":%d,"
        "\"font_size\":%d,"
        "\"bar_height\":%.1f,"
        "\"layout\":%d,"
        "\"fan_auto\":%s,"
        "\"fan_target\":%d,"
        "\"cheat_menu\":%s,"
        "\"cheat_combo\":\"%s\","
        "\"cheat_hold_ms\":%d,"
        "\"edit_combo\":\"%s\","
        "\"edit_hold_ms\":%d,"
        "\"language\":\"%s\","
        "\"lang\":\"%s\","
        "\"sys_lang\":%d,"
        "\"bg_visible\":%s,"
        "\"bg_color\":\"%s\","
        "\"bg_opacity\":%.2f,"
        "\"order\":[",
        cfg->enabled ? "true" : "false",
        cfg->position_vertical,
        cfg->position_horizontal,
        cfg->offset_x,
        cfg->offset_y,
        cfg->revision,
        cfg->hud_font,
        cfg->font_size,
        cfg->bar_height,
        cfg->hud_layout,
        cfg->fan_auto ? "true" : "false",
        cfg->fan_target,
        cfg->cheat_menu_enabled ? "true" : "false",
        cfg->cheat_combo,
        cfg->cheat_hold_ms,
        psvh_pad_parse_combo(cfg->edit_combo) ? cfg->edit_combo : "OFF",
        cfg->edit_hold_ms,
        cfg->language[0] ? cfg->language : "auto",
        psvh_lang_pick(cfg->language, g_bargs.psvh_sys_lang) == PSVH_LANG_VI ? "vi" : "en",
        (int)g_bargs.psvh_sys_lang,
        cfg->bg_visible ? "true" : "false",
        cfg->bg_hex_color,
        cfg->bg_opacity
    );

    for (int i = 0; i < METRIC_COUNT; i++) {
        MetricType mt = (MetricType)cfg->order[i];
        if (mt < 0 || mt >= METRIC_COUNT) continue;
        len += snprintf(out + len, max_len - len, "%s\"%s\"", (i > 0) ? "," : "", metric_type_to_str(mt));
    }

    len += snprintf(out + len, max_len - len, "],\"metrics\":{");
    for (int i = 0; i < METRIC_COUNT; i++) {
        MetricType mt = (MetricType)i;
        len += snprintf(out + len, max_len - len,
            "%s\"%s\":{\"enabled\":%s,\"color\":\"%s\","
            "\"value_color\":\"%s\",\"value_auto\":%s}",
            (i > 0) ? "," : "",
            metric_type_to_str(mt),
            cfg->metrics[mt].enabled ? "true" : "false",
            cfg->metrics[mt].hex_color,
            cfg->metrics[mt].val_hex,
            cfg->metrics[mt].val_auto ? "true" : "false"
        );
    }
    len += snprintf(out + len, max_len - len, "}}");
}

static const char* json_find_key(const char* json, const char* key) {
    if (!json || !key) return nullptr;
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    size_t pat_len = strlen(pat);
    const char* p = json;
    while ((p = strstr(p, pat)) != nullptr) {
        const char* val = p + pat_len;
        while (*val == ' ' || *val == '\t' || *val == '\r' || *val == '\n') val++;
        if (*val == ':') {
            val++;
            while (*val == ' ' || *val == '\t' || *val == '\r' || *val == '\n') val++;
            return val;
        }
        // Not a JSON key (might be an array string element), continue search
        p += pat_len;
    }
    return nullptr;
}

static bool json_get_bool(const char* json, const char* key, bool def) {
    const char* p = json_find_key(json, key);
    if (!p) return def;
    if (strncmp(p, "true", 4) == 0 || *p == '1') return true;
    if (strncmp(p, "false", 5) == 0 || *p == '0') return false;
    return def;
}

static int json_get_int(const char* json, const char* key, int def) {
    const char* p = json_find_key(json, key);
    if (!p) return def;
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) return def;
    bool neg = false;
    if (*p == '-') { neg = true; p++; }
    if (*p < '0' || *p > '9') return def;
    int val = 0;
    while (*p >= '0' && *p <= '9') {
        if (val > 100000000) return def;
        val = val * 10 + (*p - '0');
        p++;
    }
    return neg ? -val : val;
}

static float json_get_float(const char* json, const char* key, float def) {
    const char* p = json_find_key(json, key);
    if (!p) return def;
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) return def;
    bool neg = false;
    if (*p == '-') { neg = true; p++; }
    float val = 0.0f;
    float fact = 1.0f;
    bool point = false;
    while (*p) {
        if (*p == '.') { point = true; p++; continue; }
        if (*p >= '0' && *p <= '9') {
            if (point) fact /= 10.0f;
            val = val * 10.0f + (float)(*p - '0');
            p++;
        } else {
            break;
        }
    }
    val *= fact;
    return neg ? -val : val;
}

static bool json_get_string(const char* json, const char* key, char* out, size_t max_len) {
    const char* p = json_find_key(json, key);
    if (!p || *p != '"') return false;
    p++; // Skip opening quote
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < max_len) {
        out[i++] = *p++;
    }
    out[i] = '\0';
    return true;
}

static void parse_config_json(const char* json, OverlayConfig* cfg) {
    if (!json || !cfg) return;

    cfg->enabled = json_get_bool(json, "enabled", cfg->enabled);
    cfg->position_vertical = json_get_int(json, "pos_v", cfg->position_vertical);
    cfg->position_horizontal = json_get_int(json, "pos_h", cfg->position_horizontal);
    cfg->offset_x = json_get_float(json, "offset_x", cfg->offset_x);
    cfg->offset_y = json_get_float(json, "offset_y", cfg->offset_y);
    if (cfg->position_vertical < 0 || cfg->position_vertical > 1) cfg->position_vertical = 0;
    if (cfg->position_horizontal < 0 || cfg->position_horizontal > 2) cfg->position_horizontal = 0;
    if (!(cfg->offset_x >= 0 && cfg->offset_x <= 400)) cfg->offset_x = 12;
    if (!(cfg->offset_y >= 0 && cfg->offset_y <= 200)) cfg->offset_y = 10;

    int fs = json_get_int(json, "font_size", cfg->font_size);
    if (fs >= 10 && fs <= 48) cfg->font_size = fs;

    float bh = json_get_float(json, "bar_height", cfg->bar_height);
    if (bh >= 20.0f && bh <= 80.0f) cfg->bar_height = bh;

    {
        int lay = json_get_int(json, "layout", cfg->hud_layout);
        if (lay >= 0 && lay < HUD_LAYOUTS) cfg->hud_layout = lay;
        int font = json_get_int(json, "hud_font", cfg->hud_font);
        if (font >= 0 && font < HUD_FONTS) cfg->hud_font = font;
    }
    cfg->fan_auto = json_get_bool(json, "fan_auto", cfg->fan_auto);
    {
        /* Chan trong khoang an toan: muc tieu quat hop le 50..91 C. */
        int v;
        v = json_get_int(json, "fan_target", cfg->fan_target);
        if (v >= 50 && v <= 91) cfg->fan_target = v;
    }
    cfg->cheat_menu_enabled = json_get_bool(json, "cheat_menu", cfg->cheat_menu_enabled);
    {
        char cb[64];
        if (json_get_string(json, "cheat_combo", cb, sizeof(cb)) && cb[0]) {
            /* Chi nhan combo ma doc duoc HET ten nut; mot ten la thi
             * psvh_pad_parse_combo tra 0, luc do giu gia tri cu chu khong
             * nhan mot combo thieu nut. */
            if (psvh_pad_parse_combo(cb) != 0) {
                strncpy(cfg->cheat_combo, cb, sizeof(cfg->cheat_combo) - 1);
                cfg->cheat_combo[sizeof(cfg->cheat_combo) - 1] = 0;
            }
        }
        int hm = json_get_int(json, "cheat_hold_ms", cfg->cheat_hold_ms);
        if (hm >= 0 && hm <= 5000) cfg->cheat_hold_ms = hm;
        if (json_get_string(json, "edit_combo", cb, sizeof(cb)) &&
            (!strcmp(cb, "OFF") || psvh_pad_parse_combo(cb) != 0)) {
            strncpy(cfg->edit_combo, cb, sizeof(cfg->edit_combo) - 1);
            cfg->edit_combo[sizeof(cfg->edit_combo) - 1] = 0;
        }
        hm = json_get_int(json, "edit_hold_ms", cfg->edit_hold_ms);
        if (hm >= 0 && hm <= 5000) cfg->edit_hold_ms = hm;
    }
    {
        char lg[8];
        if (json_get_string(json, "language", lg, sizeof(lg)) &&
            (!strcmp(lg, "auto") || !strcmp(lg, "vi") || !strcmp(lg, "en"))) {
            strncpy(cfg->language, lg, sizeof(cfg->language) - 1);
            cfg->language[sizeof(cfg->language) - 1] = 0;
        }
    }
    cfg->bg_visible = json_get_bool(json, "bg_visible", cfg->bg_visible);

    char hex[16];
    if (json_get_string(json, "bg_color", hex, sizeof(hex)) && hex[0] == '#' && strlen(hex) >= 7) {
        strncpy(cfg->bg_hex_color, hex, 7);
        cfg->bg_hex_color[7] = '\0';
        hex_to_rgb(cfg->bg_hex_color, &cfg->bg_r, &cfg->bg_g, &cfg->bg_b);
    }

    float op = json_get_float(json, "bg_opacity", cfg->bg_opacity);
    if (op >= 0.0f && op <= 1.0f) cfg->bg_opacity = op;

    // Parse order array: "order": ["fps", "cpu", ...]
    const char* o_ptr = json_find_key(json, "order");
    if (o_ptr && *o_ptr == '[') {
        o_ptr++;
        int idx = 0;
        bool seen[METRIC_COUNT] = {false};
        while (*o_ptr && *o_ptr != ']' && idx < METRIC_COUNT) {
            while (*o_ptr == ' ' || *o_ptr == '\t' || *o_ptr == ',' || *o_ptr == '\r' || *o_ptr == '\n') o_ptr++;
            if (*o_ptr == '"') {
                o_ptr++;
                char name[16] = {0};
                int ni = 0;
                while (*o_ptr && *o_ptr != '"' && ni < 15) {
                    name[ni++] = *o_ptr++;
                }
                if (*o_ptr == '"') o_ptr++;
                MetricType mt = str_to_metric_type(name);
                if (!seen[mt]) {
                    cfg->order[idx++] = (int)mt;
                    seen[mt] = true;
                }
            } else {
                break;
            }
        }
        for (int m = 0; m < METRIC_COUNT && idx < METRIC_COUNT; m++) {
            if (!seen[m]) {
                cfg->order[idx++] = m;
                seen[m] = true;
            }
        }
    }

    // Parse each metric from "metrics": { "fps": { "enabled": true, "color": "#..." }, ... }
    const char* m_root = json_find_key(json, "metrics");
    const char* search_in = m_root ? m_root : json;

    for (int i = 0; i < METRIC_COUNT; i++) {
        MetricType mt = (MetricType)i;
        const char* key_name = metric_type_to_str(mt);
        const char* m_ptr = json_find_key(search_in, key_name);
        if (m_ptr && *m_ptr == '{') {
            const char* end_obj = strchr(m_ptr, '}');
            if (end_obj) {
                // Copy metric sub-object into buffer
                char sub[256];
                size_t sub_len = (size_t)(end_obj - m_ptr + 1);
                if (sub_len < sizeof(sub)) {
                    memcpy(sub, m_ptr, sub_len);
                    sub[sub_len] = '\0';

                    cfg->metrics[mt].enabled = json_get_bool(sub, "enabled", cfg->metrics[mt].enabled);
                    LOG_INFO("Parsed metric [%s]: enabled=%d", key_name, cfg->metrics[mt].enabled ? 1 : 0);

                    char col[16];
                    if (json_get_string(sub, "color", col, sizeof(col)) && col[0] == '#' && strlen(col) >= 7) {
                        strncpy(cfg->metrics[mt].hex_color, col, 7);
                        cfg->metrics[mt].hex_color[7] = '\0';
                        hex_to_rgb(cfg->metrics[mt].hex_color, &cfg->metrics[mt].r, &cfg->metrics[mt].g, &cfg->metrics[mt].b);
                    }
                    if (json_get_string(sub, "value_color", col, sizeof(col)) && col[0] == '#' && strlen(col) >= 7) {
                        strncpy(cfg->metrics[mt].val_hex, col, 7);
                        cfg->metrics[mt].val_hex[7] = '\0';
                        hex_to_rgb(cfg->metrics[mt].val_hex, &cfg->metrics[mt].vr, &cfg->metrics[mt].vg, &cfg->metrics[mt].vb);
                    }
                    cfg->metrics[mt].val_auto = json_get_bool(sub, "value_auto", cfg->metrics[mt].val_auto);
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------
// HTTP Request Dispatcher
// ---------------------------------------------------------------------------
static void handle_client_http(long client_fd, const char* req, size_t req_len) {
    (void)req_len;

    // Check request method and path
    if (strncmp(req, "GET / ", 6) == 0 || strncmp(req, "GET /index.html", 15) == 0) {
        char hdr[256];
        int hlen = snprintf(hdr, sizeof(hdr),
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: text/html; charset=utf-8\r\n"
            "Content-Length: %zu\r\n"
            "Connection: close\r\n\r\n",
            sizeof(s_html_page) - 1);
        socket_send_all(client_fd, hdr, hlen);
        socket_send_all(client_fd, s_html_page, sizeof(s_html_page) - 1);
        return;
    }

    if (strncmp(req, "GET /api/netinfo", 16) == 0) {
        char ip[32];
        resolve_ps5_lan_ip(req, ip, sizeof(ip));
        int port = g_actual_web_port > 0 ? g_actual_web_port : 8386;
        char body[256];
        int blen = snprintf(body, sizeof(body),
            "{\"ok\":true,\"ip\":\"%s\",\"port\":%d,\"url\":\"http://%s:%d/#translate\"}",
            ip, port, ip, port);
        char hdr[256];
        int hlen = snprintf(hdr, sizeof(hdr),
            "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\n"
            "Cache-Control: no-store\r\nAccess-Control-Allow-Origin: *\r\n"
            "Content-Length: %d\r\nConnection: close\r\n\r\n", blen);
        socket_send_all(client_fd, hdr, (size_t)hlen);
        socket_send_all(client_fd, body, (size_t)blen);
        return;
    }

    if (strncmp(req, "GET /api/qr.svg", 15) == 0) {
        char ip[32];
        resolve_ps5_lan_ip(req, ip, sizeof(ip));
        int port = g_actual_web_port > 0 ? g_actual_web_port : 8386;
        char url[96];
        snprintf(url, sizeof(url), "http://%s:%d/#translate", ip, port);
        char* svg = (char*)malloc(16384);
        if (!svg) return;
        size_t slen = psvh_qr_svg(url, svg, 16384);
        char hdr[256];
        int hlen = snprintf(hdr, sizeof(hdr),
            "HTTP/1.1 200 OK\r\nContent-Type: image/svg+xml; charset=utf-8\r\n"
            "Cache-Control: no-store\r\nAccess-Control-Allow-Origin: *\r\n"
            "Content-Length: %zu\r\nConnection: close\r\n\r\n", slen);
        socket_send_all(client_fd, hdr, (size_t)hlen);
        if (slen > 0) socket_send_all(client_fd, svg, slen);
        free(svg);
        return;
    }

    auto config_error = [&]() {
        const char resp[] = "HTTP/1.1 409 Conflict\r\nContent-Type: application/json\r\n"
                            "Connection: close\r\n\r\n{\"status\":\"reload\"}";
        socket_send_all(client_fd, resp, sizeof(resp) - 1);
    };
    if (strncmp(req, "GET /api/config", 15) == 0) {
        OverlayConfig current;
        if (!config_snapshot(&current)) return config_error();
        char* json_buf = (char*)malloc(3072);
        if (!json_buf) return;
        serialize_config_json(&current, json_buf, 3072);
        size_t jlen = strlen(json_buf);

        char hdr[256];
        int hlen = snprintf(hdr, sizeof(hdr),
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: application/json; charset=utf-8\r\n"
            "Access-Control-Allow-Origin: *\r\n"
            "Content-Length: %zu\r\n"
            "Connection: close\r\n\r\n",
            jlen);
        socket_send_all(client_fd, hdr, hlen);
        socket_send_all(client_fd, json_buf, jlen);
        free(json_buf);
        return;
    }

    if (strncmp(req, "POST /api/config", 16) == 0 || strncmp(req, "POST /api/reset", 15) == 0) {
        OverlayConfig next;
        if (!config_snapshot(&next)) return config_error();
        const int revision = next.revision;
        if (strncmp(req, "POST /api/reset", 15) == 0) {
            config_set_defaults(&next);
            next.revision = revision;
        } else {
            const char* body = strstr(req, "\r\n\r\n");
            if (!body || json_get_int(body + 4, "revision", revision) != revision)
                return config_error();
            parse_config_json(body + 4, &next);
        }
        ConfigResult result = config_commit(next);
        if (result == CONFIG_CONFLICT) return config_error();
        char resp[240];
        int len = snprintf(resp, sizeof(resp),
            "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nAccess-Control-Allow-Origin: *\r\n"
            "Connection: close\r\n\r\n{\"status\":\"ok\",\"revision\":%d,\"saved\":%s}",
            revision + 1, result == CONFIG_SAVED ? "true" : "false");
        socket_send_all(client_fd, resp, len);
        return;
    }

    /* PSVIETHOA: nhiet do song + muc tieu quat, cho the "lam mat" tren trang. */
    if (strncmp(req, "GET /api/telemetry", 18) == 0) {
        HudReadings now;
        if (!psvh_readings(&now)) return config_error();
        extern volatile int g_psvh_mem_used[2][3];
        extern volatile int g_psvh_mem_total[2][3];
        extern char g_psvh_model[64];
        extern volatile int g_psvh_ram_gb;
        extern volatile unsigned long long g_psvh_physmem;
        const PsvhUiStats ui = psvh_ui_stats();
        char body[1024];
        int len = snprintf(body, sizeof(body),
            "{\"cpu_c\":%d,\"soc_c\":%d,\"fan_target\":%d,"
            "\"fan_system_target\":%d,\"fan_pct\":%d,\"fan_status\":%d,"
            "\"fan_auto\":%s,\"fan_threshold\":%d,\"fps\":%d,\"fps_source\":%d,"
            "\"mem\":{\"vm0_ram\":[%d,%d],\"vm0_vram\":[%d,%d],"
            "\"vm1_ram\":[%d,%d],\"vm1_vram\":[%d,%d]},"
            "\"model\":\"%s\",\"ram_gb\":%d,\"physmem\":%llu,"
            "\"ui\":{\"ready\":%s,\"frames\":%u,\"batches\":%u,\"last_us\":%u,\"worst_us\":%u},"
            "\"pad_ok\":%s}",
            now.cpu, now.soc, now.applied, now.system, now.duty, (int)now.status,
            now.enabled ? "true" : "false", now.threshold, now.fps, now.source,
            g_psvh_mem_used[0][1], g_psvh_mem_total[0][1],
            g_psvh_mem_used[0][2], g_psvh_mem_total[0][2],
            g_psvh_mem_used[1][1], g_psvh_mem_total[1][1],
            g_psvh_mem_used[1][2], g_psvh_mem_total[1][2],
            g_psvh_model, g_psvh_ram_gb,
            (unsigned long long)g_psvh_physmem,
            ui.ready ? "true" : "false", ui.frames, ui.batches, ui.last_us, ui.worst_us,
            psvh_cheat_menu_pad_ok() ? "true" : "false");
        char head[192];
        int hlen = snprintf(head, sizeof(head),
            "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
            "Access-Control-Allow-Origin: *\r\nCache-Control: no-store\r\n"
            "Content-Length: %d\r\nConnection: close\r\n\r\n", len);
        socket_send_all(client_fd, head, hlen);
        socket_send_all(client_fd, body, len);
        return;
    }

#ifdef PSVH_SELFTEST
    // Test builds only: press buttons from the PC. POST /api/test/pad?<mask>&<ms>
    if (strncmp(req, "POST /api/test/pad?", 19) == 0) {
        unsigned mask = 0, ms = 0;
        sscanf(req + 19, "%x&%u", &mask, &ms);
        extern void psvh_pad_test_press(uint32_t mask, unsigned ms);
        psvh_pad_test_press(mask, ms);
        const char* ok = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
        socket_send_all(client_fd, ok, strlen(ok));
        return;
    }
#endif

#ifdef PSVH_SELFTEST
    // Test builds only: lose both listening sockets the way rest mode does.
    if (strncmp(req, "POST /api/test/drop", 19) == 0) {
        char reply[32];
        psvh_cheat_call("TESTDROP\n", reply, sizeof(reply));
        const char* ok = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
        socket_send_all(client_fd, ok, strlen(ok));
        __syscall(SYS_close, g_server_fd);
        return;
    }
#endif

    // PSVIETHOA: bat/tat dich vu tm_engine.elf (tiet kiem CPU/RAM) qua loader (cong 8387).
    if (strstr(req, " /api/tm/service") != nullptr) {
        const char* body = strstr(req, "\r\n\r\n");
        if (body) body += 4;
        const bool is_post = strncmp(req, "POST ", 5) == 0;
        const char* cmd = "TMSTAT\n";
        if (is_post) {
            bool want = body ? json_get_bool(body, "enabled", true) : true;
            cmd = want ? "TMSTART\n" : "TMSTOP\n";
        }
        static char svcbuf[1024];
        long rn = psvh_cheat_call(cmd, svcbuf, sizeof(svcbuf), is_post ? 6 : 1);
        if (rn <= 0) snprintf(svcbuf, sizeof(svcbuf), "{\"ok\":false,\"reachable\":false}");
        char hdr[256];
        int hlen = snprintf(hdr, sizeof(hdr),
            "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\n"
            "Cache-Control: no-store\r\nAccess-Control-Allow-Origin: *\r\n"
            "Content-Length: %zu\r\nConnection: close\r\n\r\n", strlen(svcbuf));
        socket_send_all(client_fd, hdr, (size_t)hlen);
        socket_send_all(client_fd, svcbuf, strlen(svcbuf));
        return;
    }

    /* Profile metadata is independent of the OCR/TTS process.  Serving it
     * here keeps the 224-game picker usable while narration is switched off. */
    if (strncmp(req, "GET /api/tm/profiles", 20) == 0) {
        serve_tm_catalog(client_fd);
        return;
    }

    // PSVIETHOA: gop chung 1 cong 8386 — chuyen tiep /api/tm/*, /frame.jpg, /debug/*
    // sang tm_engine.elf noi bo (127.0.0.1:8390).
    if (strstr(req, " /api/tm/") != nullptr ||
        strstr(req, " /frame.jpg") != nullptr ||
        strstr(req, " /debug/") != nullptr) {
        long s = __syscall(SYS_socket, AF_INET, SOCK_STREAM, 0);
        if (s >= 0) {
            const bool long_op =
                (strstr(req, "translate_test") != nullptr ||
                 strstr(req, "compare_test") != nullptr ||
                 strstr(req, "apply_profile") != nullptr ||
                 strstr(req, "upload_vh") != nullptr);
            struct bsd_timeval tv = { long_op ? 22 : 4, 0 };
            __syscall(SYS_setsockopt, s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            __syscall(SYS_setsockopt, s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
            struct bsd_sockaddr_in a;
            memset(&a, 0, sizeof(a));
            a.sin_len = sizeof(a);
            a.sin_family = AF_INET;
            a.sin_port = (uint16_t)(((8390u & 0xFFu) << 8) | ((8390u >> 8) & 0xFFu));
            a.sin_addr = 0x0100007Fu; /* 127.0.0.1 in network byte order */
            size_t total_fwd = 0;
            if (__syscall(SYS_connect, s, &a, sizeof(a)) == 0) {
                socket_send_all((int)s, req, req_len);
                char* pbuf = (char*)malloc(16384);
                if (pbuf) {
                    for (;;) {
                        long rn = __syscall(SYS_read, s, pbuf, 16384);
                        if (rn <= 0) break;
                        socket_send_all(client_fd, pbuf, (size_t)rn);
                        total_fwd += (size_t)rn;
                    }
                    free(pbuf);
                }
            }
            __syscall(SYS_close, s);
            if (total_fwd > 0) return;
        }
        static const char k_tm_dead[] =
            "HTTP/1.1 503 Service Unavailable\r\n"
            "Content-Type: application/json; charset=utf-8\r\n"
            "Cache-Control: no-store\r\n"
            "Connection: close\r\n\r\n"
            "{\"ok\":false,\"msg\":\"Dịch vụ thuyết minh đang tắt\"}";
        socket_send_all(client_fd, k_tm_dead, sizeof(k_tm_dead) - 1);
        return;
    }

    /* PSVIETHOA: /api/cheat/... chi la ONG DAN sang dich vu cheat trong tien
     * trinh loader (127.0.0.1:8387). Moi viec that — doc file cheat, ghi byte
     * vao bo nho game — xay ra ben do, vi ghi bo nho can kernel R/W ma payload
     * nay khong co.
     *
     * Chuyen tiep thay vi cho trang web goi thang cong 8387, de nguoi dung chi
     * mo mot cong, va de cong 8387 giu nguyen tinh chat chi-loopback. */
    if (strstr(req, " /api/cheat/") != nullptr) {
        const char* path = strstr(req, "/api/cheat/");
        const char* body = strstr(req, "\r\n\r\n");
        if (body) body += 4;

        char cmd[64] = {0};

        if (strncmp(path, "/api/cheat/state", 16) == 0) {
            snprintf(cmd, sizeof(cmd), "STATE\n");
        } else if (strncmp(path, "/api/cheat/alloff", 17) == 0) {
            snprintf(cmd, sizeof(cmd), "ALLOFF\n");
        } else if (strncmp(path, "/api/cheat/reload", 17) == 0) {
            snprintf(cmd, sizeof(cmd), "RELOAD\n");
        } else if (strncmp(path, "/api/cheat/files", 16) == 0) {
            snprintf(cmd, sizeof(cmd), "CHTLS\n");
        } else if (strncmp(path, "/api/cheat/toggle", 17) == 0) {
            int i = body ? json_get_int(body, "i", -1) : -1;
            snprintf(cmd, sizeof(cmd), "TOGGLE %d\n", i);
        } else if (strncmp(path, "/api/cheat/set", 14) == 0) {
            int i = body ? json_get_int(body, "i", -1) : -1;
            bool on = body ? json_get_bool(body, "on", false) : false;
            snprintf(cmd, sizeof(cmd), "SET %d %d\n", i, on ? 1 : 0);
        }

        static const char k_json_head[] =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: application/json\r\n"
            "Access-Control-Allow-Origin: *\r\n"
            "Cache-Control: no-store\r\n"
            "Connection: close\r\n\r\n";

        if (!cmd[0]) {
            const char resp[] =
                "HTTP/1.1 404 Not Found\r\nConnection: close\r\n\r\n";
            socket_send_all(client_fd, resp, sizeof(resp) - 1);
            return;
        }

        /* Danh sach cheat co the dai; cap tu heap chu khong tu stack luong. */
        const size_t cap = 64 * 1024;
        char* buf = (char*)calloc(1, cap);
        if (!buf) {
            const char resp[] =
                "HTTP/1.1 500 Internal Server Error\r\nConnection: close\r\n\r\n";
            socket_send_all(client_fd, resp, sizeof(resp) - 1);
            return;
        }

        long n = psvh_cheat_call(cmd, buf, (unsigned)cap);

        if (n <= 0) {
            /* Dich vu khong tra loi: noi thang ra la thieu no, chu khong de
             * trang web hien danh sach rong nhu the game khong co cheat. */
            static const char k_err[] =
                "{\"ok\":false,\"msg\":\"Không gọi được dịch vụ cheat trong "
                "loader. Nạp lại file ELF.\"}";
            socket_send_all(client_fd, k_json_head, sizeof(k_json_head) - 1);
            socket_send_all(client_fd, k_err, sizeof(k_err) - 1);
            free(buf);
            return;
        }

        socket_send_all(client_fd, k_json_head, sizeof(k_json_head) - 1);
        socket_send_all(client_fd, buf, (size_t)n);
        free(buf);
        return;
    }

    /* PSVIETHOA: chan DNS — cung la ong dan sang loader (lenh DNS*). */
    if (strstr(req, " /api/dns/") != nullptr) {
        static const char k_json_head[] =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: application/json\r\n"
            "Access-Control-Allow-Origin: *\r\n"
            "Cache-Control: no-store\r\n"
            "Connection: close\r\n\r\n";
        static const char k_text_head[] =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: text/plain; charset=utf-8\r\n"
            "Access-Control-Allow-Origin: *\r\n"
            "Cache-Control: no-store\r\n"
            "Connection: close\r\n\r\n";
        static const char k_dead[] =
            "{\"ok\":false,\"msg\":\"Không gọi được dịch vụ trong loader. "
            "Nạp lại file ELF.\"}";
        const size_t cap = 16 * 1024;
        char* buf = (char*)calloc(1, cap);
        if (!buf) return;

        if (strncmp(req, "GET /api/dns/status", 19) == 0) {
            long n = psvh_cheat_call("DNSSTAT\n", buf, (unsigned)cap);
            socket_send_all(client_fd, k_json_head, sizeof(k_json_head) - 1);
            if (n > 0) socket_send_all(client_fd, buf, (size_t)n);
            else socket_send_all(client_fd, k_dead, sizeof(k_dead) - 1);
        } else if (strncmp(req, "GET /api/dns/ini", 16) == 0) {
            long n = psvh_cheat_call("DNSGET\n", buf, (unsigned)cap);
            socket_send_all(client_fd, k_text_head, sizeof(k_text_head) - 1);
            if (n > 0) socket_send_all(client_fd, buf, (size_t)n);
        } else if (strncmp(req, "POST /api/dns/ini", 17) == 0) {
            const char* body = strstr(req, "\r\n\r\n");
            size_t blen = body ? (size_t)(req + req_len - (body + 4)) : 0;
            if (body) body += 4;
            char* cmd = (char*)calloc(1, blen + 64);
            long n = -1;
            if (cmd && body && blen > 0 && blen < 8000) {
                int h = snprintf(cmd, 64, "DNSPUT %u\n", (unsigned)blen);
                memcpy(cmd + h, body, blen);
                cmd[h + blen] = '\0';
                n = psvh_cheat_call(cmd, buf, (unsigned)cap);
            }
            free(cmd);
            socket_send_all(client_fd, k_json_head, sizeof(k_json_head) - 1);
            if (n > 0 && buf[0] == 'O') {
                static const char ok[] = "{\"ok\":true}";
                socket_send_all(client_fd, ok, sizeof(ok) - 1);
            } else if (n > 0) {
                static const char bad[] = "{\"ok\":false,\"msg\":\"Ghi dns.ini thất bại\"}";
                socket_send_all(client_fd, bad, sizeof(bad) - 1);
            } else {
                socket_send_all(client_fd, k_dead, sizeof(k_dead) - 1);
            }
        } else {
            const char resp[] = "HTTP/1.1 404 Not Found\r\nConnection: close\r\n\r\n";
            socket_send_all(client_fd, resp, sizeof(resp) - 1);
        }
        free(buf);
        return;
    }

    if (strncmp(req, "POST /api/unload", 16) == 0) {
        const char resp[] = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n{\"status\":\"unloaded\"}";
        socket_send_all(client_fd, resp, sizeof(resp) - 1);
        __syscall(SYS_close, client_fd);
        LOG_INFO("Unload requested via Web UI. Setting g_should_unload = true...");
        g_should_unload = true;
        return;
    }

    if (strncmp(req, "GET /favicon.ico", 16) == 0) {
        const char resp[] = "HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n";
        socket_send_all(client_fd, resp, sizeof(resp) - 1);
        return;
    }

    // Default 404
    const char resp[] = "HTTP/1.1 404 Not Found\r\nContent-Type: text/plain\r\nConnection: close\r\n\r\nNot Found\n";
    socket_send_all(client_fd, resp, sizeof(resp) - 1);
}

// A listening socket, or -1. `address` is in network byte order.
static long open_listener(int port, uint32_t address, int backlog) {
    long s = __syscall(SYS_socket, AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    int one = 1;
    __syscall(SYS_setsockopt, s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct bsd_sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_len = sizeof(addr);
    addr.sin_family = AF_INET;
    addr.sin_port = (uint16_t)(((port & 0xFF) << 8) | ((port >> 8) & 0xFF)); // htons
    addr.sin_addr = address;
    if (__syscall(SYS_bind, s, &addr, sizeof(addr)) != 0 || __syscall(SYS_listen, s, backlog) != 0) {
        __syscall(SYS_close, s);
        return -1;
    }
    return s;
}

// Rest mode or a lost network kills listening sockets: every accept() fails from
// then on. Without this the web page and the voice stay dead until a reload, and
// a second copy of the overlay gets injected because the first one looks gone.
static void reopen_listener(volatile bool& running, long& fd, int port, uint32_t address, int backlog) {
    LOG_WARN("Port %d was closed by the system, opening it again", port);
    if (fd >= 0) __syscall(SYS_close, fd);
    fd = -1;
    while (running) {
        const long s = open_listener(port, address, backlog);
        if (s >= 0) {
            fd = s;
            LOG_INFO("Port %d is open again", port);
            return;
        }
        for (int i = 0; i < 10 && running; i++) usleep(100000);
    }
}

// ---------------------------------------------------------------------------
// Worker thread entry point
// ---------------------------------------------------------------------------
static void* web_server_worker(void* arg) {
    int requested_port = (int)(intptr_t)arg;
    LOG_INFO("Web server worker started. Attempting to bind port %d...", requested_port);

    int candidate_ports[] = { requested_port, 8386, 8585, 8282, 8989 };
    int num_candidates = sizeof(candidate_ports) / sizeof(candidate_ports[0]);
    int actual_port = 0;

    for (int i = 0; i < num_candidates; i++) {
        int try_port = candidate_ports[i];
        if (i > 0 && try_port == requested_port) continue;

        const long s = open_listener(try_port, 0 /* INADDR_ANY */, 10);
        if (s >= 0) {
            g_server_fd = s;
            actual_port = try_port;
            g_actual_web_port = try_port;
            LOG_INFO("Web Server listening on http://0.0.0.0:%d", actual_port);
            break;
        }
        LOG_WARN("Port %d is busy/unavailable. Trying next candidate...", try_port);
    }

    if (actual_port == 0 || g_server_fd < 0) {
        LOG_ERROR("Failed to bind web server to any port!");
        return nullptr;
    }
    g_web_running = true;
    const size_t kReqBufCap = 8192;
    char* req_buf = (char*)malloc(kReqBufCap);
    if (!req_buf) {
        LOG_ERROR("Failed to allocate web request buffer!");
        return nullptr;
    }

    int failures = 0;
    while (g_web_running) {
        struct bsd_sockaddr_in client_addr;
        uint32_t client_len = sizeof(client_addr);
        long cfd = __syscall(SYS_accept, g_server_fd, &client_addr, &client_len);
        if (cfd < 0) {
            usleep(20000);
            if (g_web_running && ++failures >= 5) {
                reopen_listener(g_web_running, g_server_fd, actual_port, 0, 10);
                failures = 0;
            }
            continue;
        }
        failures = 0;

        // Set 3-second receive timeout on client socket
        struct bsd_timeval tv = { 3, 0 };
        __syscall(SYS_setsockopt, cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

        size_t total_read = 0;
        int content_len = -1;
        const char* body_start = nullptr;

        while (total_read < kReqBufCap - 1) {
            long n = __syscall(SYS_read, cfd, req_buf + total_read, kReqBufCap - 1 - total_read);
            if (n <= 0) break;
            total_read += n;
            req_buf[total_read] = '\0';

            if (!body_start) {
                body_start = strstr(req_buf, "\r\n\r\n");
                if (body_start) {
                    body_start += 4;
                    // Find Content-Length case-insensitively
                    const char* p = req_buf;
                    while (p && p < body_start) {
                        if (strncasecmp(p, "Content-Length:", 15) == 0) {
                            p += 15;
                            while (*p == ' ' || *p == '\t') p++;
                            content_len = atoi(p);
                            break;
                        }
                        p = strchr(p, '\n');
                        if (p) p++;
                    }
                    if (content_len < 0) {
                        // No Content-Length (e.g. GET request)
                        content_len = 0;
                    }
                }
            }

            if (body_start && content_len >= 0) {
                size_t body_received = total_read - (size_t)(body_start - req_buf);
                if (body_received >= (size_t)content_len) {
                    break;
                }
            }
            /* PSVIETHOA: file cheat hoac file Viet Hoa .tsv tai ve co the toi vai MB —
             * chuyen thang sang dich vu ngay khi co phan header. */
            if (body_start && (strncmp(req_buf, "POST /api/cheat/upload", 22) == 0 ||
                               strncmp(req_buf, "POST /api/tm/upload_viethoa", 27) == 0)) {
                break;
            }
        }

        if (total_read > 0 && body_start &&
            strncmp(req_buf, "POST /api/cheat/upload", 22) == 0) {
            handle_cheat_upload(cfd, req_buf, total_read,
                                (size_t)(body_start - req_buf), content_len);
        } else if (total_read > 0 && body_start &&
                   strncmp(req_buf, "POST /api/tm/upload_viethoa", 27) == 0) {
            handle_tm_upload_stream(cfd, req_buf, total_read,
                                    (size_t)(body_start - req_buf), content_len);
        } else if (total_read > 0) {
            handle_client_http(cfd, req_buf, total_read);
        }

        __syscall(SYS_close, cfd);
    }

    free(req_buf);
    if (g_server_fd >= 0) {
        __syscall(SYS_close, g_server_fd);
        g_server_fd = -1;
    }
    LOG_INFO("Web Server worker terminated.");
    return nullptr;
}

// ---------------------------------------------------------------------------
// SceShellUI Audio Bridge (127.0.0.1:8391 -> libSceAudioOut inside SceShellUI)
// ---------------------------------------------------------------------------
static volatile bool g_audio_running = false;
static long g_audio_srv_fd = -1;
static void* g_audio_thread = nullptr;

static void* tm_audio_worker(void*) {
    typedef int (*fn_init_t)(void);
    typedef int (*fn_open_t)(int32_t, int32_t, int32_t, uint32_t, uint32_t, uint32_t);
    typedef int (*fn_out_t)(int32_t, const void*);
    typedef int (*fn_vol_t)(int32_t, uint32_t, int32_t*);
    typedef int (*fn_close_t)(int32_t);
    typedef int (*fn_ps_t)(int32_t, void*);
    typedef int (*fn_fg_t)(int*);

    auto a_init  = (fn_init_t)g_bargs.sceAudioOutInit;
    auto a_open  = (fn_open_t)g_bargs.sceAudioOutOpen;
    auto a_out   = (fn_out_t)g_bargs.sceAudioOutOutput;
    auto a_vol   = (fn_vol_t)g_bargs.sceAudioOutSetVolume;
    auto a_close = (fn_close_t)g_bargs.sceAudioOutClose;
    auto a_ps    = (fn_ps_t)g_bargs.sceAudioOutGetPortState;
    auto get_fg  = (fn_fg_t)g_bargs.sceUserServiceGetForegroundUser;

    if (!a_open || !a_out) {
        LOG_WARN("tm_audio: thieu sceAudioOutOpen/Output trong SceShellUI");
        return nullptr;
    }
    if (a_init) a_init();

    constexpr uint32_t loopback = 0x0100007Fu;
    g_audio_srv_fd = open_listener(8391, loopback, 4);
    if (g_audio_srv_fd < 0) return nullptr;
    LOG_INFO("tm_audio: nghe 127.0.0.1:8391 trong SceShellUI");

    int32_t handle = -1;
    uint8_t* grain = (uint8_t*)malloc(4096);
    if (!grain) {
        __syscall(SYS_close, g_audio_srv_fd);
        g_audio_srv_fd = -1;
        return nullptr;
    }

    int failures = 0;
    while (g_audio_running) {
        struct bsd_sockaddr_in ca;
        uint32_t clen = sizeof(ca);
        long cfd = __syscall(SYS_accept, g_audio_srv_fd, &ca, &clen);
        if (cfd < 0) {
            usleep(20000);
            if (g_audio_running && ++failures >= 5) {
                reopen_listener(g_audio_running, g_audio_srv_fd, 8391, loopback, 4);
                failures = 0;
            }
            continue;
        }
        failures = 0;
        if (handle < 0) {
            int fg_uid = -1;
            if (get_fg) {
                int r = get_fg(&fg_uid);
                if (r != 0 || fg_uid <= 0) fg_uid = -1;
            }
            /* Trong SceShellUI, cong SYSTEM (127) hoac MAIN (0) voi 0xFF/fg_uid luon phat ra HDMI. */
            const int32_t users[2] = {0xFF, fg_uid};
            const int32_t types[3] = {127, 0, 1};
            int32_t fb = -1;
            for (int ui = 0; ui < 2 && handle < 0; ui++) {
                if (users[ui] < 0) continue;
                for (int ti = 0; ti < 3 && handle < 0; ti++) {
                    int32_t h = a_open(users[ui], types[ti], 0, 1024, 48000, 1);
                    if (h < 0) continue;
                    uint16_t st[16] = {};
                    if (a_ps) a_ps(h, st);
                    LOG_INFO("tm_audio: SceShellUI open(u=0x%x,t=%d)->0x%x out=%u ch=%u",
                             (unsigned)users[ui], (int)types[ti], (unsigned)h,
                             (unsigned)st[0], (unsigned)st[1]);
                    if (st[0] != 0) {
                        handle = h;
                    } else if (fb < 0) {
                        fb = h;
                    } else if (a_close) {
                        a_close(h);
                    }
                }
            }
            if (handle < 0) handle = fb;
            else if (fb >= 0 && a_close) a_close(fb);
            if (handle >= 0 && a_vol) {
                int32_t vol[2] = {32768, 32768};
                a_vol(handle, 0x3, vol);
            }
        }

        if (handle >= 0) {
            size_t filled = 0;
            for (;;) {
                long n = __syscall(SYS_read, cfd, grain + filled, 4096 - filled);
                if (n <= 0) break;
                filled += (size_t)n;
                if (filled == 4096) {
                    a_out(handle, grain);
                    filled = 0;
                }
            }
            if (filled > 0) {
                memset(grain + filled, 0, 4096 - filled);
                a_out(handle, grain);
            }
            memset(grain, 0, 4096);
            a_out(handle, grain);
        }
        __syscall(SYS_close, cfd);
    }

    if (handle >= 0 && a_close) a_close(handle);
    free(grain);
    if (g_audio_srv_fd >= 0) {
        __syscall(SYS_close, g_audio_srv_fd);
        g_audio_srv_fd = -1;
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------
bool web_server_start(int port, uint64_t pthread_create_addr) {
    if (g_web_running) {
        LOG_WARN("Web Server is already running!");
        return true;
    }

    if (!pthread_create_addr) {
        LOG_ERROR("web_server_start: pthread_create_addr is null!");
        return false;
    }

    pthread_create_fn p_create = (pthread_create_fn)pthread_create_addr;
    int rc = p_create(&g_web_thread, nullptr, web_server_worker, (void*)(intptr_t)port);
    if (rc != 0) {
        LOG_ERROR("pthread_create failed for web server worker: %d", rc);
        return false;
    }

    g_audio_running = true;
    p_create(&g_audio_thread, nullptr, tm_audio_worker, nullptr);

    LOG_INFO("Web Server pthread created successfully (thread=%p)", g_web_thread);
    return true;
}

int web_server_get_port(void) {
    return g_actual_web_port > 0 ? g_actual_web_port : 8386;
}

void web_server_stop(void) {
    g_audio_running = false;
    if (g_audio_srv_fd >= 0) {
        __syscall(SYS_close, g_audio_srv_fd);
        g_audio_srv_fd = -1;
    }
    /* Dong luon tm_engine.elf (127.0.0.1:8390) khi go overlay de khoi chiem cong. */
    long s = __syscall(SYS_socket, AF_INET, SOCK_STREAM, 0);
    if (s >= 0) {
        struct bsd_timeval tv = { 1, 0 };
        __syscall(SYS_setsockopt, s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        __syscall(SYS_setsockopt, s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        struct bsd_sockaddr_in a;
        memset(&a, 0, sizeof(a));
        a.sin_len = sizeof(a);
        a.sin_family = AF_INET;
        a.sin_port = (uint16_t)(((8390u & 0xFFu) << 8) | ((8390u >> 8) & 0xFFu));
        a.sin_addr = 0x0100007Fu;
        if (__syscall(SYS_connect, s, &a, sizeof(a)) == 0) {
            static const char q[] = "POST /api/tm/quit HTTP/1.0\r\nContent-Length: 0\r\n\r\n";
            socket_send_all((int)s, q, sizeof(q) - 1);
        }
        __syscall(SYS_close, s);
    }
    g_web_running = false;
    if (g_server_fd >= 0) {
        __syscall(SYS_close, g_server_fd);
        g_server_fd = -1;
    }
}
