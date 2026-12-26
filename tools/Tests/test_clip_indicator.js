// SPDX-License-Identifier: GPL-3.0-only
const assert = require("node:assert/strict");
const fs = require("node:fs");
const vm = require("node:vm");
const html = fs.readFileSync(require("node:path").join(__dirname, "../Controller/peq_controller.html"), "utf8");
const badge = {hidden:true};
let expire;
const context = vm.createContext({
  document:{querySelector:()=>badge},
  setTimeout(fn,ms){assert.equal(ms,2000);expire=fn;},
  clearTimeout(){expire=null;}
});
vm.runInContext(html.match(/^function getU32.*$/m)[0]+"\n"+
  html.slice(html.indexOf("const clipState="),html.indexOf("function configureLimiter")),context);
const a = new Uint8Array(64);
function poll(n,hidden){
  new DataView(a.buffer).setUint32(8,n,true);
  context.updateClips(a);
  assert.equal(badge.hidden,hidden);
}
poll(0,true);
poll(1,true);
a[7]=1;
poll(100,true);
poll(100,true);
poll(101,false);
expire();
poll(101,true);
poll(0xffffffff,false);
expire();
poll(0,false);
a[12]=3;
poll(2,true);
a[12]=0;
poll(3,true);
poll(4,false);
context.updateClips(null);
assert.ok(badge.hidden);
console.log("Clip indicator baseline, timeout, wrap, legacy, Direct and disconnect passed");
