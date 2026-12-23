// The loader's engine catalogue runs (loadCatalogue) when the unit's build changes while an earlier run is still waiting for the network:
// only the run of the current generation may write the engine map, the entries and the promise. Real loader text and the real checker
// (the wasm of the page); only fetch completion is controlled. A valid FM 3 descriptor file (1359 bytes, tests/fixtures/fm3-small.dse)
// has no warning for the FM 3 build and has one with no unit (the released minimum build).
//   node tests/test_web_loader_catalogue_race.mjs [fm3-small.dse]
import fs from 'node:fs';
import crypto from 'node:crypto';
import assert from 'node:assert/strict';
const html=fs.readFileSync(process.env.LOADER_HTML??new URL('../web/loader.html',import.meta.url),'utf8');   // LOADER_HTML: another loader text, to see the test fail on the old one
const part=n=>html.slice(html.indexOf(`/* ${n} BEGIN */`),html.indexOf(`/* ${n} END */`));
const {ML,LL,CRE3USB}=new Function(part('MLCORE')+'\n'+part('LLCORE')+'\nreturn {ML,LL,CRE3USB};')();
const blob=new Uint8Array(fs.readFileSync(process.argv[2]??new URL('./fixtures/fm3-small.dse',import.meta.url)));
const gate=CRE3USB.policy.fm3_from_app_build;
const asset=LL.checkEngine(blob,gate);
const entry={name:'FM3 test',file:'fm3test.dse',sha256:crypto.createHash('sha256').update(blob).digest('hex'),size:blob.length,kind:asset.kind,version:asset.version,author:'Test',licence:'MIT',status:'community'};
assert.ok(LL.checkEngine(blob,CRE3USB.policy.minimum_app_build).problems.length);   // a warning with no unit
assert.deepEqual(asset.problems,[]);
const start=html.indexOf('let catalogueEntries='),end=html.indexOf('async function takeEngineFile',start);
assert.ok(start>0 && end>start);

// A fetch whose answers are held until the test releases them, in the order the loader asked: calls[i] = {url, release()}.
function rig() {
 const calls=[];
 const fetch=url=>new Promise((resolve,reject)=>{
  const body=url==='engines/index.json'?JSON.stringify({format:'engine-catalogue/1',engines:[entry]}):blob;
  calls.push({url,release:()=>resolve(new Response(body)),fail:()=>reject(new Error('network'))});
 });
 const host=new Function('ML','LL','CRE3USB','fetch','log',`let snapshot=null,appBuild=null;${html.slice(start,end)}
return {setBuild(v){appBuild=v;},load:loadCatalogue,state(){return {catalogueBuild,item:engineFiles.get('fm3test.dse'),promise:cataloguePromise};}};`)(ML,LL,CRE3USB,fetch,()=>{});
 const settle=()=>new Promise(r=>setTimeout(r,5));
 // release the next held call of the run that asked it (index, then the file), and let the loader go on
 const step=async i=>{calls[i].release();await settle();};
 return {host,calls,step,settle};
}
const accepted=s=>!!s.item.asset && !s.item.asset.problems.length && s.item.build===gate && !s.item.error;
const warned=s=>!!s.item.asset?.problems.length && s.item.build===null && !s.item.error;

// Two builds: [first, second]; the first run starts with the first build, a unit connects or leaves, the second run starts.
const transitions={'no unit then the FM 3 build':[null,gate,accepted],'the FM 3 build then no unit':[gate,null,warned]};
for(const [name,[b1,b2,ok]] of Object.entries(transitions)) {
 // The old run's index answer arrives after the new run is complete (calls: 0 old index, 1 new index, 2 new file).
 {
  const t=rig();t.host.setBuild(b1);const old=t.host.load();await t.settle();
  t.host.setBuild(b2);const now=t.host.load();await t.settle();
  await t.step(1);await t.step(2);await now;
  assert.ok(ok(t.host.state()),name+': the new run is complete');
  const item=t.host.state().item,promise=t.host.state().promise;
  await t.step(0);await t.settle();
  assert.equal(t.calls.length,3,name+': the old run asks for no file after it was superseded');
  assert.equal(t.host.state().item,item,name+': the old index answer wrote nothing');
  assert.ok(ok(t.host.state()),name);
  assert.equal(t.host.state().promise,promise,name+': the promise stays');
  await t.host.load();assert.equal(t.calls.length,3,name+': a later scan does not run again');assert.ok(ok(t.host.state()),name);
 }
 // The old run's index answer arrives first, its file is held; the new run completes; then the old file arrives.
 {
  const t=rig();t.host.setBuild(b1);const old=t.host.load();await t.settle();
  await t.step(0);                                     // old index, the old file is asked (call 1)
  assert.equal(t.calls.length,2);
  t.host.setBuild(b2);const now=t.host.load();await t.settle();
  await t.step(2);await t.step(3);await now;           // new index, new file
  assert.ok(ok(t.host.state()),name+': the new run is complete');
  const item=t.host.state().item;
  await t.step(1);await old;await t.settle();         // the old file
  assert.equal(t.host.state().item,item,name+': the old file answer wrote nothing to the map');
  assert.ok(ok(t.host.state()),name);
  await t.host.load();assert.ok(ok(t.host.state()),name);
 }
 // The old run finishes before the new one starts: the new run replaces its item, whichever the build.
 {
  const t=rig();t.host.setBuild(b1);const old=t.host.load();await t.settle();
  await t.step(0);await t.step(1);await old;
  t.host.setBuild(b2);const now=t.host.load();await t.settle();
  await t.step(2);await t.step(3);await now;
  assert.ok(ok(t.host.state()),name);
 }
}
// A failed index fetch of a superseded run does not reset the promise of the current run.
{
 const t=rig();t.host.setBuild(null);const old=t.host.load();await t.settle();
 t.host.setBuild(gate);const now=t.host.load();await t.settle();
 const promise=t.host.state().promise;
 await t.step(1);await t.step(2);await now;
 t.calls[0].fail();await old;await t.settle();
 assert.equal(t.host.state().promise,promise);
 assert.ok(accepted(t.host.state()));
 await t.host.load();assert.equal(t.calls.length,3);
}
console.log('loader catalogue generation tests passed');

// ---- what "Put engines on the card" writes, with the real page functions and a stub of the page's elements
const official={...entry,status:'official'};
const rowsEnd=html.indexOf('async function scan() {',start);
function element() {
 return {children:[],dataset:{},style:{},textContent:'',files:[],
  appendChild(c){this.children.push(c);return c;},append(...c){this.children.push(...c);},replaceChildren(...c){this.children=[...c];},
  setAttribute(){},addEventListener(){}};
}
function page(options={}) {
 const elements=new Map(),$=id=>elements.get(id) || elements.set(id,element()).get(id);
 const el=(tag,text,cls)=>{const e=element();if(text!=null)e.textContent=text;if(cls)e.className=cls;return e;};
 const line=(box,text,cls)=>box.appendChild(el('div',text,cls||''));
 const logged=[],written=[],down={index:false},bytes=options.blob ?? blob;
 const row={...official,size:bytes.length,sha256:crypto.createHash('sha256').update(bytes).digest('hex')};
 const fetch=async url=>{if(down.index && url==='engines/index.json') throw new Error('network');
  return new Response(url==='engines/index.json'?JSON.stringify({format:'engine-catalogue/1',engines:[row]}):bytes);};
 const window={confirm:()=>{options.onConfirm?.();return true;}};
 const host=new Function('ML','LL','CRE3USB','fetch','window','document','$','el','line','log','status','act','written',`
let snapshot=null,appBuild=null,selectedPack=null,running=false,connecting=false,supported=false,session=null;const ctx={pending:null};
function refresh(){}
${html.slice(start,rowsEnd)}
async function scan(){}
return {connect(build){appBuild=build;snapshot=build===null?null:{rows:[],flags:0};},load:loadCatalogue,show:showEngines,pending:()=>officialPending().map(([f])=>f),putAll,
 box:()=>$('engines')};`)(ML,LL,CRE3USB,fetch,window,{querySelectorAll:()=>[],querySelector:()=>null},$,el,line,s=>logged.push(s),()=>{},
  async what=>{written.push(what);return {ok:true};},written);
 const texts=e=>[e.textContent,...e.children.flatMap(texts)].filter(Boolean);
 const box=()=>host.box().children[0].children.find(c=>c.type==='checkbox');
 const tick=on=>{const cb=box();cb.checked=on;cb.onchange();};
 return {host,down,logged,written,box,tick,text:()=>texts(host.box())};
}
const warnedBuild=CRE3USB.policy.minimum_app_build,file=entry.file;
// A tick made with no unit, when no warning showed, does not count once the row warns; a tick after that does.
{
 const p=page();await p.host.load();p.host.show();p.tick(false);p.tick(true);
 p.host.connect(warnedBuild);await p.host.load();p.host.show();
 assert.deepEqual(p.host.pending(),[],'the old tick');assert.equal(p.box().checked,false);
 assert.ok(p.text().includes(LL.SAMPLES));
 p.tick(true);assert.deepEqual(p.host.pending(),[file]);p.host.show();assert.equal(p.box().checked,true);
 // an untick is kept, also for a build without the warning
 p.tick(false);p.host.connect(gate);await p.host.load();p.host.show();assert.deepEqual(p.host.pending(),[]);assert.equal(p.box().checked,false);
}
// The unit changes and the list cannot be read again, or not yet: the old item gets the warnings of this unit.
{
 const p=page();p.host.connect(gate);await p.host.load();p.host.show();
 assert.deepEqual(p.host.pending(),[file]);
 p.down.index=true;p.host.connect(warnedBuild);
 assert.deepEqual(p.host.pending(),[],'before the refresh');
 await p.host.load();assert.deepEqual(p.host.pending(),[],'after a failed refresh');
 p.host.show();assert.ok(p.text().includes(LL.SAMPLES));
}
// The warning appears between the list and the write: nothing is written.
{
 let p;p=page({onConfirm:()=>p.host.connect(warnedBuild)});p.host.connect(gate);await p.host.load();p.host.show();
 await p.host.putAll();
 assert.deepEqual(p.written,[]);assert.match(p.logged.join('\n'),/not written/);
}
// An ignored optional label is a note on the row: the engine stays selected and there is no samples line.
{
 const noted=new Uint8Array(fs.readFileSync(new URL('../web/engines/formant.dse',import.meta.url)));
 const view=new DataView(noted.buffer),H=view.getUint16(4,true);
 let at=64+8*noted[26];while(noted[at]!==0x12) {assert.ok(noted[at]!==255,'the file has a control label');at+=2+noted[at+1];}
 noted[at+3]=1;view.setUint32(60,0,true);view.setUint32(60,ML.crc32(noted.subarray(0,H)),true);
 const facts=LL.checkEngine(noted,warnedBuild);
 assert.deepEqual(facts.problems,[]);assert.ok(facts.warnings.length);
 Object.assign(official,{kind:facts.kind,version:facts.version});
 for(const build of [null,warnedBuild]) {
  const p=page({blob:noted});p.host.connect(build);await p.host.load();p.host.show();
  assert.equal(p.text().filter(t=>t==='Ignored invalid optional control label.').length,1,String(build));
  assert.ok(!p.text().includes(LL.SAMPLES));assert.equal(p.box().checked,true);
 }
}
console.log('loader selection and note tests passed');
