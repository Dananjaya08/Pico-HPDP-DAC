// SPDX-License-Identifier: GPL-3.0-only
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");
const html = fs.readFileSync(path.join(__dirname, "../Controller/peq_controller.html"), "utf8");
const code = html.split("<script>")[1].split("</script>")[0];
new vm.Script(code);
const elements = {};
function querySelector(id) {
    return elements[id] ||= {
        addEventListener(event, handler) { this[event] = handler; },
        showModal() { this.open = true; },
        close() { this.open = false; }
    };
}
const sent = [];
let saving = false;
const ctx = {
    document: {querySelector}, device: {}, TextEncoder,
    pending: new Map(), dirtyBands: new Set(), sending: false,
    log() {}, status() {}, async disconnect() { ctx.device = null; },
    async command(op, fill) {
        const a = new Uint8Array(64);
        if (op === 5) a[18] = Number(saving);
        else { fill(a); sent.push([op, ...a.slice(3)]); }
        return a;
    }
};
vm.runInNewContext(code.slice(code.indexOf("const bootOpen="),code.indexOf("const swapInput=")),ctx);
(async () => {
    const open = elements["#bootOpen"], confirm = elements["#bootConfirm"];
    const dialog = elements["#bootDialog"];
    ctx.configureBoot(false);
    open.click();
    assert(!dialog.open);
    ctx.configureBoot(true);
    open.click();
    assert(dialog.open);
    dialog.close();
    await confirm.click();
    saving = true;
    open.click();
    await confirm.click();
    assert.match(elements["#bootMessage"].textContent,/pending/);
    assert.equal(sent.length,0);
    for (const [flags,message] of [[2,/storage error/],[4,/Unsaved edits/]]) {
        saving = flags;
        open.click();
        await confirm.click();
        assert.match(elements["#bootMessage"].textContent,message);
        assert.equal(sent.length,0);
    }
    saving = false;
    open.click();
    await Promise.all([confirm.click(),confirm.click()]);
    assert.deepEqual(sent,[[0x20,0,...Buffer.from("BOOTSEL"),...Array(53).fill(0)]]);
    assert.equal(ctx.device,null);
    assert.match(elements["#bootMessage"].textContent,/RP2350/);
    console.log("BOOTSEL support, cancel, preset guard, single request and drive instructions passed");
})().catch(e=>{ console.error(e); process.exitCode=1; });
