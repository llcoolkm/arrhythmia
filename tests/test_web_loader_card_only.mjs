// Card-only engines in the loader catalogue: listed and marked, never invalidating the other rows. No device, no network.
import fs from 'node:fs';
import assert from 'node:assert/strict';
const html=fs.readFileSync(new URL('../web/loader.html',import.meta.url),'utf8');
const part=n=>html.slice(html.indexOf(`/* ${n} BEGIN */`),html.indexOf(`/* ${n} END */`));
const {LL,CRE3USB}=new Function(part('MLCORE')+'\n'+part('LLCORE')+'\nreturn {LL,CRE3USB};')();
const file=JSON.parse(fs.readFileSync(new URL('../tools/abi3_usb_policy.json',import.meta.url),'utf8'));
assert.equal(CRE3USB.policy.usb_max_bytes,15360);
assert.equal(CRE3USB.policy.file_max_bytes,28672);
assert.deepEqual(CRE3USB.policy,file);
assert.equal('max_bytes' in CRE3USB.policy,false);
const row=(name,size,extra={})=>({name,file:name.toLowerCase()+'.dse',sha256:'a'.repeat(64),size,kind:name.charCodeAt(0)%100+1,
 version:'1.0.0',author:'km',licence:'MIT',status:'community',...extra});
const list=rows=>LL.catalogue({format:'engine-catalogue/1',engines:rows});
// The listing gate: on in the shipped policy (issue 161: the chunked USB install was read back on the unit).
assert.equal(CRE3USB.policy.card_install_listed,true);
// The shipped catalogue: the route of each row from its size, no install key needed; fm.dse 3.0.1 is above the USB
// staging area and is listed as a card row (showEngines writes it over USB on firmware with the chunked writer).
const shipped=JSON.parse(fs.readFileSync(new URL('../web/engines/index.json',import.meta.url),'utf8'));
assert.deepEqual(list(shipped.engines).map(r=>[r.file,r.install]),
 shipped.engines.map(r=>[r.file,r.size>CRE3USB.policy.usb_max_bytes?'card':'usb']));
assert.deepEqual(shipped.engines.filter(r=>r.size>CRE3USB.policy.usb_max_bytes).map(r=>r.file),['fm.dse']);
// The shipped FM row on the page's route (showEngines): the catalogue file passes its identity and gate checks as a
// card row for a unit at the FM gate and is refused for no unit (the released minimum); the row is written over USB in
// chunks where chunkedBuild holds (from usb_chunked_min_app_build) and shows the card reader text below it.
const fmRow=list(JSON.parse(JSON.stringify(shipped.engines))).find(r=>r.file==='fm.dse');
const fmBlob=new Uint8Array(fs.readFileSync(new URL('../web/engines/fm.dse',import.meta.url)));
const fmBuild=Math.max(CRE3USB.policy.fm3_from_app_build,CRE3USB.policy.format_minor_2_from_app_build,CRE3USB.policy.usb_chunked_min_app_build);
assert.equal(fmRow.install,'card');
assert.equal(fmRow.version,'3.0.1');
assert.equal((await LL.checkAsset(fmBlob,fmRow,fmBuild,true)).version,'3.0.1');
assert.match((await LL.checkAsset(fmBlob,fmRow,CRE3USB.policy.minimum_app_build,true)).problems.join(),new RegExp(`This engine needs firmware build ${fmBuild} or newer`));
assert.equal(LL.chunkedBuild(fmBuild),true);
assert.equal(LL.chunkedBuild(CRE3USB.policy.usb_chunked_min_app_build-1),false);
assert.match(LL.cardOnlyText(fmRow.size,'fm.dse'),new RegExp(`card reader, or install firmware build ${CRE3USB.policy.usb_chunked_min_app_build} or newer, which takes it over USB`));
// With the gate off a card-only row is refused, with or without usb_chunked_min_app_build (which only selects the
// route of a listed row).
CRE3USB.policy.card_install_listed=false;
assert.throws(()=>list(JSON.parse(JSON.stringify(shipped.engines))),/not listed/);
const chunkedFirst=CRE3USB.policy.usb_chunked_min_app_build;
assert.ok(Number.isInteger(chunkedFirst));
assert.throws(()=>list([row('Ddd',24164,{install:'card'})]),/not listed/);
delete CRE3USB.policy.usb_chunked_min_app_build;   // the 0.3.2 policy
assert.throws(()=>list([row('Ddd',24164,{install:'card'})]),/not listed/);
assert.equal(list([row('Aaa',15329)]).length,1);
CRE3USB.policy.usb_chunked_min_app_build=chunkedFirst;
CRE3USB.policy.card_install_listed=true;   // the shipped value again; the rest of this file tests the listing itself
// A card-only row beside USB rows: all returned, the large one marked.
const rows=list([row('Aaa',15329),row('Bbb',15360),row('Ccc',15361),row('Ddd',24164,{install:'card'}),row('Eee',28672)]);
assert.deepEqual(rows.map(r=>r.install),['usb','usb','card','card','card']);
// A stated route must agree with the size, in both directions.
assert.throws(()=>list([row('Fff',24164,{install:'usb'})]),/install route/);
assert.throws(()=>list([row('Fff',15360,{install:'card'})]),/install route/);
assert.throws(()=>list([row('Fff',15360,{install:5})]),/install route/);
// The card bound and the old bound for a too small file still refuse.
assert.throws(()=>list([row('Fff',28673)]),/identity/);
assert.throws(()=>list([row('Fff',63)]),/identity/);
assert.throws(()=>list([row('Fff',20000,{extra:1})]),/entry/);
// USB check path unchanged: the validator still refuses a file above the USB limit.
// The static validator takes the card bound; USB eligibility by size and firmware build is LL's (chunkedBuild).
assert.throws(()=>CRE3USB.check(new Uint8Array(28673)),/invalid size/);
assert.throws(()=>CRE3USB.check(new Uint8Array(15361)),/CRE3 check/);
// The page's own routing: the card-only item is fetched and hash pinned, rendered without a write button.
assert.match(html,/if\(entry\.install==='card'\) \{/);
assert.match(html,/item\.cardOnly=true;/);
assert.match(html,/await LL\.sha256\(blob\)!==entry\.sha256/);
assert.match(html,/if\(item\.cardOnly && !LL\.chunkedBuild\(appBuild\)\) \{line\(t,`Card install only:/);
// Trust in a card file with a catalogue name: only the same size, kind and whole-file CRC counts as reviewed.
const fn=n=>html.slice(html.indexOf(`function ${n}(`),html.indexOf('\n}\n',html.indexOf(`function ${n}(`))+3);
const {cardMatches,reviewedOnCard}=new Function('engineFiles','snapshotRef','const snapshot=snapshotRef;'+fn('cardMatches')+fn('reviewedOnCard')+'return {cardMatches,reviewedOnCard};')
 (new Map(),null);
const item={entry:{size:24164},cardKind:9,cardCrc:123456};
const card=(o={})=>({type:2,file:'LARGE.DSE',compatible:1,size:24164,kind:9,crc:123456,...o});
assert.equal(cardMatches(item,card()),true);
for(const o of [{size:24165},{kind:8},{crc:1},{compatible:2}]) assert.equal(cardMatches(item,card(o)),false,JSON.stringify(o));
assert.equal(cardMatches({...item,error:'x'},card()),false);
assert.equal(cardMatches(item,undefined),false);
const make=(map,rows)=>new Function('engineFiles','snapshot',fn('cardMatches')+fn('reviewedOnCard')+'return reviewedOnCard;')(map,{rows});
const known=new Map([['large.dse',{...item,cardOnly:true}],['small.dse',{entry:{}}]]);
assert.equal(make(known,[card()])('large.dse'),true);
assert.equal(make(known,[card({crc:9})])('large.dse'),false,'same name, different file: confirmation stays');
assert.equal(make(known,[])('large.dse'),false);
assert.equal(make(known,[])('small.dse'),true,'USB rows keep their previous behaviour');
assert.equal(make(known,[])('other.dse'),false);
console.log('loader card-only catalogue tests passed');
