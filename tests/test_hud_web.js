// Test the embedded HUD controls with a minimal DOM and simulated telemetry.
const fs = require('node:fs');
const vm = require('node:vm');
const assert = require('node:assert/strict');
const page = fs.readFileSync(__dirname + '/../overlay/payload/web_server.cpp', 'utf8');
function section(start, end) {
    const i = page.indexOf(start), j = page.indexOf(end, i + 1);
    assert(i >= 0 && j > i, start);
    return page.slice(i, j);
}
class Element {
    constructor(tag) {
        this.tag = tag;
        this.style = {};
        this.handlers = {};
        this.children = [];
        this.clientWidth = 320;
    }
    set textContent(t) { this.text = t; this.children = []; }
    get textContent() { return this.text; }
    setAttribute(k,v) { this[k] = v; }
    appendChild(el) { this.children.push(el); }
    addEventListener(k,fn) { this.handlers[k] = fn; }
    querySelectorAll() { return []; }
}
const dom = {};
for (const m of page.matchAll(/id="(\w+)"/g)) dom[m[1]] = new Element(m[1]);
const document = {
    addEventListener() {}, querySelectorAll: () => [],
    getElementById: id => dom[id], createElement: t => new Element(t),
    querySelector: () => ({dataset:{tab:'overview'}})
};
let response = {}, sent;
const toasts = [];
const ctx = vm.createContext({
    document, window:new Element(), setTimeout:fn => fn(), t:x => x,
    showToast:(...args) => toasts.push(args), LANG_SETTING_LOADED:'auto',
    fetch:async (path,options) => {
        if (options.body) sent = JSON.parse(options.body);
        return response;
    }
});
vm.runInContext([
    section('const METRIC_DEFS =', 'function renderMetricsList'),
    section('function updatePreview()', 'function syncInputsFromConfig'),
    section('function bindControls()', 'function showToast'),
    section('async function saveConfigToServer()', 'async function unloadOverlay'),
    section('let fanLast =', 'setInterval(fanPollTelemetry'),
    'bindControls(); this.c = currentConfig;'
].join('\n'),ctx);
function select(id,val) {
    dom[id].handlers.click({target:{closest:() => ({dataset:{val}})}});
}
async function run() {
    const bar = dom.previewBar;
    for (let mode=0; mode<5; ++mode) {
        select('layoutSegment',mode);
        for (let font=0; font<4; ++font) {
            select('fontSegment',font);
            assert.equal(ctx.c.hud_font,font);
            assert.equal(ctx.c.layout,mode);
            const labels = bar.children.filter(el => el.tag === 'span');
            assert.equal(labels.length,(mode === 3 ? 2 : 8) - (font === 3 ? 1 : 0));
            assert.equal(bar.children.length-labels.length,1 + (font === 3 ? 13 : 0) + (mode === 4 ? 3 : 0));
            if (mode === 4) {
                const box = bar.children[0].style;
                assert(parseFloat(box.width) < 960 && parseFloat(box.left) >= 0);
                assert.equal(bar.children[0].style.top,'0px');
                assert.deepEqual(labels.filter(el => /^[A-Z]+$/.test(el.textContent)).map(el => el.textContent),
                    ['FPS','CPU','GPU','FAN']);
            }
        }
    }
    dom.inputHud.handlers.change({target:{checked:false}});
    assert.equal(bar.children.length,0);
    dom.inputFanAuto.handlers.change({target:{checked:true}});
    dom.inputFanTarget.handlers.input({target:{value:'72'}});
    response = {ok:true,json:async () => ({cpu_c:68,soc_c:0,fan_pct:-1,fan_status:4,
        fan_auto:true,fan_threshold:70,fps_source:3,fps:60})};
    await ctx.fanPollTelemetry();
    assert.equal(dom.fanPctNow.textContent,'--');
    assert.equal(dom.fanSocNow.textContent,'--');
    assert.equal(dom.fanState.textContent,'Chưa lưu');
    assert.match(dom.fanActual.textContent,/Mất tín hiệu/);
    assert.match(dom.hudLive.textContent,/60.*màn hình/);
    ctx.c.revision = 1;
    response = {ok:true,json:async () => ({revision:2,saved:true})};
    await ctx.saveConfigToServer();
    assert.equal(sent.fan_target,72);
    assert.equal(sent.fan_auto,true);
    assert.equal(sent.revision,1);
    assert.equal(ctx.c.revision,2);
    response = {ok:false,status:409};
    await ctx.saveConfigToServer();
    assert.equal(toasts.pop()[1],false);
    assert.equal(ctx.c.revision,2);
    await ctx.fanPollTelemetry();
    assert.equal(dom.fanCpuNow.textContent,'--');
    console.log('PASS HUD web preview, telemetry, fan draft and stale browser edits');
}
run().catch(err => { console.error(err); process.exitCode = 1; });
