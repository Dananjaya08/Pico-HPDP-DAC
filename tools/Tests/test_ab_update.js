// SPDX-License-Identifier: GPL-3.0-only
const assert=require("node:assert/strict");
const fs=require("node:fs");
const {parsePackage,transfer}=require("../Controller/ab_update");
const file=fs.readFileSync(process.argv[2]);
const pkg=parsePackage(file);
if(process.argv[3])assert.throws(()=>parsePackage(fs.readFileSync(process.argv[3])),/Watchdog test/);
for(const index of [0,12,30,155,file.length-1]){
  const bad=Buffer.from(file);
  bad[index]^=1;
  assert.throws(()=>parsePackage(bad));
}
assert.throws(()=>parsePackage(file.subarray(0,file.length-1)));
class Loader {
  productId=0xdacd;
  parts=[];
  addEventListener(name,fn){this.listener=fn}
  removeEventListener(){this.listener=null}
  async sendReport(id,report){
    assert.equal(id,0);
    assert.equal(report.length,64);
    const a=Buffer.from(report), rx=Buffer.alloc(64);
    a.copy(rx,0,0,3);
    const offset=a.readUInt32LE(4);
    if(a[0]===1 && a[1]===1){
      rx[1]=129;rx[28]=1;rx[29]=this.slot;rx.writeUInt32LE(0x0123abcd,30);
    }else if(a[0]===1 && a[1]===5){
      rx[1]=133;rx[18]=this.flags;
    }else if(a[1]===1){rx.write("HPDPAB01",8);rx[16]=this.slot||0}
    else if(a[1]===2)assert.deepEqual(a.subarray(8,40),pkg.header);
    else if(a[1]===3){
      assert.equal(offset,this.parts.length*56);
      this.parts.push(a.subarray(8,8+a[3]));
      rx.writeUInt32LE(offset+a[3]+(this.bad?1:0),4);
    }else{
      assert.equal(a[1],4);
      assert.equal(offset,pkg.image.length);
      assert.deepEqual(Buffer.concat(this.parts),pkg.image);
      this.finished=true;
    }
    this.listener({reportId:0,data:new DataView(rx.buffer,rx.byteOffset,rx.byteLength)});
  }
}
(async()=>{
  const empty=new Loader(), elements={};
  let lock=null;
  empty.slot=2;
  empty.open=async()=>{empty.opened=true};
  empty.close=async()=>{empty.opened=false};
  const hid={requestDevice:async({filters})=>{
    assert.equal(JSON.stringify(filters[1]),JSON.stringify({vendorId:0xcafe,productId:0xdacd}));
    return [empty];
  }};
  require("node:vm").runInNewContext(fs.readFileSync(require.resolve("../Controller/ab_update"),"utf8"),{
    navigator:{hid,locks:{request:async(name,options,run)=>run(lock)}},window:{addEventListener(){}},document:{getElementById:id=>elements[id]??={}},
    TextEncoder,TextDecoder,setTimeout,clearTimeout
  });
  await elements.detect.onclick();
  assert.match(elements.message.textContent,/No confirmed app/);
  assert.equal(empty.opened,false);
  assert.equal(empty.parts.length,0);
  empty.productId=0xdacc;
  for(const slot of [0,1]){
    empty.slot=slot;
    await elements.detect.onclick();
    assert.equal(elements.message.textContent,
      "Running slot "+"AB"[slot]+", CRC 0123ABCD. Next install targets slot "+"BA"[slot]+".");
    assert.equal(empty.opened,false);
  }
  elements.file.files=[{size:file.length,arrayBuffer:async()=>Uint8Array.from(file).buffer}];
  await elements.file.onchange();
  elements.safe.checked=true;
  await elements.start.onclick();
  assert.match(elements.message.textContent,/Another updater tab/);
  assert.equal(empty.opened,false);
  lock={};
  for(const [flags,msg] of [[1,/pending/],[2,/storage error/],[4,/Unsaved edits/]]){
    empty.flags=flags;
    elements.safe.checked=true;
    await elements.start.onclick();
    assert.match(elements.message.textContent,msg);
    assert.equal(empty.opened,false);
    assert.equal(empty.parts.length,0);
  }
  const dev=new Loader();
  assert.equal(await transfer(dev,pkg,()=>{}),1);
  assert(dev.finished);
  const bad=new Loader();bad.bad=true;
  await assert.rejects(transfer(bad,pkg,()=>{}),/offset/);
  assert(!bad.finished);
  console.log("PASS package validation, HID upload and rejection of wrong offsets");
})().catch(e=>{console.error(e);process.exitCode=1})
