import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import vm from "node:vm";
import {spawnSync} from "node:child_process";

const source=readFileSync("include/WebDashboardPage.h","utf8").split("<script>")[1].split("</script>")[0];
// Parse the complete script, including the mobile UI, even without a DOM.
new vm.Script(source);
const model=source.split("// DOM:")[0];
assert.ok(model.length<source.length);
const sandbox=vm.createContext({Blob,TextEncoder,TextDecoder,CompressionStream,DecompressionStream,Uint8Array,console});
const api=vm.runInContext(model+"\n({defaultMeta,validateLayout,pack,unpack,crc32,fit,mount,resize,objectVertices,inside,project})",sandbox);
const meta=api.defaultMeta(),{g,sizes}=api.validateLayout(meta);
assert.equal(api.crc32(new TextEncoder().encode("123456789")),0xcbf43926);
assert.equal(g.fans[0].xyz[2],437);
assert.equal(g.fans[2].xyz[0],437);
assert.equal(g.fans[6].xyz[0],13);
assert.equal(g.fans[7].xyz[2],13);
api.resize(g,sizes,[391,205,325]);
assert.equal(g.fans[2].xyz[0],378);
assert.equal(g.fans[0].xyz[2],312);
api.mount(g.fans[4],"cpu",g.dimensions,120);
assert.equal(g.fans[4].xyz[2],214);
assert.equal(g.fans[4].rotation.join(","),"0,0,90");
g.fans[4].rotation=[17,37,123];api.fit(g.fans[4],"fan",120,g.dimensions);
assert.ok(api.inside(api.objectVertices(g.fans[4],"fan",120),g.dimensions));
g.strips[2]={xyz:[190,40,70],size:[273,12,5],rotation:[0,90,0]};api.fit(g.strips[2],"bar",120,g.dimensions);
assert.ok(api.inside(api.objectVertices(g.strips[2],"bar",120),g.dimensions));
meta.settings.caseGeometryV1=JSON.stringify(g);
meta.settings["channelNames/FAN/5"]="Кулер CPU";
meta.settings["installedArgbMaskV1"]="127";
const packed=await api.pack(meta),restored=await api.unpack(packed);
assert.equal(JSON.stringify(restored),JSON.stringify(meta));
assert.ok(packed.length<=4096);
const py=spawnSync("python",["-c", 
    "import sys; from pc_app.portable_metadata import decode,encode; obj=decode(bytes.fromhex(sys.stdin.read())); assert obj['settings']['channelNames/FAN/5']=='Кулер CPU'; print(encode(obj).hex())"
],{input:Buffer.from(packed).toString("hex"),encoding:"utf8"});
assert.equal(py.status,0,py.stderr);
const canonical=await api.unpack(Uint8Array.from(Buffer.from(py.stdout.trim(),"hex")));
assert.equal(JSON.parse(canonical.settings.caseGeometryV1).dimensions.join(","),"391,205,325");
assert.equal(JSON.parse(canonical.settings.caseGeometryV1).strips[2].size.join(","),"273,12,5");
assert.equal(canonical.settings.installedArgbMaskV1,"127");
const invalid=api.defaultMeta();invalid.settings.caseFanSizesV1="[100,120,120,120,120,120,120,120]";
await assert.rejects(()=>api.pack(invalid));
console.log("Browser model, deflate/CRC and Python schema interoperability passed.");
