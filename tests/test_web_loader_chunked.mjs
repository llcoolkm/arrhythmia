// Chunked USB engine installs in the loader (cmd 10 15 / 16, cardwrite.c CW_BIG) against a model of the writer's
// replies. No MIDI device or network.
//   node tests/test_web_loader_chunked.mjs fm.dse fmmax.dse [build]
// build: the application build of the chunked puts (default usb_chunked_min_app_build); a large file that needs a later
// firmware gate (fm.dse 3.0.1: format minor 2 and FM shaped sounds) names the build of that gate.
import fs from 'node:fs';
import assert from 'node:assert/strict';
const html=fs.readFileSync(new URL('../web/loader.html',import.meta.url),'utf8');
const part=n=>html.slice(html.indexOf(`/* ${n} BEGIN */`),html.indexOf(`/* ${n} END */`));
const {ML,LL,CRE3USB}=new Function(part('MLCORE')+'\n'+part('LLCORE')+'\nreturn {ML,LL,CRE3USB};')();
const policy=JSON.parse(fs.readFileSync(new URL('../tools/abi3_usb_policy.json',import.meta.url),'utf8'));
assert.deepEqual(CRE3USB.policy,policy);
const first=policy.usb_chunked_min_app_build;
assert.ok(Number.isInteger(first) && first>policy.minimum_app_build);
assert.equal(LL.CHUNK,15104);
assert.equal(LL.chunkedBuild(first),true);
for(const b of [first-1,policy.minimum_app_build,null,undefined]) assert.equal(LL.chunkedBuild(b),false,String(b));
// The send allowlist takes 10 15 at 25 bytes and 10 16 at 9 bytes, nothing else of them.
const m=(...b)=>Uint8Array.from([...ML.PRE,0x10,...b,0xF7]);
assert.ok(ML.allowed(m(0x15,...new Array(16).fill(0))));
assert.ok(ML.allowed(m(0x16)));
assert.ok(!ML.allowed(m(0x15,...new Array(15).fill(0))));
assert.ok(!ML.allowed(m(0x16,0)));
const [small,large]=process.argv.slice(2,4).map(p=>new Uint8Array(fs.readFileSync(p)));
const build=process.argv[4]===undefined?first:Number(process.argv[4]);
assert.ok(Number.isInteger(build) && build>=first,'the build must have the chunked writer');
assert.ok(small && large && small.length<=15360 && large.length>15360,'pass a USB-size and a large engine file');
assert.throws(()=>CRE3USB.check(new Uint8Array(28673)),/invalid size/);
assert.equal(LL.checkEngine(large,build,true).size,large.length);
assert.throws(()=>LL.checkEngine(large,build),/invalid size/);

// The writer model: 0x15 / 0x16 only when chunked is set (other firmware gives no reply to them).
function unit({chunked=true,corruptAt=-1,failChunk=false,left=0}={}) {
 let phase=left,job=0,got=0,size=0,crc=0,base=0,total=0,result=1;const sent=[],file=new Uint8Array(28672),stage=new Uint8Array(16384);
 const reply=(sub,answer=1)=>link.feed(Uint8Array.from([...ML.PRE,0x10,sub,answer,phase,job,result,0,...ML.p7(got,3),...ML.p7(size,3),...ML.p7(crc,5),0,0xF7]));
 const link=new ML.Link(msg=>{
  sent.push([...msg]);const sub=msg[7];
  if(msg[6]===0x7D) {
   const addr=ML.g7(msg.subarray(7,12)),off=addr-0x400,back=new Uint8Array(32);back.set(stage.subarray(off,off+32));
   if(base+off===corruptAt)back[0]^=1;
   link.feed(Uint8Array.from([...ML.PRE,0x7D,...ML.p7(addr,5),...Array.from(back).flatMap(x=>[x>>4,x&15]),0xF7]));return;
  }
  if((sub===0x15 || sub===0x16) && !chunked) return;
  if(sub===0x16 && !total) return reply(sub,13);
  if(sub===0x0E || sub===0x15){phase=1;job=1;got=0;base=0;size=ML.g7(msg.subarray(16,19));crc=ML.g7(msg.subarray(19,24));total=sub===0x15?size:0;}
  if(sub===2) {
   const off=ML.g7(msg.subarray(8,11)),n=(msg.length-12)/2;
   if(phase!==1 || off!==got || (total && off-base+n>15104)) return reply(sub,6);
   for(let i=0;i<n;i++){stage[off-base+i]=msg[11+2*i]*16+msg[12+2*i];file[off+i]=stage[off-base+i];}
   got=off+n;
  }
  if(sub===0x16){phase=2;}
  if(sub===3 || sub===0x0D){phase=2;job=1;}
  if(sub===0x0F){phase=2;job=4;size=total || size;crc=ML.crc32(file.subarray(0,size));}
  if(sub===0x13){phase=2;job=2;}
  if(sub===0 && phase===2) {
   if(total && got<total){ if(failChunk){phase=3;result=9;} else {phase=1;base=got;} }
   else phase=3;
  }
  if(sub===0x7F){phase=0;total=0;}
  reply(sub);
 });
 return {card:new ML.Card(link,{drainMs:1,pollMs:1,replyMs:20,probeMs:20}),sent,file};
}
const subs=u=>u.sent.filter(x=>x[6]===0x10).map(x=>x[7]);

// USB-size files: the 0.3.2 sequence, no probe and no 10 15 / 16, on any build.
for(const at of [policy.minimum_app_build,build]) {
 const u=unit();await LL.put(u.card,small,at);
 const s=subs(u);assert.equal(s[0],0x0E);assert.ok(!s.includes(0x15) && !s.includes(0x16));
 assert.deepEqual(s.slice(-5),[3,0,15,0,127]);assert.deepEqual(u.file.subarray(0,small.length),small);
}
// A large file on a build before the chunked writer: refused before anything is sent.
{
 const u=unit({chunked:false});
 await assert.rejects(LL.put(u.card,large,policy.minimum_app_build,{file:'fmx.dse'}),/card reader/);
 assert.equal(u.sent.length,0);assert.equal(u.card.ctx.pending,null);
}
// The gate is the build alone (no 10 16 probe: it was not read-only). A build number that claims the writer on firmware
// without it: 10 15 gets no reply, a lost reply (pending), as for any request; nothing but 10 00 and 10 15 was sent.
{
 const u=unit({chunked:false});
 await assert.rejects(LL.put(u.card,large,build,{file:'fmx.dse'}),/no reply/);
 assert.deepEqual(subs(u),[0x00,0x15]);assert.ok(u.card.ctx.pending);
}
// A session left by an earlier host (staging, or done): ended with 10 7F before 10 15, never a 10 16 first.
for(const left of [1,3]) {
 const u=unit({left});await LL.put(u.card,large,build,{file:'fmx.dse'});
 assert.deepEqual(subs(u).slice(0,3),[0x00,0x7F,0x15]);
}
// The first chunk must hold the header and control records (64 + 8 C bytes, C at most 16): CHUNK always does.
assert.ok(64+8*16<=LL.CHUNK);
assert.match(html,/const first=64\+8\*blob\[26\];/);
// Supported: status, begin 15, two chunks of pieces each read back, 16, staging again, the last chunk with 03, verify, end.
{
 const u=unit();const asset=await LL.put(u.card,large,build,{file:'fmx.dse'});
 assert.equal(asset.size,large.length);assert.deepEqual(u.file.subarray(0,large.length),large);
 const s=subs(u);
 assert.deepEqual(s.slice(0,2),[0x00,0x15]);
 assert.equal(s.filter(x=>x===0x16).length,Math.ceil(large.length/15104)-1);
 assert.equal(s.filter(x=>x===2).length,Math.ceil(15104/32)+Math.ceil((large.length-15104)/32));
 assert.deepEqual(s.slice(-5),[3,0,15,0,127]);
 assert.equal(u.sent.filter(x=>x[6]===0x7D).length,Math.ceil(15104/32)+Math.ceil((large.length-15104)/32));
 const offsets=u.sent.filter(x=>x[6]===0x10 && x[7]===2).map(x=>ML.g7(Uint8Array.from(x).subarray(8,11)));
 assert.deepEqual(offsets,Array.from({length:offsets.length},(_,i)=>i<472?i*32:15104+(i-472)*32));
}
// A read-back fault in the second chunk stops before 10 16 / 03: the outcome is unknown (pending), as for 0E (the
// loader's rule for a staged copy it cannot confirm; module.py, which owns its transport, ends the session instead).
{
 const u=unit({corruptAt:15104+64});
 await assert.rejects(LL.put(u.card,large,build,{file:'fmx.dse'}),/chunk at 15104/);
 assert.ok(!subs(u).includes(3));assert.equal(subs(u).filter(x=>x===0x16).length,1);assert.ok(u.card.ctx.pending);
 // Check status after it: the staging session is ended by the loader itself (no restart advice), a scan is then due.
 const r=await u.card.reconcile();
 assert.ok(r.done && !/Restart/.test(r.text));assert.equal(subs(u).at(-1),0x7F);assert.equal(u.card.ctx.pending,null);assert.ok(u.card.ctx.needsScan);
}
// The unit's chunk job fails (card full, card pulled): a definite failure, the old file named, the session ended.
{
 const u=unit({failChunk:true});
 await assert.rejects(LL.put(u.card,large,build,{file:'fmx.dse'}),/old fmx\.dse is unchanged/);
 assert.ok(!subs(u).includes(3));assert.equal(subs(u).at(-1),0x7F);assert.equal(u.card.ctx.pending,null);
}
// The unit refuses a chunk after the first one and removes the partial file in a job (cardwrite.c cw_chunk: answer
// W_MODULE with state CW_JOB, then CW_DONE). The loader waits for the job, sends END once and shows that refusal.
function refusing({at=3,answer=8,polls=3,lose=false}={}) {
 const u=unit();const inner=u.card.link._send;let refused=false,asked=0;
 u.finish=()=>{polls=-1;};u.reported=large.length;
 const status=(sub,a,phase)=>u.card.link.feed(Uint8Array.from([...ML.PRE,0x10,sub,a,phase,1,phase===3?answer:0,0,...ML.p7(0,3),...ML.p7(u.reported,3),...ML.p7(0,5),0,0xF7]));
 u.card.link._send=msg=>{
  const sub=msg[7];
  if(msg[6]!==0x10) return inner(msg);
  if(!refused && sub===at){u.sent.push([...msg]);refused=true;return status(sub,answer,2);}
  if(refused && sub===0){u.sent.push([...msg]);if(lose)return;return status(sub,1,++asked>polls?3:2);}
  if(refused && sub===0x7F){u.sent.push([...msg]);return status(sub,asked>polls?1:3,asked>polls?0:2);}
  inner(msg);
 };
 return u;
}
for(const [at,answer,text] of [[3,8,/^Save engine refused\. The unit refused the file: it is not a valid engine file\.$/],
                               [0x16,8,/^Save engine chunk refused\. .*not a valid engine file\.$/],
                               [3,7,/^Save engine refused\. CRC-32 mismatch/]]) {
 const u=refusing({at,answer});
 await assert.rejects(LL.put(u.card,large,build,{file:'fmx.dse'}),e=>e.kind==='refused' && text.test(e.message));
 const s=subs(u),after=s.slice(s.indexOf(at)+1);
 assert.deepEqual(after,[0,0,0,0,0x7F],'polled until done, then one END and nothing else');
 assert.equal(s.filter(x=>x===at).length,1,'the write is not sent again');
 assert.equal(u.card.ctx.pending,null);
}
// The job does not finish in time, or the unit stops answering: unknown, as other jobs; no END, no resend.
for(const [options,kind] of [[{polls:1e9},'running'],[{lose:true},'unknown']]) {
 const u=refusing(options);u.card.o.jobMs=20;
 await assert.rejects(LL.put(u.card,large,build,{file:'fmx.dse'}),e=>e.kind===kind && /not a valid engine file/.test(e.message));
 assert.ok(u.card.ctx.pending && u.card.ctx.pending.chunked);
 assert.ok(!subs(u).includes(0x7F));assert.equal(subs(u).filter(x=>x===3).length,1);
}
// After such a timeout, Check status sends END once, and only for a finished write that fits the page's own pending
// write. Nothing is written again. CASE=<part of a name> runs those cases only.
const BEGINS=[0x0E,0x15,0x16,0x03];
const count=(u,list)=>subs(u).filter(x=>list.includes(x)).length;
async function timedOut(options) {
 const u=refusing(options);u.card.o.jobMs=20;u.card.o.settleMs=1;
 await assert.rejects(LL.put(u.card,large,build,{file:'fmx.dse'}),e=>e.kind===(options.lose?'unknown':'running'));
 return u;
}
const checkStatus=async u=>{const n=subs(u).length;await u.card.reconcile();return subs(u).slice(n);};
const cases={
 ...Object.fromEntries([[0x16,'chunk'],[3,'commit']].map(([at,name])=>[`own chunked write, ${name}: one END`,async()=>{
  const u=await timedOut({at,polls:1e9}),sent=count(u,BEGINS);u.finish();
  assert.deepEqual(await checkStatus(u),[0,0x7F]);assert.equal(count(u,BEGINS),sent);assert.equal(u.card.ctx.pending,null);
 }])),
 'a finished write of another size: no END':async()=>{
  const u=await timedOut({at:0x16,polls:1e9});u.finish();u.reported=large.length-1;
  assert.deepEqual(await checkStatus(u),[0]);
 },
 'still busy: no END':async()=>{
  const u=await timedOut({at:0x16,polls:1e9});
  assert.deepEqual(await checkStatus(u),[0]);assert.ok(u.card.ctx.pending);
 },
 'no status: no END':async()=>{
  const u=await timedOut({at:0x16,lose:true});
  await assert.rejects(u.card.reconcile(),e=>e.kind==='unknown');assert.equal(count(u,[0x7F]),0);assert.ok(u.card.ctx.pending);
 },
 // A staged session: END only on the link that the chunked install used. On another link it can be another writer's.
 'a staged session: END on the same link only':async()=>{
  for(const same of [true,false]) {
   const sent=[],link=new ML.Link(m=>{sent.push(m[7]);link.feed(Uint8Array.from([...ML.PRE,0x10,m[7],1,1,0,0,0,...ML.p7(0,3),...ML.p7(14000,3),...ML.p7(0,5),0,0xF7]));});
   const ctx={pending:{op:'engine-write',what:'Put engine on card',size:25600,chunked:true,link:same?link:{}}};
   const got=await new ML.Card(link,{settleMs:1,ctx}).reconcile();
   assert.deepEqual(sent,same?[0,0x7F]:[0]);
   if(same) assert.equal(ctx.pending,null);
   else {assert.ok(ctx.pending);assert.equal(got.running,true);assert.match(got.text,/Restart the unit/);}
  }
 },
 // After a reconnect another writer's finished job of the same size is not the observed one: the status is read only.
 'after a reconnect, a finished write of the same size: no END':async()=>{
  const u=await timedOut({at:0x16,polls:1e9}),sent=[];
  const link=new ML.Link(m=>{sent.push(m[7]);link.feed(Uint8Array.from([...ML.PRE,0x10,m[7],1,3,1,1,0,...ML.p7(0,3),...ML.p7(large.length,3),...ML.p7(0,5),0,0xF7]));});
  const card=new ML.Card(link,{ctx:u.card.ctx,settleMs:1}),got=await card.reconcile();
  assert.deepEqual(sent,[0]);assert.equal(card.ctx.pending,null);
  assert.equal(got.text,'No card job is running. Scan the card to examine the result before another write.');
 },
 // A finished write job of the size in question, while the pending operation only reads, or is no write session.
 ...Object.fromEntries(['scan','list','verify','delete','engine-delete','pointer'].map(op=>[`pending ${op}: no END`,async()=>{
  const sent=[],link=new ML.Link(m=>{sent.push(m[7]);link.feed(Uint8Array.from([...ML.PRE,0x10,m[7],1,3,1,1,0,...ML.p7(0,3),...ML.p7(large.length,3),...ML.p7(0,5),0,0xF7]));});
  const card=new ML.Card(link,{settleMs:1,ctx:{pending:{op,what:op,size:large.length}}});
  await card.reconcile();assert.deepEqual(sent,[0]);assert.equal(card.ctx.pending,null);
 }])),
};
for(const [name,run] of Object.entries(cases)) {
 if(process.env.CASE && !name.includes(process.env.CASE)) continue;
 try {await run();} catch(e) {e.message=`${name}: ${e.message}`;throw e;}
}
// The page: card-only rows switch to an install button on chunked firmware only; a local large file likewise.
assert.match(html,/if\(item\.cardOnly && !LL\.chunkedBuild\(appBuild\)\) \{line\(t,`Card install only:/);
assert.match(html,/try \{item\.asset=await LL\.checkAsset\(blob,entry,build \?\? CRE3USB\.policy\.minimum_app_build,true\);\} catch\(e\) \{item\.assetError=e\.message;\}/);
assert.match(html,/if\(large && !LL\.chunkedBuild\(appBuild\)\) throw new ML\.CardError\('invalid',`The engine file is \$\{file\.size\} bytes, above the USB limit/);
console.log('loader chunked engine install tests passed');
// A refusal made before a unit is connected (no unit: the released minimum build) is not pinned: the catalogue is checked again for the build of
// the unit that connects, and every pinned item remembers the build it was checked for.
assert.match(html,/if\(cataloguePromise && catalogueBuild!==appBuild\) cataloguePromise=null;/);
assert.match(html,/const build=catalogueBuild=appBuild;/);
assert.match(html,/if\(previous && !previous\.retryable && previous\.build===build && \(previous\.asset \|\| previous\.error \|\| previous\.assetError\)\) return;/);
assert.match(html,/const item=\{entry,origin:'catalogue',build\};/);
assert.doesNotMatch(html,/checkAsset\([^)]*appBuild \?\? CRE3USB\.policy\.minimum_app_build,true\);\} catch\(e\) \{item\.assetError/);
