// SPDX-License-Identifier: GPL-3.0-only
// Run with node tools/Tests/test_preset_snapshot.js
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");
const html = fs.readFileSync(path.join(__dirname, "../Controller/peq_controller.html"), "utf8");
const script = html.split("<script>")[1].split("</script>")[0];
new vm.Script(script);
const readers = script.match(/^function get[UI]\d+.*$/gm).join("\n");
const snapshot = script.slice(script.indexOf("async function readPresetSnapshot"),
                              script.indexOf("function renderLibrary"));

async function simulate(switchAt, slots = 18) {
    let generation = 1, attempts = 0;
    async function command(op, fill) {
        const data = new Uint8Array(64);
        if (fill) fill(data);
        const i = data[3];
        if (op === 5) attempts++;
        if (switchAt(attempts, op, i)) generation++;
        if (op === 5) data[19] = generation;
        else if (op === 1) { data[22] = slots; data[10] = generation; }
        else if (op === 2) data[9] = generation;
        else if (op === 16) {
            data[6] = generation;
            data.set(new TextEncoder().encode("Preset " + generation), 8);
        } else assert.fail("Unexpected HID command");
        return data;
    }
    const read = vm.runInNewContext(readers + "\n" + snapshot + "\nreadPresetSnapshot",
                                    {command, TextDecoder});
    const result = await read();
    assert.equal(result.info[10], generation);
    assert.equal(result.filters.length, 10);
    assert.ok(result.filters.every(b => b.gain_db === generation / 100));
    assert.equal(result.names.length, slots);
    assert.ok(result.names.every(n => n === "Preset " + generation));
    return attempts;
}

(async () => {
    assert.equal(await simulate(() => false), 1);
    assert.equal(await simulate(() => false, 0), 1);
    for (const [opcode, slot] of [[1,0], [2,5], [16,17]]) {
        assert.equal(await simulate((n,op,i) => n === 1 && op === opcode && i === slot), 2);
    }
    await assert.rejects(simulate((n,op,i) => op === 2 && i === 5), /changed repeatedly/);
    console.log("Stable, legacy, mid-read recall and repeated preset changes passed");
})().catch(error => { console.error(error); process.exitCode = 1; });
