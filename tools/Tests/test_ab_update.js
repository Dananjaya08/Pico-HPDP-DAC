// SPDX-License-Identifier: GPL-3.0-only
const assert=require("node:assert/strict");
const fs=require("node:fs");
const {parsePackage,transfer}=require("../Controller/ab_update");
const file=fs.readFileSync(process.argv[2]);
const pkg=parsePackage(file);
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
    if(a[1]===1)rx.write("HPDPAB01",8);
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
  const dev=new Loader();
  assert.equal(await transfer(dev,pkg,()=>{}),1);
  assert(dev.finished);
  const bad=new Loader();bad.bad=true;
  await assert.rejects(transfer(bad,pkg,()=>{}),/offset/);
  assert(!bad.finished);
  console.log("PASS package validation, HID upload and rejection of wrong offsets");
})().catch(e=>{console.error(e);process.exitCode=1})
