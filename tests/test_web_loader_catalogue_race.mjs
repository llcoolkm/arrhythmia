// The loader's engine catalogue runs (loadCatalogue) when the unit's build changes while an earlier run is still waiting for the network:
// only the run of the current generation may write the engine map, the entries and the promise. Real loader text and the real checker
// (the wasm of the page); only fetch completion is controlled. A valid FM 3 descriptor file (1359 bytes, tests/fixtures/fm3-small.dse)
// is admitted for the FM 3 build and refused with no unit (the released minimum build).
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
assert.throws(()=>LL.checkEngine(blob,CRE3USB.policy.minimum_app_build),/./);   // refused with no unit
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
const accepted=s=>!!s.item.asset && s.item.build===gate && !s.item.error;
const refused=s=>!s.item.asset && !!s.item.error && s.item.build===null;

// Two builds: [first, second]; the first run starts with the first build, a unit connects or leaves, the second run starts.
const transitions={'no unit then the FM 3 build':[null,gate,accepted],'the FM 3 build then no unit':[gate,null,refused]};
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
