// Test the shortcut pickers of the embedded web page.
const fs = require('node:fs');
const vm = require('node:vm');
const assert = require('node:assert/strict');
const page = fs.readFileSync(__dirname + '/../overlay/payload/web_server.cpp', 'utf8');
function section(start, end) {
    const i = page.indexOf(start), j = page.indexOf(end, i + 1);
    assert(i >= 0 && j > i, start);
    return page.slice(i, j);
}
const dom = {};
for (const id of ['comboPicker', 'editComboPicker', 'editComboVal', 'editComboNote', 'inputEditHold',
                  'editHoldVal', 'inputCheatHold', 'cheatHoldVal', 'inputCheatMenu']) {
    assert(page.includes(`id="${id}"`), id);
    dom[id] = {handlers: {}, addEventListener(k, fn) { this.handlers[k] = fn; }};
}
const ctx = vm.createContext({
    document: {getElementById: id => dom[id]}, t: x => x, LANG: 'vi', showToast() {},
    currentConfig: {cheat_combo: 'L1+R1', cheat_hold_ms: 800}
});
const bind = section("  const editPicker = document.getElementById('editComboPicker');",
                     "  const sw = document.getElementById('inputCheatMenu');\n  if (sw) sw.addEventListener".replace(/\n/g,
                         page.includes('\r\n') ? '\r\n' : '\n'));
vm.runInContext(section('const COMBO_BUTTONS', 'let cheatBusy') + bind, ctx);
const cfg = ctx.currentConfig;
const click = b => dom.editComboPicker.handlers.click({target: {closest: () => ({dataset: {btn: b}})}});

vm.runInContext('cheatPaint()', ctx);
assert.equal(dom.editComboVal.textContent, 'Đang tắt');
assert.equal(dom.editHoldVal.textContent, '1,0 giây');
click('TOUCHPAD');
assert.equal(cfg.edit_combo, 'TOUCHPAD');
assert.match(dom.editComboNote.textContent, /một nút/);
click('L3');
assert.equal(cfg.edit_combo, 'L3+TOUCHPAD');
click('L3'); click('TOUCHPAD');
assert.equal(cfg.edit_combo, 'OFF');
click('R1'); click('L1');
assert.match(dom.editComboNote.textContent, /Trùng/);
assert.equal(cfg.cheat_combo, 'L1+R1');
dom.inputEditHold.handlers.input({target: {value: '1500'}});
assert.equal(cfg.edit_hold_ms, 1500);
assert.equal(dom.editHoldVal.textContent, '1,5 giây');
console.log('PASS shortcut pickers');
