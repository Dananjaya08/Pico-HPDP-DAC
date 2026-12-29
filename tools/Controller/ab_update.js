// SPDX-License-Identifier: GPL-3.0-only
"use strict";
const DAC=0xdacc, LOADER=0xdacd, VID=0xcafe;
const magic=new TextEncoder().encode("HPDPAB01");
function check(ok,msg){ if(!ok)throw Error(msg); }
function u32(a,n){return new DataView(a.buffer,a.byteOffset,a.byteLength).getUint32(n,true)}
function put32(a,n,v){new DataView(a.buffer).setUint32(n,v,true)}
function hex32(value){return value.toString(16).padStart(8,"0").toUpperCase()}
function crc32(a){
  let c=0xffffffff;
  for(const byte of a){
    c^=byte;
    for(let i=0;i<8;i++)c=(c>>>1)^((c&1)?0xedb88320:0);
  }
  return (~c)>>>0;
}
function parsePackage(bytes){
  check(bytes.length>=4128 && bytes.length<=262176 && bytes.length%4===0 &&
    magic.every((b,i)=>b===bytes[i]) && u32(bytes,8)===bytes.length-32,
    "Select a Pico HPDP A/B application .bin for the 16 MB board.");
  check(u32(bytes,28)===crc32(bytes.subarray(0,28)) && u32(bytes,12)===crc32(bytes.subarray(32)),
    "Damaged file. Select another build.");
  const testTag = new TextEncoder().encode("HPDP-UNCONFIRMED-TRIAL");
  for(let i=bytes.indexOf(testTag[0],32);i!==-1;i=bytes.indexOf(testTag[0],i+1)){
    check(!testTag.every((v,j)=>bytes[i+j]===v),"Watchdog test images require the separate test tool.");
  }
  const revision=new TextDecoder().decode(bytes.slice(16,28)).replace(/\0+$/,"");
  check(/^[a-f0-9]{7,12}(-dev)?$/.test(revision),"Unknown build identifier.");
  return {header:bytes.slice(0,32), image:bytes.subarray(32), revision, crc:u32(bytes,12)};
}
let seq=0;
async function request(device,cmd,data=[],offset=0,timeout=2800){
  const app=device.productId===DAC;
  const tx=new Uint8Array(64);
  tx.set([app?1:0xab,cmd,seq++&255]);
  if(app)tx.set(data,3);
  else {tx[3]=data.length;put32(tx,4,offset);tx.set(data,8)}
  return new Promise((resolve,reject)=>{
    const timer=setTimeout(()=>finish(Error("No reply. Check the device before retrying.")),timeout);
    function finish(error,rx){
      device.removeEventListener("inputreport",read);
      clearTimeout(timer);
      if(error)reject(error);else resolve(rx);
    }
    function read(e){
      const a=new Uint8Array(e.data.buffer,e.data.byteOffset,e.data.byteLength);
      if(e.reportId!==0 || a.length!==64 || a[0]!==tx[0] ||
         a[1]!== (app?(cmd|128):cmd) || a[2]!==tx[2])return;
      finish(a[3]?Error(a[3]===2?"Device busy. Wait for preset writes.":"Device rejected this request."):null,a.slice());
    }
    device.addEventListener("inputreport",read);
    device.sendReport(0,tx).catch(err=>finish(err));
  });
}
async function transfer(dev,pkg,progress){
  const info=await request(dev,1);
  check(magic.every((v,i)=>info[8+i]===v) && info[16]<=2,"Unexpected loader.");
  const slot=info[16]===0?1:0;
  await request(dev,2,pkg.header);
  for(let off=0;off<pkg.image.length;){
    const part=pkg.image.subarray(off,off+56);
    const ack=await request(dev,3,part,off);
    off+=part.length;
    check(u32(ack,4)===off,"Transfer offset mismatch. Restart the upload.");
    progress(off/pkg.image.length,slot);
  }
  await request(dev,4,[],pkg.image.length,30000);
  return slot;
}
if(typeof module!=="undefined")module.exports={parsePackage,transfer,crc32};
else {
  const el=id=>document.getElementById(id);
  const say=s=>el("message").textContent=s;
  const wait=ms=>new Promise(resolve=>setTimeout(resolve,ms));
  const filter=pid=>pid===LOADER ? {vendorId:VID,productId:LOADER} :
    {vendorId:VID,productId:DAC,usagePage:0xff00};
  let pkg, busy=false, target, needLoader=false;
  function refresh(){
    el("detect").disabled=el("file").disabled=el("safe").disabled=busy;
    el("start").disabled=busy||!pkg||!el("safe").checked;
    el("start").textContent=needLoader?"Select updater and install":"Select device and install";
    el("verify").disabled=busy||!pkg;
  }
  async function choose(filters){
    const options=await navigator.hid.requestDevice({filters:filters.map(filter)});
    check(options.length===1,"Select one DAC. Empty list? Try Windows DAC Tests option 12 in loader mode.");
    return options[0];
  }
  async function close(dev){if(dev?.opened)await dev.close().catch(()=>{})}
  async function find(pid){
    const list=(await navigator.hid.getDevices()).filter(d=>d.vendorId===VID&&d.productId===pid);
    check(list.length<=1,"Disconnect other DACs before updating.");
    return list[0];
  }
  function verify(info){
    check(info[28]===1 && info[29]<2,"This DAC does not report A/B firmware.");
    check(u32(info,30)===pkg.crc && (target===undefined||target===info[29]),
      "Another build or slot is running. The trial may have rolled back.");
    say("Verified "+pkg.revision+" in slot "+(info[29]?"B":"A")+", CRC "+hex32(pkg.crc)+". Reconnect the controller and check volume before unmuting.");
    el("progress").value=1;
  }
  el("detect").onclick=async()=>{
    if(busy)return;
    busy=true;refresh();
    let dev;
    try{
      dev=await choose([DAC,LOADER]);
      await dev.open();
      const info=await request(dev,1);
      needLoader=dev.productId===LOADER;
      if(needLoader){
        check(magic.every((v,i)=>info[8+i]===v)&&info[16]<=2,"Unexpected loader.");
        say("Loader connected. "+["Confirmed slot A.","Confirmed slot B.","No confirmed app. Choose an Application .bin."][info[16]]);
      }else if(info[28]===1 && info[29]<2){
        say("Running slot "+"AB"[info[29]]+", CRC "+hex32(u32(info,30))+
          ". Next install targets slot "+"BA"[info[29]]+".");
      }else say("Standalone DAC connected. Install the loader first.");
    }catch(e){say(e.message)}
    finally{await close(dev);busy=false;refresh()}
  };
  el("file").onchange=async()=>{
    pkg=undefined;target=undefined;needLoader=false;
    el("progress").value=0;el("safe").checked=false;
    el("build").textContent="";refresh();
    const file=el("file").files[0];
    if(!file)return;
    try{
      check(file.size<=262176,"File too large.");
      const data=parsePackage(new Uint8Array(await file.arrayBuffer()));
      if(file!==el("file").files[0])return;
      pkg=data;
      el("build").textContent=data.revision+" / "+data.image.length+" bytes / CRC "+hex32(data.crc);
      say("File checksum valid. Use only a trusted local build.");
    }catch(e){say(e.message)}
    refresh();
  };
  async function run(verifyOnly){
    if(busy||!pkg||(!verifyOnly&&!el("safe").checked))return;
    let dev;
    busy=true;refresh();
    try{
      dev=await choose(verifyOnly?[DAC]:needLoader?[LOADER]:[DAC,LOADER]);
      if(verifyOnly){await dev.open();verify(await request(dev,1));return}
      check(navigator.locks,"This browser lacks update locking. Use the native updater.");
      await navigator.locks.request("hpdp-ab-install",{ifAvailable:true},async lock=>{
        check(lock,"Another updater tab is active.");
        await update();
      });
    }catch(e){say(e.message)}
    finally{await close(dev);busy=false;el("safe").checked=false;refresh()}
    async function update(){
      await dev.open();
      if(dev.productId===DAC){
        const info=await request(dev,1);
        check(info[28]===1,"Install the loader UF2 once using physical BOOTSEL first.");
        const flags=(await request(dev,5))[18];
        check(!(flags&1),"Save pending. Wait and retry.");
        check(!(flags&2),"Preset storage error. Back up your settings and resolve the error first.");
        check(!(flags&4),"Unsaved edits. Save or reload the preset before updating.");
        await request(dev,0x20,[2,...new TextEncoder().encode("DACUPDATE")]);
        await close(dev);
        needLoader=true;
        say("Restarting into update mode...");
        dev=null;
        for(let i=0;i<16&&!dev;i++){await wait(250);dev=await find(LOADER)}
        if(!dev){say("Confirm again, then select Pico HPDP DAC Updater to grant browser access.");return}
        await dev.open();
      }
      needLoader=false;
      target=await transfer(dev,pkg,(fraction,slot)=>{
        el("progress").value=fraction*0.8;
        say(fraction===1?"Writing and checking slot "+(slot?"B":"A")+". Keep USB connected.":
          "Uploading to RAM / "+Math.floor(fraction*100)+"%");
      });
      await close(dev);dev=null;
      say("Waiting for silent trial and confirmation. Keep USB connected.");
      el("progress").value=.9;
      for(let i=0;i<22;i++){
        await wait(1000);
        dev=await find(DAC);
        if(!dev)continue;
        let info;
        try{await dev.open();info=await request(dev,1,[],0,750)}
        catch{await close(dev);dev=null;continue}
        verify(info);return;
      }
      say("No confirmed reply yet. Use Verify running build and select the DAC. If only the updater appears, retry a known-good file.");
    }
  }
  el("start").onclick=()=>run(false);
  el("verify").onclick=()=>run(true);
  window.addEventListener("beforeunload",e=>{if(busy){e.preventDefault();e.returnValue=true}});
  if(!navigator.hid){say("Open in desktop Chrome or Edge on localhost.");el("detect").disabled=el("file").disabled=true}
}
