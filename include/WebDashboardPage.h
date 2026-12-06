#pragma once
// Included by WebControl.cpp. Self-contained assets, no CDN or credentials.
// Model-only functions above the DOM marker are also exercised by Node tests.
const char kPage[]=R"WEBPAGE(<!doctype html>
<html lang="uk"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>FanARGB · ESP32</title><style>
*{box-sizing:border-box}html{color-scheme:light}body{margin:0;background:#f3f3f3;color:#202124;font:14px "Segoe UI",system-ui,sans-serif}
.shell{display:grid;grid-template-columns:210px minmax(0,1fr);min-height:100vh}.sidebar{border-right:1px solid #d1d1d1;background:#eaeaea;padding:17px 10px}
.brand{padding:0 9px 18px}.brand strong{font-size:23px;display:block}.nav{display:flex;gap:4px;flex-direction:column}.nav button{text-align:left;background:transparent;border-color:transparent;border-radius:0;padding-inline:10px}
.nav button[aria-pressed=true]{background:#d9d9d9;border-color:transparent;border-left:3px solid #087bc1;color:#171717;font-weight:650;padding-left:8px}
.workspace{min-width:0}header{position:sticky;top:0;z-index:1;display:flex;gap:10px;align-items:center;flex-wrap:wrap;justify-content:space-between;background:#efefef;border-bottom:1px solid #d1d1d1;padding:8px 18px}main{max-width:1300px;padding:16px 18px;margin:auto}
h1{font-size:25px;margin:0 0 12px}h2{font-size:17px;margin:0 0 10px}h3{font-size:14px;color:#323b43;margin:14px 0 5px}
p,small,.minor{color:#4b525a;overflow-wrap:anywhere}p{margin:8px 0}
section,.panel{border:1px solid #d2d2d2;background:#fff;border-radius:6px;padding:13px;margin:10px 0}
label{display:block;color:#40464e;font-size:12px;margin:6px 0 4px}
input,select,button{font:inherit;max-width:100%;min-width:0;background:#f5f5f5;border:1px solid #aeb4ba;color:#21252a;border-radius:4px;padding:6px 8px}
input[type=text],input[type=number],select{width:100%;background:#fff}input[type=color]{min-width:46px;height:34px;padding:2px}input[type=checkbox]{width:19px;height:19px;accent-color:#087bc1}
button{cursor:pointer;min-height:34px}button:disabled{opacity:.53;cursor:default}button.primary,button[aria-pressed=true]{background:#096eae;border-color:#096eae;color:#fff}button:focus-visible,input:focus-visible,select:focus-visible{outline:2px solid #087bc1;outline-offset:2px}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,230px),1fr));gap:9px}
.card{border:1px solid #d5d8da;border-radius:5px;padding:11px;min-width:0}.card button{margin:3px 3px 0 0}
.row{display:flex;gap:6px;align-items:center;flex-wrap:wrap}.row>*{min-width:0}.tabs{border-bottom:1px solid #d1d1d1;padding-bottom:6px}
.row input[type=number]{width:86px}.value{font-size:20px;color:#096eae;font-weight:600}.warn{color:#8e3500}
.readback{line-height:1.55}.graph-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,320px),1fr));gap:10px}.graph-grid section{margin:0}
.graph{display:block;width:100%;height:auto;background:#f6f8fa;border-radius:4px}.graph text{fill:#45505c;font-size:11px}.graph line{stroke:#d4dce3}.graph path{fill:none;stroke-width:2;stroke-linecap:round;stroke-linejoin:round}
.primary-series{--series:#086d9e}.secondary-series{--series:#9b481f}.graph path{stroke:var(--series)}.graph path.secondary-series{stroke-dasharray:4 3}.graph circle{fill:var(--series)}.legend span{color:var(--series);font-weight:650}
.diag-list{list-style:none;padding:0;margin:8px 0}.diag-line{display:grid;grid-template-columns:minmax(110px,1.1fr) minmax(120px,2fr) minmax(120px,auto);gap:8px;align-items:center;border-top:1px solid #ddd;padding:7px 0}.diag-line strong,.diag-line span{overflow-wrap:anywhere}
.diag-line .warn{font-weight:600}.reading{display:block;font-size:24px;font-weight:650;color:#096eae;margin-top:5px}
.layout{display:grid;grid-template-columns:minmax(0,1.6fr) minmax(250px,1fr);gap:13px;align-items:start}
.fields{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:7px}
#case{display:block;width:100%;height:auto;max-height:600px;background:#111b27;border:1px solid #344357;border-radius:9px;aspect-ratio:1.15}
svg text{font-family:system-ui,sans-serif;fill:#cfdeeb;pointer-events:none}.part{cursor:pointer}
#syncStatus{min-height:2.6em}#faultShortcut{font-weight:600}
[hidden]{display:none!important}
@media(max-width:760px){.shell{grid-template-columns:minmax(0,1fr)}.sidebar{border-right:0;border-bottom:1px solid #d1d1d1;padding:9px}.brand{padding:0 0 6px}.brand strong{font-size:18px}.nav{flex-direction:row;flex-wrap:wrap}.nav button,.nav button[aria-pressed=true]{flex:1 1 auto;padding-inline:6px;text-align:center;overflow-wrap:anywhere}header,main{padding:9px}.layout{grid-template-columns:minmax(0,1fr)}.fields input{font-size:15px;padding:7px}section{padding:10px}#case{max-height:460px}}
@media(max-width:440px){.diag-line{grid-template-columns:minmax(0,1fr) minmax(0,1.3fr)}.diag-line button{grid-column:1/-1;justify-self:start}}
</style></head><body>
<div class="shell"><aside class="sidebar"><div class="brand"><strong>FanARGB</strong><small>ESP32-S3 · локальне керування</small></div>
<nav class="nav" aria-label="Основне меню"><button id="coolTab" aria-pressed="true">Охолодження</button><button id="lightTab" aria-pressed="false">Підсвітка</button><button id="graphsTab" aria-pressed="false">Графіки</button><button id="settingsTab" aria-pressed="false">Налаштування</button></nav></aside>
<div class="workspace"><header><span id="status" role="status" class="minor">Підключення…</span><span id="version" class="minor"></span><button id="faultShortcut" class="warn" hidden>Діагностика</button></header>
<main>
<p id="actionStatus" role="status" hidden></p>
<div id="coolPage"><h1>Охолодження</h1><section><h2>Канали FAN</h2><p><small>Телеметрія ESP32 · ручний PWM не обходить тепловий захист.</small></p><div id="fans" class="grid"></div></section></div>
<div id="lightPage" hidden><h1>Підсвітка</h1><section><h2>Канали ARGB</h2><div id="lights" class="grid"></div></section><section><h2>Групові ефекти</h2><p><small>Поточні ефекти; зміни тут діють у RAM.</small></p><div id="groups" class="grid"></div></section></div>
<div id="graphsPage" hidden><h1>Графіки</h1><div class="row"><label for="graphChannel">Канал FAN</label><select id="graphChannel" style="width:auto"></select></div><p id="graphStatus" role="status">Чекаємо на зразки ESP32…</p><div id="graphs" class="graph-grid"></div><p><small>Останні 120 с у цій вкладці. Пропуски означають, що ESP32 не повідомив значення або не відповів. Історія не зберігається.</small></p></div>
<div id="settingsPage" hidden><h1>Налаштування</h1><nav class="row tabs" aria-label="Налаштування"><button id="diagTab" aria-pressed="true">Діагностика</button><button id="firmTab" aria-pressed="false">Прошивка</button><button id="caseTab" aria-pressed="false">Макет корпуса</button></nav>
<section id="diagPage"><h2>Діагностика FAN</h2><p id="diagSummary">Чекаємо на дані ESP32…</p><p id="hardwareSummary" class="minor"></p><p id="resetStatus" role="status"></p><ul id="faultChannels" class="diag-list"></ul><h3>Журнал подій ESP32</h3><p><small>Час — від старту контролера на момент події. Скидання каналу не видаляє журнал.</small></p><ul id="faultHistory" class="diag-list"></ul></section>
<section id="firmPage" hidden><h2>Прошивка</h2><p id="installedVersion">Очікуємо версію ESP32…</p><p>Оновлення з браузера недоступне. Використовуй вкладку «Прошивка» в FanARGBControl для парного Wi-Fi OTA або USB.</p></section>
<section id="layoutPage" hidden><h2>Фізичний макет · NVS ESP32</h2><p id="syncStatus" role="status">Зчитування…</p>
<div class="row"><button id="readMeta">Зчитати ESP</button><button id="saveMeta" class="primary" disabled>Зберегти в ESP</button><button id="createMeta" hidden>Створити макет</button></div>
<div id="caseEditor" hidden>
<div class="layout"><div><div class="row"><label for="view">Проєкція</label><select id="view" style="width:auto"><option value="iso">Ізометрія</option><option value="side">Збоку</option><option value="front">Спереду</option><option value="top">Зверху</option></select></div>
<svg id="case" viewBox="0 0 560 490" aria-label="2.5D макет корпуса"></svg>
<small>Розміри у мм. Натисни на вентилятор або планку, щоб вибрати. Схема не є розрахунком зазорів.</small></div>
<div id="caseFields"><h3>Габарити корпуса X / Y / Z</h3><div class="fields"><label>Глибина<input id="dimX" type="number" min="160" max="1000" step="1"></label><label>Ширина<input id="dimY" type="number" min="160" max="1000" step="1"></label><label>Висота<input id="dimZ" type="number" min="160" max="1000" step="1"></label></div>
<button id="preset">Vinga Elegant · 391 × 205 × 325</button>
<h3>Канал</h3><div class="row"><select id="channel" style="width:auto"></select><label>FAN <input id="fanInstalled" type="checkbox"></label><label>ARGB <input id="argbInstalled" type="checkbox"></label></div>
<div class="row"><label>Назва FAN<input id="fanName" type="text" maxlength="32"></label><label>Назва ARGB<input id="argbName" type="text" maxlength="32"></label></div>
<label>Тип ARGB<select id="argbKind"><option value="ring">Кільце вентилятора</option><option value="bar">Окрема планка</option></select></label>
<label>Об’єкт<select id="object"><option value="fan">Вентилятор</option><option value="bar">ARGB-планка</option></select></label>
<div id="fanFields"><label>Кріплення<select id="mount"></select></label><label>Розмір вентилятора<select id="size"><option>80</option><option>92</option><option>120</option><option>140</option></select></label><label>Потік<select id="air"><option value="in">Вдув</option><option value="out">Видув</option></select></label></div>
<div id="barFields" hidden><label>Довжина планки, мм (переріз 12 × 5)<input id="barLength" type="number" min="1" max="1000" step="1"></label></div>
<h3>Центр об'єкта, XYZ</h3><div class="fields"><label>X<input id="posX" type="number" min="0" max="1000" step="1"></label><label>Y<input id="posY" type="number" min="0" max="1000" step="1"></label><label>Z<input id="posZ" type="number" min="0" max="1000" step="1"></label></div>
<div id="rotFields"><h3>Поворот, градуси</h3><div class="fields"><label>X<input id="rotX" type="number" min="0" max="359" step="1"></label><label>Y<input id="rotY" type="number" min="0" max="359" step="1"></label><label>Z<input id="rotZ" type="number" min="0" max="359" step="1"></label></div></div>
<p id="fitStatus" class="warn"></p></div></div></div></section></div>
<p><small>Без ключа · лише довірена LAN. Не відкривай порти 8080/8765/8766 в інтернет.</small></p></main></div></div>
<script>
"use strict";
const PLANES={front:[0,1],rear:[0,-1],top:[2,1],bottom:[2,-1],side:[1,-1],tray:[1,1]};
const LABELS={front:"Перед",rear:"Зад",top:"Верх",bottom:"Низ",side:"Скло / бік",tray:"Панель за платою",cpu:"Кулер CPU",free:"Вільне розміщення"};
const AXES={side:[0,2,-1],front:[1,2,-1],top:[0,1,1]};
const DIRECTIONS={iso:[1,-1,1],side:[0,-1,0],front:[1,0,0],top:[0,0,1]};
const SIZES=[80,92,120,140],CAP=4096,RAW=16384,CHUNK=96;
const SLOT_NAMES=Array.from({length:8},(_,i)=>i+1);
const KEYS=["caseGeometryV1","caseLayoutV1","caseFanSizesV1","caseGroupNamesV28","fanGroupsV1","fanHealthRefsV1","customCurves","installedChannelMaskV1","installedArgbMaskV1",...["FAN","ARGB"].flatMap(k=>SLOT_NAMES.map(c=>"channelNames/"+k+"/"+c))].sort();
function check(ok,message="Некоректні дані макета"){if(!ok)throw Error(message)}
function integer(x,a,b){return Number.isInteger(x)&&x>=a&&x<=b}
function vector(v,a,b){return Array.isArray(v)&&v.length===3&&v.every(x=>integer(x,a,b))}
function roundEven(v){const lo=Math.floor(v);return v-lo===0.5?(lo%2===0?lo:lo+1):Math.round(v)}
function clamp(v,lo,hi){return Math.max(lo,Math.min(hi,roundEven(v)))}
function dot(a,b){return a.reduce((s,v,i)=>s+v*b[i],0)}
function add(a,b,s=1){return a.map((v,i)=>v+b[i]*s)}
function axis(a,s=1){return [0,1,2].map(i=>i===a?s:0)}
function rotate(v,angles){let [x,y,z]=v;const [a,b,c]=angles.map(n=>n*Math.PI/180);
    [y,z]=[y*Math.cos(a)-z*Math.sin(a),y*Math.sin(a)+z*Math.cos(a)];
    [x,z]=[x*Math.cos(b)+z*Math.sin(b),-x*Math.sin(b)+z*Math.cos(b)];
    return [x*Math.cos(c)-y*Math.sin(c),x*Math.sin(c)+y*Math.cos(c),z]}
function basis(item,kind){
    if(kind==="bar")return [axis(0),axis(1),axis(2)].map(v=>rotate(v,item.rotation));
    if(!Object.hasOwn(PLANES,item.plane))return [axis(0),axis(2),axis(1,-1)].map(v=>rotate(v,item.rotation));
    const [a,s]=PLANES[item.plane],uv=a===0?[1,2]:a===1?[0,2]:[0,1];return [axis(uv[0]),axis(uv[1]),axis(a,s)]
}
function half(item,kind,size){return kind==="bar"?item.size.map(v=>v/2):[size/2,size/2,12.5]}
function fit(item,kind,size,dims){
    const b=basis(item,kind),q=half(item,kind,size);
    item.xyz=dims.map((d,i)=>{const e=Math.ceil(q.reduce((s,h,j)=>s+Math.abs(b[j][i])*h,0)-1e-9);return 2*e<=d?clamp(item.xyz[i],e,d-e):Math.floor(d/2)});
    if(kind==="fan"&&Object.hasOwn(PLANES,item.plane)){const[a,s]=PLANES[item.plane];item.xyz[a]=s<0?13:dims[a]-13}
}
function vertices(center,b,halfSize){return Array.from({length:8},(_,mask)=>center.map((v,i)=>v+b.reduce((sum,q,j)=>sum+q[i]*halfSize[j]*((mask&(1<<j))?1:-1),0)))}
function objectVertices(item,kind,size){return vertices(item.xyz,basis(item,kind),half(item,kind,size))}
function inside(verts,dims){return verts.every(p=>p.every((v,i)=>v>=-1e-6&&v<=dims[i]+1e-6))}
function project(view,p){const[x,y,z]=p;if(view==="iso")return [(x+y)*Math.sqrt(3)/2,(x-y)/2-z];const[u,v,s]=AXES[view];return[p[u],p[v]*s]}
function cpuCenter(dims){const[d,w,h]=dims;return d>=264&&h>=294?[100,w-6,Math.max(30,h-244-42)+175]:[Math.min(100,Math.floor(d/2)),w-6,Math.min(205,Math.floor(h/2))]}
function mount(item,newPlane,dims,size){
    const old=item.plane;item.plane=newPlane;
    if(newPlane==="cpu"&&old!=="cpu"){const[x,y,z]=cpuCenter(dims);item.xyz=[x,y-75,z];item.rotation=[0,0,90]}
    else if(newPlane==="free"&&Object.hasOwn(PLANES,old))item.rotation={front:[0,0,90],rear:[0,0,270],side:[0,0,0],tray:[0,0,180],top:[270,0,0],bottom:[90,0,0]}[old];
    fit(item,"fan",size,dims)
}
function resize(g,sizes,dims){const old=g.dimensions;g.dimensions=dims.slice();
    g.fans.forEach((f,i)=>{f.xyz=f.xyz.map((v,j)=>v*dims[j]/old[j]);fit(f,"fan",sizes[i],dims);
        if(g.strips[i]){const b=g.strips[i];b.xyz=b.xyz.map((v,j)=>v*dims[j]/old[j]);fit(b,"bar",sizes[i],dims)}})}
function validateLayout(obj){
    check(obj&&obj.version===1&&obj.settings&&Object.keys(obj.settings).sort().join("|")===KEYS.join("|"),"Невідома версія метаданих");
    const v=obj.settings;check(KEYS.every(k=>typeof v[k]==="string"&&v[k].length<=RAW));
    const g=JSON.parse(v.caseGeometryV1),sizes=JSON.parse(v.caseFanSizesV1);
    check(g&&g.version===2&&vector(g.dimensions,160,1000)&&Array.isArray(g.fans)&&g.fans.length===8&&Array.isArray(g.strips)&&g.strips.length===8);
    check(Array.isArray(sizes)&&sizes.length===8&&sizes.every(s=>SIZES.includes(s)));
    g.fans.forEach((f,i)=>{check(f&&Object.hasOwn(LABELS,f.plane)&&["in","out"].includes(f.airflow)&&vector(f.xyz,-10000,10000)&&vector(f.rotation,0,359));fit(f,"fan",sizes[i],g.dimensions)});
    g.strips.forEach((b,i)=>{if(b===null)return;check(b&&vector(b.xyz,-10000,10000)&&vector(b.rotation,0,359)&&Array.isArray(b.size)&&b.size.length===3&&integer(b.size[0],1,1000)&&b.size[1]===12&&b.size[2]===5);fit(b,"bar",sizes[i],g.dimensions)});
    // Reject an incompatible snapshot before writing any layout changes.
    // The remaining desktop fields are round-tripped without mutation.
    const arr=(x,n)=>Array.isArray(x)&&x.length===n;
    const text=(s,n)=>typeof s==="string"&&Array.from(s).length<=n&&!/[\u0000-\u001f]/.test(s);
    for(const k of ["installedChannelMaskV1","installedArgbMaskV1"])check(/^[0-9]{1,3}$/.test(v[k])&&integer(Number(v[k]),0,255));
    for(const k of ["FAN","ARGB"])for(const c of SLOT_NAMES)check(text(v["channelNames/"+k+"/"+c],32));
    const labels=JSON.parse(v.caseGroupNamesV28);check(arr(labels,8)&&labels.every(s=>text(s,48)));
    const xy=JSON.parse(v.caseLayoutV1);check(xy&&xy.version===2&&arr(xy.positions,8)&&arr(xy.groups,8));
    check(xy.positions.every(p=>arr(p,3)&&integer(p[0],40,515)&&integer(p[1],40,453)&&integer(p[2],0,359)));
    for(const group of xy.groups){
        check(group&&Object.keys(group).sort().join("|")==="boot|bright|channels|direction|fade|gap|layout|mode|primary|reverse|secondary|speed");
        check(Array.isArray(group.channels)&&group.channels.length<=8&&group.channels.every(c=>integer(c,1,8))&&new Set(group.channels).size===group.channels.length);
        for(const [k,min,max] of [["layout",0,24],["gap",0,64],["reverse",0,255],["mode",1,30],["speed",1,10],["bright",0,255],["direction",0,1],["fade",0,10000]])check(integer(group[k],min,max));
        check(!(group.reverse&~group.channels.reduce((s,c)=>s|(1<<(c-1)),0))&&typeof group.boot==="boolean");
        for(const k of ["primary","secondary"])check(vector(group[k],0,255));
    }
    const fg=JSON.parse(v.fanGroupsV1);check(fg&&fg.version===1&&Array.isArray(fg.groups)&&fg.groups.length<=8);
    const used=new Set(),named=new Set();
    for(const group of fg.groups){
        check(group&&text(group.name,48)&&group.name.trim()&&!named.has(group.name.trim().toLowerCase())&&Array.isArray(group.channels)&&group.channels.length>0);
        named.add(group.name.trim().toLowerCase());
        for(const ch of group.channels){check(integer(ch,1,8)&&!used.has(ch));used.add(ch)}
    }
    const refs=JSON.parse(v.fanHealthRefsV1);check(refs&&refs.version===1&&refs.fans&&typeof refs.fans==="object"&&!Array.isArray(refs.fans)&&Object.keys(refs.fans).length<=8);
    for(const [k,p] of Object.entries(refs.fans))check(/^[1-8]$/.test(k)&&arr(p,2)&&integer(p[0],35,100)&&integer(p[1],200,25000));
    const curves=JSON.parse(v.customCurves);check(Array.isArray(curves)&&(curves.length===0||curves.length===8));
    for(const curve of curves)check(arr(curve,5)&&curve.every((p,i)=>arr(p,2)&&integer(p[0],0,125)&&integer(p[1],0,100)&&(!i||(p[0]>curve[i-1][0]&&p[1]>=curve[i-1][1]))));
    return {g,sizes}
}
function defaultMeta(){
    const dims=[450,210,450],xy=[[400,40,0],[275,40,0],[514,165,0],[514,290,0],[514,415,0],[150,40,0],[41,185,0],[278,453,0]],sizes=Array(8).fill(120);
    const fans=xy.map(([x,y],i)=>{const distances=[["top",y-40],["bottom",453-y],["rear",x-40],["front",515-x]];
        distances.sort((a,b)=>a[1]-b[1]);const plane=distances[0][1]>40?"side":distances[0][0];
        const f={plane,xyz:[roundEven((x-40)*450/475),105,roundEven((453-y)*450/413)],airflow:["front","bottom","side"].includes(plane)?"in":"out",rotation:[0,0,0]};fit(f,"fan",sizes[i],dims);return f});
    const g={version:2,dimensions:dims,fans,strips:Array(8).fill(null)};
    const group=()=>({channels:[],layout:0,gap:0,reverse:0,mode:2,speed:3,bright:64,direction:0,fade:1200,primary:[20,160,255],secondary:[255,50,140],boot:false});
    const v={caseGeometryV1:JSON.stringify(g),caseFanSizesV1:JSON.stringify(sizes),caseLayoutV1:JSON.stringify({version:2,positions:xy,groups:Array.from({length:8},group)}),
        caseGroupNamesV28:JSON.stringify(SLOT_NAMES.map(c=>"Група "+String(c).padStart(2,"0"))),fanGroupsV1:JSON.stringify({version:1,groups:[]}),fanHealthRefsV1:JSON.stringify({version:1,fans:{}}),customCurves:"[]",installedChannelMaskV1:"255",installedArgbMaskV1:"255"};
    for(const k of ["FAN","ARGB"])for(const c of SLOT_NAMES)v["channelNames/"+k+"/"+c]="";
    return {version:1,settings:v}
}
function crc32(data){let crc=0xffffffff;for(const x of data){crc^=x;for(let i=0;i<8;i++)crc=(crc>>>1)^((crc&1)?0xedb88320:0)}return(crc^0xffffffff)>>>0}
function hex(data){return Array.from(data,b=>b.toString(16).padStart(2,"0")).join("")}
function unhex(token){check(typeof token==="string"&&token.length%2===0&&/^[a-f0-9]+$/i.test(token));return Uint8Array.from(token.match(/../g),s=>parseInt(s,16))}
async function transform(data,stream,limit){
    const reader=new Blob([data]).stream().pipeThrough(stream).getReader();let parts=[],size=0;
    try{for(;;){const{value,done}=await reader.read();if(done)break;size+=value.length;if(size>limit)throw Error("Перевищено ліміт метаданих");parts.push(value)}}catch(e){await reader.cancel().catch(()=>{});throw e}
    const out=new Uint8Array(size);let at=0;for(const p of parts){out.set(p,at);at+=p.length}return out
}
async function pack(obj){validateLayout(obj);const raw=new TextEncoder().encode(JSON.stringify(obj));check(raw.length<=RAW,"Макет завеликий");const data=await transform(raw,new CompressionStream("deflate"),CAP);check(data.length&&crc32(data));return data}
async function unpack(data){check(data.length>0&&data.length<=CAP);const raw=await transform(data,new DecompressionStream("deflate"),RAW);const obj=JSON.parse(new TextDecoder("utf-8",{fatal:true}).decode(raw));validateLayout(obj);return obj}

// DOM: the browser is a client of the same single ESP NVS snapshot.
const $=id=>document.getElementById(id);
const names=["Gradient","Wave","Breathe","Chase","Comet","Scanner","Rainbow drift","Plasma","Fire","Sparkle","Rain","Gradient flow","Ripple","Starfield","Color wipe","Lava","Aurora","Noise","Dual comet","Collision","Pulse train","Color bands","Theater chase","Twinkle fade","Fireflies","Meteor shower","Ocean","Neon trail","Color shift","Interference"];
let busy=false,last=null,meta=null,geometry=null,sizes=null,base=null,dirty=false,conflict=false,changedAt=0,lastWrite=-Infinity,selected=1,kind="fan",view="iso",nextMeta=0,editing=false;
let runtimeSignature="",historySignature="",live=false,currentRun=null,resetPending=false,actionPending=false;
let controls=[];
const faultLabels={1:"Зупинка вентилятора",2:"Перегрів",3:"Втрачено телеметрію температури",4:"Калібрування перервано",5:"Не підтверджено запуск помпи",6:"Втрачено TACH помпи або оберти надто низькі"};
const fanModes={auto:"Авто",manual:"Ручний PWM",rpm:"Цільові оберти",calibration:"Калібрування",pump:"Помпа"};
const pumpStates={starting:"Перевірка запуску",running:"Обертання підтверджено",fault:"Аварія помпи",paused:"Призупинено",config_fault:"Помилка конфігурації"};
const reasons={fault:"Зупинка вентилятора",overheat:"Перегрів",sensor:"Немає свіжих даних температури",dc_lock:"DC PWM заблоковано",pwm_fault:"Несправність PWM",spinup:"Розгін",pc_standby:"Режим очікування ПК",master_stop:"Загальна зупинка",stop_blocked:"Зупинку заблоковано захистом",calibration:"Калібрування",pump_fault:"Не підтверджено оберти помпи",pump_config:"Перевірте конфігурацію помпи через USB"};
const sources={usb:"USB / LAN Control",ds18b20:"DS18B20",ntc:"NTC",mqtt:"MQTT"};
function el(tag,text,parent){const e=document.createElement(tag);if(text!==null)e.textContent=text;if(parent)parent.append(e);return e}
function button(p,text,fn){const b=el("button",text,p);b.onclick=fn;return b}
function control(p,text,fn,allowed=()=>true){const b=button(p,text,fn);controls.push([b,allowed]);return b}
function field(p,label,min,max,value){const e=el("input",null,el("label",label,p));e.type="number";e.min=min;e.max=max;e.value=value;return e}
function effectSelect(p,label){const e=el("select",null,el("label",label,p));names.forEach((n,i)=>{const o=el("option",n,e);o.value=i+1});return e}
function card(p,name){const c=el("div",null,p);c.className="card";el("strong",name,c);return c}
function channelName(k,c){return meta?.settings["channelNames/"+k+"/"+c]||""}
function mask(k){return Number(meta?.settings[k==="fan"?"installedChannelMaskV1":"installedArgbMaskV1"]??255)}
function present(k,c){return Boolean(mask(k)&(1<<(c-1)))}
function title(k,c){const n=channelName(k,c);return k+" "+String(c).padStart(2,"0")+(n?" · "+n:"")}
function report(message){$("syncStatus").textContent=message;updateButtons()}
function updateButtons(){
    $("saveMeta").disabled=busy||!meta||base===null||!dirty||conflict;
    $("readMeta").disabled=busy;
    $("createMeta").hidden=meta!==null||base!==0;
    $("createMeta").disabled=busy;
    for(const [b,allowed]of controls)b.disabled=!live||resetPending||actionPending||!allowed(last);
    for(const n of SLOT_NAMES){const b=$("reset"+n);if(b)b.disabled=resetPending||actionPending||!live||last?.fans[n-1]?.resetAllowed!==true}
}
async function request(path,body){
    const ac=new AbortController(),timer=setTimeout(()=>ac.abort(),6000);
    try{const res=await fetch(path,{method:body===undefined?"GET":"POST",headers:body===undefined?{}:{"Content-Type":"text/plain","X-FanARGB-Local":"1"},body,mode:"same-origin",redirect:"error",cache:"no-store",signal:ac.signal});
        if(!res.ok){
            if(path==="/api/fault/reset"&&res.status===409){
                const {error}=await res.json();
                throw Error(({unavailable:"Канал недоступний",not_faulted:"Аварія вже не зафіксована",blocked:"Канал призупинено або триває калібрування",unconfirmed:"Контролер не підтвердив скидання"})[error]||"ESP32 відхилив скидання")
            }
            throw Error(res.status===409?(path==="/api/meta"?"Конфлікт або помилка NVS":"ESP32 відхилив команду"):"ESP32: HTTP "+res.status)
        }
        return path==="/api/meta"?await res.text():await res.json()
    }finally{clearTimeout(timer)}
}
async function run(fn){
    if(busy)return;
    busy=true;updateButtons();
    currentRun=Promise.resolve().then(fn).catch(e=>{$("status").textContent=e.message}).finally(()=>{busy=false;currentRun=null;updateButtons()});
    await currentRun
}
async function action(topic,value,matches,input){
    if(!live||actionPending||resetPending)return;
    const out=$("actionStatus");out.hidden=false;
    if(input&&(!integer(Number(value),Number(input.min),Number(input.max))||value==="")){out.textContent="Некоректне значення";return}
    actionPending=true;updateButtons();out.textContent="Очікуємо підтвердження ESP32…";
    try{
        if(currentRun)await currentRun;
        await run(async()=>{
            try{
                check(live,"Немає актуального зв’язку з ESP32");
                const ack=await request("/api/action",topic+"="+value);
                check(ack.ok===true,"Неочікувана відповідь ESP32");
                check(matches(await refreshState(),value),"Поточний стан ESP32 не збігається із запитом");
                out.textContent="Запит підтверджено станом ESP32. Захист може обмежувати вихід."
            }catch(e){out.textContent="Запит не підтверджено: "+e.message}
        })
    }finally{actionPending=false;updateButtons()}
}
function build(data){
    controls=[];
    for(const id of ["fans","lights","groups","faultChannels"])$(id).replaceChildren();
    const picker=$("graphChannel"),before=picker.value;picker.replaceChildren();
    data.fans.forEach((f,i)=>{
        const n=i+1,name=title("FAN",n),line=el("li",null,$("faultChannels"));line.className="diag-line";
        el("strong",name,line);el("span","",line).id="fault"+n;
        if(f.available){const b=button(line,"Скинути аварію",()=>resetFault(n));b.id="reset"+n;b.setAttribute("aria-label","Скинути аварію · "+name);b.disabled=true;b.hidden=true}
        if(!present("fan",n))return;
        const c=card($("fans"),name),r=el("span","",c);r.id="rpm"+n;r.className="reading";
        const info=el("p","",c);info.id="f"+n;info.className="readback";
        if(!f.available)return;
        el("option",name,picker).value=n;
        const base="fan/"+n+"/",p=field(c,"Ручний PWM, %",0,100,f.dutyRequest??""),q=field(c,"Цільові оберти, об/хв",0,20000,f.rpmRequest??"");
        p.id="dutyInput"+n;q.id="rpmInput"+n;
        el("small","",c).id="limits"+n;
        control(c,"Авто",()=>action(base+"mode/set","auto",d=>d.fans[i].mode==="auto"),d=>d.fans[i].canSetAuto);
        control(c,"Застосувати PWM",()=>action(base+"duty/set",p.value,(d,v)=>d.fans[i].dutyRequest===Number(v),p),d=>d.fans[i].canSetDuty);
        control(c,"Застосувати RPM",()=>action(base+"rpm/set",q.value,(d,v)=>d.fans[i].rpmRequest===Number(v),q),d=>d.fans[i].canSetRpm)
    });
    if([...picker.options].some(o=>o.value===before))picker.value=before;
    data.lights.forEach((l,i)=>{
        const n=i+1,base="light/"+n+"/";if(!present("argb",n))return;
        const c=card($("lights"),title("ARGB",n));el("p","",c).id="l"+n;if(!l.available)return;
        const s=effectSelect(c,"Ефект");s.value=l.pattern;
        control(c,"Застосувати ефект",()=>action(base+"effect/set",s.value,(d,v)=>d.lights[i].mode==="EFFECT"&&!d.lights[i].group&&d.lights[i].pattern===Number(v)));
        for(const [label,mode]of [["Веселка","RAINBOW"],["Вимкнути","OFF"],["Реактивний","REACTIVE"],["Аудіо","AUDIO"]])
            control(c,label,()=>action(base+"effect/set",mode,(d,v)=>d.lights[i].mode===v));
        const b=field(c,"Яскравість 0–255",0,255,l.brightness);
        control(c,"Застосувати яскравість",()=>action(base+"brightness/set",b.value,(d,v)=>d.lights[i].brightness===Number(v),b),
            d=>!d.lights[i].group&&!["EXTERNAL","REACTIVE","AUDIO"].includes(d.lights[i].mode));
        const color=el("input",null,c);color.type="color";
        if(l.solidColor)color.value="#"+hex(l.solidColor);
        color.setAttribute("aria-label","Колір · "+title("ARGB",n));
        control(c,"Застосувати колір",()=>action(base+"rgb/set",[1,3,5].map(i=>parseInt(color.value.slice(i,i+2),16)).join(","),
            (d,v)=>d.lights[i].mode==="SOLID"&&d.lights[i].solidColor?.join(",")===v))
    });
    let groupNames=[];try{groupNames=JSON.parse(meta?.settings.caseGroupNamesV28||"[]")}catch{}
    data.groups.forEach((g,i)=>{
        const n=i+1,base="group/"+n+"/",c=card($("groups"),groupNames[i]||"Група "+n);el("p","",c).id="g"+n;if(!g.configured)return;
        const s=effectSelect(c,"Ефект");s.value=g.pattern;
        control(c,"Застосувати ефект",()=>action(base+"effect/set",s.value,(d,v)=>d.groups[i].fullActive&&d.groups[i].pattern===Number(v)));
        control(c,"Увімкнути",()=>action(base+"set","ON",d=>d.groups[i].fullActive));
        control(c,"Вимкнути",()=>action(base+"set","OFF",d=>!d.groups[i].mask));
        const b=field(c,"Яскравість",0,255,g.brightness),v=field(c,"Швидкість 1–10",1,10,g.speed),active=d=>d.groups[i].fullActive;
        control(c,"Застосувати яскравість",()=>action(base+"brightness/set",b.value,(d,x)=>d.groups[i].brightness===Number(x),b),active);
        control(c,"Застосувати швидкість",()=>action(base+"speed/set",v.value,(d,x)=>d.groups[i].speed===Number(x),v),active)
    })
}
const graphWindow=120000, samples=[];
let chartGap=false;
const plots=[
    {label:"PWM, %",max:100,step:1,lines:[["pwm","pwmTrace","Застосовано"],["dutyRequest","dutyTrace","Запит"]]},
    {label:"Оберти, об/хв",max:0,step:500,lines:[["rpm","rpmTrace","Вимір TACH"],["rpmRequest","rpmRequestTrace","Запит"]]},
    {label:"Температура, °C",max:0,step:10,lines:[["temp","tempTrace","Основна"],["temp2","temp2Trace","Додаткова"]]}
];
function collectSample(data){
    const now=data.uptimeMs??data.uptime*1000,prev=samples.at(-1)?.time;
    if(!Number.isFinite(now)||now===prev)return;
    if(now<prev)samples.length=0;
    samples.push({time:now,fans:data.fans,gap:chartGap||now-prev>3500});chartGap=false;
    while(samples.length>180||samples[0].time<now-graphWindow)samples.shift()
}
function renderGraphs(){
    if($("graphsPage").hidden)return;
    const i=Number($("graphChannel").value)-1,windowEnd=samples.at(-1)?.time??0;
    const status=!live?"Немає зв’язку з ESP32 · показано останні отримані дані":i<0?"Немає доступних каналів FAN":
        "Зразки ESP32: "+samples.length+" · "+title("FAN",i+1);
    $("graphStatus").textContent=status;
    for(const plot of plots){
        if(!plot.svg){
            const box=el("section",null,$("graphs"));el("h2",plot.label,box);
            plot.svg=svg("svg",{class:"graph",viewBox:"0 0 360 150",role:"img","aria-label":plot.label},box);
            plot.svg.innerHTML='<line x1="39" x2="348" y1="15" y2="15"/><line x1="39" x2="348" y1="67" y2="67"/><line x1="39" x2="348" y1="119" y2="119"/><text x="39" y="140">−120 с</text><text x="348" y="140" text-anchor="end">0 с</text>';
            plot.scale=[19,71,123].map(y=>svg("text",{x:35,y,"text-anchor":"end"},plot.svg));
            const legend=el("p",null,box);legend.className="row legend";
            plot.lines.forEach((line,k)=>{
                const [_,id,label]=line,cls=k?"secondary-series":"primary-series";
                svg("path",{id,class:cls,d:""},plot.svg);
                line.push(svg("circle",{class:cls,r:3,hidden:""},plot.svg),el("span",label,legend));line[4].className=cls
            });
        }
        const readings=plot.lines.map(([key])=>samples.map(s=>{
            const f=s.fans[i],n=f?.available?f[key]:null;return Number.isFinite(n)?(key.startsWith("temp")?n/10:n):null
        }));
        const max=plot.max||Math.max(2*plot.step,Math.ceil(Math.max(0,...readings.flat())/(2*plot.step))*2*plot.step);
        plot.scale.forEach((t,k)=>t.textContent=max*(1-k/2));
        plot.lines.forEach(([_,id,label,dot,legend],k)=>{
            let joined=false,path="",point=null;
            readings[k].forEach((n,j)=>{
                if(n===null){joined=false;return}
                const s=samples[j],x=(348-(windowEnd-s.time)*309/graphWindow).toFixed(1),y=(119-104*n/max).toFixed(1);
                path+=(joined&&!s.gap?"L":"M")+x+" "+y;joined=true;point=[x,y]
            });
            $(id).setAttribute("d",path);dot.toggleAttribute("hidden",!point);
            if(point){dot.setAttribute("cx",point[0]);dot.setAttribute("cy",point[1])}
            const current=live?readings[k].at(-1):null;
            legend.textContent=label+": "+(current??"—")
        })
    }
}
function reading(value,unit){return Number.isFinite(value)?value+unit:"—"}
function temperature(value,source){return Number.isFinite(value)?value/10+" °C"+(sources[source]?" · "+sources[source]:""):"—"}
function refreshView(d){
    const signature=JSON.stringify([d.groups.map(x=>x.configured),d.fans.map(x=>x.available),d.lights.map(x=>x.available),mask("fan"),mask("argb"),["FAN","ARGB"].flatMap(k=>SLOT_NAMES.map(c=>channelName(k,c))),meta?.settings.caseGroupNamesV28]);
    if(signature!==runtimeSignature){runtimeSignature=signature;build(d)}
    const version="Прошивка: "+d.release+" · час роботи "+d.uptime+" с";
    $("version").textContent=version;$("installedVersion").textContent=version;
    let faults=0;
    d.fans.forEach((f,i)=>{
        const n=i+1,p=$("f"+n),r=$("rpm"+n),status=$("fault"+n),reset=$("reset"+n);
        const reason=reasons[f.reason],limits=$("limits"+n);
        if(r)r.textContent=f.available?(f.rpm??"—")+" об/хв":"—";
        if(p){
            p.classList.toggle("warn",f.fault||Boolean(reason));
            const requests=f.mode==="pump"?[pumpStates[f.pumpState],"Мін. оберти: "+reading(f.pumpMinRpm," об/хв"),"Робочий PWM: "+reading(f.pumpRunPwm,"%")]:
                ["Запит PWM: "+reading(f.dutyRequest,"%"),"Запит RPM: "+reading(f.rpmRequest," об/хв")];
            p.textContent=f.available?[fanModes[f.mode]||"—", "Застосовано PWM: "+reading(f.pwm,"%"), ...requests, "Темп.: "+temperature(f.temp,f.tempSource),
                ...(Number.isFinite(f.temp2)?["Темп. 2: "+temperature(f.temp2,f.temp2Source)]:[]), ...(reason?[reason]:[])].join(" · "):"Недоступно"
        }
        if(limits){
            $("dutyInput"+n).min=f.partialPwm?0:100;$("dutyInput"+n).disabled=!f.canSetDuty;
            $("rpmInput"+n).disabled=!f.canSetRpm;
            limits.textContent=f.mode==="pump"?"Налаштування помпи лише через USB":[!f.partialPwm&&f.canSetDuty?"PWM лише 100%":null,!f.canSetRpm?"RPM потребує калібрування, TACH і доступного PWM":null].filter(Boolean).join(" · ")
        }
        if(f.fault)faults++;
        if(status){status.className=f.fault||reason?"warn":"";status.textContent=!f.available?"Канал недоступний":[f.fault?(f.resetAllowed?"Аварія зафіксована":"Аварія · скидання заблоковано"):"Немає зафіксованої аварії",reason].filter(Boolean).join(" · ")}
        if(reset)reset.hidden=!f.fault;
    });
    $("diagSummary").textContent=!live?"Немає актуального зв’язку з ESP32. Скидання недоступне.":faults?"Каналів із зафіксованою аварією: "+faults:"Активних зафіксованих аварій немає";
    $("hardwareSummary").textContent="Частота PWM: "+(d.pwmFrequency?d.pwmFrequency+" Гц":"—")+" · DC PWM: "+(d.dcReady===true?"доступний":d.dcReady===false?"заблокований":"—")+" · Вихід ARGB: "+(d.lightingOutputEnabled===true?"дозволений":d.lightingOutputEnabled===false?"призупинений":"—");
    $("faultShortcut").hidden=!live||!faults;$("faultShortcut").textContent="Аварії FAN: "+faults;
    const history=d.faultHistory||[],key=JSON.stringify(history);
    if(key!==historySignature){
        historySignature=key;const list=$("faultHistory");list.replaceChildren();
        if(!history.length)el("li","Журнал порожній",list);
        for(const f of [...history].reverse()){
            const row=el("li",null,list);row.className="diag-line";el("strong","FAN "+String(f.channel).padStart(2,"0"),row);el("span",faultLabels[f.code]||"Код "+f.code,row);el("span",f.uptime+" с",row)
        }
    }
    d.lights.forEach((l,i)=>{const p=$("l"+(i+1));if(p)p.textContent=l.available?[l.mode,l.mode==="EFFECT"&&!l.group?names[l.pattern-1]:null,l.brightness+"/255",l.group?"група "+l.group:null,l.mode==="SOLID"&&l.solidColor?"#"+hex(l.solidColor):null,l.outputEnabled===false&&l.mode!=="OFF"?"вихід призупинений":null].filter(Boolean).join(" · "):"Недоступно"});
    d.groups.forEach((g,i)=>{const p=$("g"+(i+1));if(p)p.textContent=g.configured?(g.mask?names[g.pattern-1]+" · ARGB "+SLOT_NAMES.filter(n=>g.mask&(1<<(n-1))).join(", ")+(g.outputEnabled===false?" · вихід призупинений":""):"Зупинено")+" · "+g.brightness+"/255 · швидкість "+g.speed:"Не налаштовано"});
    last=d;$("status").textContent=live?"ESP32 на зв’язку":"Дані ESP32 застаріли";updateButtons();renderGraphs();if(meta&&!$("settingsPage").hidden&&!$("layoutPage").hidden)draw()
}
async function refreshState(){
    try{const data=await request("/api/state");collectSample(data);live=true;refreshView(data);return data}
    catch(e){live=false;chartGap=true;$("status").textContent="Дані ESP32 застаріли";$("diagSummary").textContent="Немає актуального зв’язку з ESP32. Скидання недоступне.";$("faultShortcut").hidden=true;updateButtons();renderGraphs();throw e}
}
async function resetFault(n){
    if(resetPending||actionPending||!live||last?.fans[n-1]?.resetAllowed!==true)return;
    resetPending=true;updateButtons();
    try{
        if(currentRun)await currentRun;
        await run(async()=>{
            const name=title("FAN",n),out=$("resetStatus");let sent=false;
            try{
                const before=(await refreshState()).fans[n-1];
                check(before?.available===true&&before.fault===true&&before.resetAllowed===true,"Канал більше не має доступної для скидання аварії");
                if(!confirm("Скинути аварію тільки для "+name+"? Контролер запустить цей вентилятор на 100%. Спочатку усунь причину зупинки.")){out.textContent="Скасовано · "+name;return}
                sent=true;
                const ack=await request("/api/fault/reset","channel="+n+"&confirm=1");
                check(ack.ok===true&&ack.channel===n&&ack.fault===false&&ack.pwm===100,"Неочікувана відповідь ESP32");
                const after=(await refreshState()).fans[n-1];
                check(after?.available===true&&after.fault===false,"Поточний стан не підтверджує скидання");
                out.textContent=name+" · аварію скинуто. Якщо причина лишилась, вона може повторитися."
            }catch(e){
                if(sent)try{await refreshState()}catch{}
                out.textContent=name+" · "+(sent?"Скидання не підтверджено: ":"")+e.message
            }
        })
    }finally{resetPending=false;updateButtons()}
}
async function command(cmd){return (await request("/api/meta",cmd)).trim()}
async function state(){const s=(await command("META?")).split(" ");check(s.length===4&&s[0]==="META"&&s[1]==="STATE","Некоректна відповідь ESP32");const size=Number(s[2]),crc=Number(s[3]);check(integer(size,0,CAP)&&integer(crc,0,0xffffffff)&&Boolean(size)===Boolean(crc));return {size,crc}}
async function download(st){
    const data=new Uint8Array(st.size);for(let at=0;at<st.size;){const s=(await command("META READ "+st.crc+" "+at)).split(" ");
        check(s.length===5&&s[0]==="META"&&s[1]==="DATA"&&Number(s[2])===st.crc&&Number(s[3])===at&&s[4].length===2*Math.min(CHUNK,st.size-at),"Зміна версії під час читання");
        const part=unhex(s[4]);data.set(part,at);at+=part.length}
    check(crc32(data)===st.crc,"CRC32 не збігається");return unpack(data)
}
function accept(obj,crc){
    const parsed=validateLayout(obj);
    meta=obj;geometry=parsed.g;sizes=parsed.sizes;base=crc;dirty=false;conflict=false;
    $("caseEditor").hidden=false;report("Синхронізовано з ESP32 · NVS");
    fillEditor();if(last)refreshView(last)
}
async function readMetadata(force=false){
    if(!globalThis.CompressionStream||!globalThis.DecompressionStream){report("Потрібен сучасний браузер із підтримкою deflate");return}
    const st=await state();
    if(!force&&st.crc===base)return;
    if(!force&&(dirty||editing)){conflict=true;report("Макет змінено на ПК. Локальну чернетку збережено на екрані. Зчитай ESP після завершення редагування.");return}
    if(!st.size){base=0;meta=null;geometry=null;sizes=null;dirty=false;conflict=false;$("caseEditor").hidden=true;report("NVS порожня. Збережи існуючий макет з EXE або створи новий.");return}
    const obj=await download(st);
    if(!force&&(dirty||editing)){conflict=true;report("Є зміни під час читання. Чернетку не перезаписано; зчитай ESP вручну.");return}
    accept(obj,st.crc)
}
function updateSnapshot(){
    meta.settings.caseGeometryV1=JSON.stringify(geometry);
    meta.settings.caseFanSizesV1=JSON.stringify(sizes)
}
function touch(){updateSnapshot();dirty=true;changedAt=performance.now();report(conflict?"Конфлікт версій · зчитай ESP":"Зміни очікують запису в ESP32");draw();if(last)refreshView(last)}
async function saveMetadata(){
    if(!meta||!dirty||base===null||conflict)return;
    updateSnapshot();let begun=false,checksum=0;
    // Keep editing disabled only for the duration of the upload.
    $("caseFields").inert=true;
    try{
        const data=await pack(meta);checksum=crc32(data);
        check(await command("META BEGIN "+base+" "+data.length+" "+checksum)==="META ACK "+checksum+" 0","Не підтверджено початок запису");begun=true;
        for(let at=0;at<data.length;){const part=data.subarray(at,at+CHUNK),next=at+part.length;
            check(await command("META CHUNK "+checksum+" "+at+" "+hex(part))==="META ACK "+checksum+" "+next,"Не підтверджено пакет");at=next}
        check(await command("META COMMIT "+checksum)==="OK META_SAVED "+checksum,"Не підтверджено запис");begun=false;
        const st=await state();check(st.crc===checksum&&st.size===data.length,"Readback не збігається");
        base=checksum;dirty=false;conflict=false;lastWrite=performance.now();report("Збережено в NVS ESP32 · EXE підхопить макет")
    }catch(e){
        if(begun)try{await command("META CANCEL "+checksum)}catch{}
        // An uncertain commit is never retried automatically.
        conflict=true;report("Запис не підтверджено: "+e.message+". Зчитай ESP; чернетку не перезаписано.")
    }finally{$("caseFields").inert=false}
}
const NS="http://www.w3.org/2000/svg";
function svg(tag,attrs,parent=$("case")){const e=document.createElementNS(NS,tag);for(const[k,v]of Object.entries(attrs))e.setAttribute(k,String(v));parent.append(e);return e}
const FACES=[[0,-1,[0,2,6,4]],[0,1,[1,5,7,3]],[1,-1,[0,4,5,1]],[1,1,[2,3,7,6]],[2,-1,[0,1,3,2]],[2,1,[4,6,7,5]]];
function draw(){
    if(!geometry)return;const root=$("case");root.replaceChildren();
    const d=geometry.dimensions,dir=DIRECTIONS[view],corner=vertices(d.map(v=>v/2),[axis(0),axis(1),axis(2)],d.map(v=>v/2));
    const pts=corner.map(p=>project(view,p)),min=[Math.min(...pts.map(p=>p[0])),Math.min(...pts.map(p=>p[1]))],max=[Math.max(...pts.map(p=>p[0])),Math.max(...pts.map(p=>p[1]))];
    const scale=Math.min(470/(max[0]-min[0]),400/(max[1]-min[1]));
    const map=p=>{const q=project(view,p);return[280+(q[0]-(min[0]+max[0])/2)*scale,241+(q[1]-(min[1]+max[1])/2)*scale]};
    const path=(p)=>p.map(v=>map(v).map(x=>x.toFixed(2)).join(",")).join(" ");
    function line(a,b,color,width=1,parent=root){const[x1,y1]=map(a),[x2,y2]=map(b);svg("line",{x1,y1,x2,y2,stroke:color,"stroke-width":width},parent)}
    function poly(p,fill,stroke="#253648",width=.8,parent=root){svg("polygon",{points:path(p),fill,stroke,"stroke-width":width,"stroke-linejoin":"round"},parent)}
    function label(p,text,color="#cadbea",parent=root){const[x,y]=map(p);const e=svg("text",{x,y:y+4,"font-size":11,"text-anchor":"middle",fill:color},parent);e.textContent=text}
    function solid(v,b,colors,stroke,parent=root){const faces=FACES.filter(([a,s])=>s*dot(b[a],dir)>1e-8);faces.sort((a,b)=>a[2].reduce((sum,j)=>sum+dot(v[j],dir),0)-b[2].reduce((sum,j)=>sum+dot(v[j],dir),0));for(const [a,s,ids]of faces)poly(ids.map(j=>v[j]),colors[a]||colors[0],stroke,.75,parent)}
    function box(low,high,colors){const lo=low.map((v,i)=>Math.max(0,Math.min(v,d[i]))),hi=high.map((v,i)=>Math.max(0,Math.min(v,d[i])));if(lo.some((v,i)=>v>=hi[i]))return;
        const b=[axis(0),axis(1),axis(2)];solid(vertices(lo.map((v,i)=>(v+hi[i])/2),b,lo.map((v,i)=>(hi[i]-v)/2)),b,colors,"#26394b")}
    const[D,W,H]=d;box([8,W-5,8],[D-8,W-2,H-8],["#233343","#243744","#31485d"]);box([8,8,2],[D-8,W-8,8],["#273a4c","#273a4c","#30485c"]);
    if(D>=264&&H>=294){const z=Math.max(30,H-244-42),y=W-8;
        box([15,y,z],[259,y+2,z+244],["#305a51","#285346","#396b59"]);
        box([18,y-27,z+134],[38,y,z+233],["#8597a7","#6e8397","#98a8b6"]);
        const c=cpuCenter(d);box([c[0]-25,y-5,c[2]-25],[c[0]+25,y,c[2]+25],["#7d91a5","#8094a6","#aab9c7"]);
        box([c[0]-18,y-8,c[2]-18],[c[0]+18,y-5,c[2]+18],["#b6c7d1","#becbd3","#d0d8e0"]);
        for(const x of [145,169])box([x,y-30,z+102],[x+6,y,z+227],["#536c84","#4b637b","#8ca1b4"]);
        box([21,Math.max(12,y-126),z+65],[Math.min(D-18,320),y-3,z+113],["#39495d","#42536a","#526983"]);
        if(D>=380&&W>=170&&H>=300)box([D-100,Math.floor((W-150)/2),H-158],[D-14,Math.floor((W-150)/2)+150,H-18],["#425166","#35465a","#586e85"])
    }
    for(let i=0;i<8;i++)for(let a=0;a<3;a++)if(!(i&(1<<a)))line(corner[i],corner[i^(1<<a)],"#71879e",1);
    const objects=[];
    geometry.fans.forEach((f,i)=>{if(present("fan",i+1)||(present("argb",i+1)&&!geometry.strips[i]))objects.push({item:f,kind:"fan",c:i+1,size:sizes[i]});
        if(present("argb",i+1)&&geometry.strips[i])objects.push({item:geometry.strips[i],kind:"bar",c:i+1,size:sizes[i]})});
    objects.sort((a,b)=>dot(a.item.xyz,dir)-dot(b.item.xyz,dir));
    for(const o of objects){const {item,kind:k,c,size}=o,b=basis(item,k),v=objectVertices(item,k,size),sel=c===selected&&k===kind,parent=svg("g",{class:"part",role:"button",tabindex:0,"aria-label":title(k==="fan"?"FAN":"ARGB",c)});
        const choose=()=>{selected=c;kind=k;fillEditor()};parent.onclick=choose;parent.onkeydown=e=>{if(e.key==="Enter"||e.key===" "){e.preventDefault();choose()}};
        solid(v,b,k==="fan"?["#45576b","#354a5b","#5b6f85"]:["#7197a5","#5d8496","#9ec0cd"],sel?"#fff1a0":"#405e78",parent);
        const normal=b[2],sign=dot(normal,dir)>=0?1:-1,center=add(item.xyz,normal,half(item,k,size)[2]*sign),u=b[0],vv=b[1];
        if(k==="fan"&&Math.abs(dot(normal,dir))>1e-7){
            const ring=(r)=>Array.from({length:48},(_,i)=>add(add(center,u,r*Math.cos(i*Math.PI/24)),vv,r*Math.sin(i*Math.PI/24)));
            const rgb=present("argb",c)&&!geometry.strips[c-1],light=last?.lights[c-1];
            const col=rgb&&light?.mode!=="OFF"?"#55bed1":"#71859b";
            poly(ring(size*.456),"#142331",col,2,parent);
            for(let i=0;i<9;i++){const t=i*2*Math.PI/9;const points=[[.11,0],[.36,.16],[.39,.42],[.26,.57],[.12,.35]].map(([r,a])=>add(add(center,u,size*r*Math.cos(t+a)),vv,size*r*Math.sin(t+a)));poly(points,"#60748a","#293c4e",.4,parent)}
            poly(ring(size*.115),"#93a6b8","#233644",1,parent);
        }else if(k==="bar"&&Math.abs(dot(normal,dir))>1e-7){
            for(let j=0;j<Math.min(40,Math.max(2,Math.round(item.size[0]/8)));j++){const n=Math.min(40,Math.max(2,Math.round(item.size[0]/8))),p=add(center,u,((j+.5)/n-.5)*item.size[0]);const[x,y]=map(p);svg("circle",{cx:x,cy:y,r:2.1,fill:j===0?"#67e4a0":"#71d7f0"},parent)}
        }
        label(item.xyz,(k==="fan"?"F":"A")+String(c).padStart(2,"0"),sel?"#fff1a0":"#d5e6f3",parent);
    }
    const titleText=svg("text",{x:280,y:477,"font-size":12,"text-anchor":"middle",fill:"#a6b9cb"});titleText.textContent=d.join(" × ")+" мм";
    const item=kind==="bar"?geometry.strips[selected-1]:geometry.fans[selected-1];
    $("fitStatus").textContent=item&&!inside(objectVertices(item,kind,sizes[selected-1]),d)?"Об’єкт виходить за габарити; розмір не зменшено.":""
}
function fillEditor(){
    if(!meta)return;const i=selected-1,f=geometry.fans[i],bar=geometry.strips[i];
    if(kind==="bar"&&!bar)kind="fan";
    $("channel").value=selected;$("object").value=kind;$("object").options[1].disabled=!bar;$("argbKind").value=bar?"bar":"ring";
    $("fanInstalled").checked=present("fan",selected);$("argbInstalled").checked=present("argb",selected);
    $("fanName").value=channelName("FAN",selected);$("argbName").value=channelName("ARGB",selected);
    $("mount").value=f.plane;$("size").value=sizes[i];$("air").value=f.airflow;
    $("fanFields").hidden=kind!=="fan";$("barFields").hidden=kind!=="bar";$("barLength").value=bar?bar.size[0]:200;
    const item=kind==="bar"?bar:f;
    const fixed=kind==="fan"&&Object.hasOwn(PLANES,f.plane);$("rotFields").hidden=fixed;
    for(const [j,a]of ["X","Y","Z"].entries()){
        $("dim"+a).value=geometry.dimensions[j];$("pos"+a).value=item.xyz[j];$("pos"+a).max=geometry.dimensions[j];$("pos"+a).disabled=Boolean(fixed&&PLANES[f.plane][0]===j);
        $("rot"+a).value=item.rotation[j]
    }draw();updateButtons()
}
function num(id,min,max){const value=$(id).value,n=Number(value);check(value!==""&&integer(n,min,max),"Некоректне числове значення");return n}
function edit(fn){if(!meta||$("caseFields").inert)return;try{fn();touch();fillEditor()}catch(e){report(e.message);fillEditor()}}
for(const c of SLOT_NAMES){const opt=el("option","Канал "+String(c).padStart(2,"0"),$("channel"));opt.value=c}
for(const p of Object.keys(LABELS)){const opt=el("option",LABELS[p],$("mount"));opt.value=p}
$("view").onchange=()=>{view=$("view").value;draw()};
$("channel").onchange=()=>{selected=Number($("channel").value);fillEditor()};
$("object").onchange=()=>{kind=$("object").value;fillEditor()};
for(const a of ["X","Y","Z"]){
    $("dim"+a).onchange=()=>edit(()=>resize(geometry,sizes,["X","Y","Z"].map(q=>num("dim"+q,160,1000))));
    $("pos"+a).onchange=()=>edit(()=>{const item=kind==="bar"?geometry.strips[selected-1]:geometry.fans[selected-1];item.xyz=["X","Y","Z"].map((q,i)=>num("pos"+q,0,geometry.dimensions[i]));fit(item,kind,sizes[selected-1],geometry.dimensions)});
    $("rot"+a).onchange=()=>edit(()=>{const item=kind==="bar"?geometry.strips[selected-1]:geometry.fans[selected-1];item.rotation=["X","Y","Z"].map(q=>num("rot"+q,0,359));fit(item,kind,sizes[selected-1],geometry.dimensions)})
}
$("preset").onclick=()=>edit(()=>resize(geometry,sizes,[391,205,325]));
$("mount").onchange=()=>edit(()=>mount(geometry.fans[selected-1],$("mount").value,geometry.dimensions,sizes[selected-1]));
$("size").onchange=()=>edit(()=>{const i=selected-1,n=Number($("size").value);check(SIZES.includes(n));sizes[i]=n;fit(geometry.fans[i],"fan",n,geometry.dimensions)});
$("air").onchange=()=>edit(()=>{geometry.fans[selected-1].airflow=$("air").value});
$("argbKind").onchange=()=>edit(()=>{const i=selected-1;if($("argbKind").value==="bar"){if(!geometry.strips[i])geometry.strips[i]={xyz:[Math.floor(geometry.dimensions[0]/2),15,15],size:[200,12,5],rotation:[0,0,0]};fit(geometry.strips[i],"bar",sizes[i],geometry.dimensions);kind="bar"}else{geometry.strips[i]=null;kind="fan"}});
$("barLength").onchange=()=>edit(()=>{const item=geometry.strips[selected-1];item.size=[num("barLength",1,1000),12,5];fit(item,"bar",sizes[selected-1],geometry.dimensions)});
for(const [id,k,key]of [["fanInstalled","fan","installedChannelMaskV1"],["argbInstalled","argb","installedArgbMaskV1"]])$(id).onchange=()=>edit(()=>{const bit=1<<(selected-1);meta.settings[key]=String($(id).checked?mask(k)|bit:mask(k)&~bit)});
for(const [id,k]of [["fanName","FAN"],["argbName","ARGB"]])$(id).onchange=()=>edit(()=>{const name=$(id).value.trim();check(!/[\u0000-\u001f]/.test(name)&&Array.from(name).length<=32,"Некоректна назва");meta.settings["channelNames/"+k+"/"+selected]=name});
$("caseFields").addEventListener("focusin",()=>editing=true);$("caseFields").addEventListener("focusout",()=>setTimeout(()=>{editing=$("caseFields").contains(document.activeElement)},0));
const sections=[["coolTab","coolPage"],["lightTab","lightPage"],["graphsTab","graphsPage"],["settingsTab","settingsPage"]];
const settings=[["diagTab","diagPage"],["firmTab","firmPage"],["caseTab","layoutPage"]];
function navigate(items,active){for(const [tab,page]of items){$(tab).setAttribute("aria-pressed",String(tab===active));$(page).hidden=tab!==active}}
for(const [tab]of sections)$(tab).onclick=()=>{navigate(sections,tab);if(tab==="settingsTab"&&!$("layoutPage").hidden)draw();if(tab==="graphsTab")renderGraphs()};
$("graphChannel").onchange=renderGraphs;
for(const [tab]of settings)$(tab).onclick=()=>{navigate(settings,tab);if(tab==="caseTab")draw()};
$("faultShortcut").onclick=()=>{navigate(sections,"settingsTab");navigate(settings,"diagTab");$("diagTab").focus()};
$("createMeta").onclick=()=>run(async()=>{if(base!==0||meta)return;const st=await state();if(st.crc!==0){await readMetadata(true);return}accept(defaultMeta(),0);touch();await saveMetadata()});
$("readMeta").onclick=()=>{if(dirty&&!confirm("Відкинути незбережену локальну чернетку і зчитати ESP32?"))return;run(async()=>{try{$("caseFields").inert=true;await readMetadata(true)}catch(e){report("Не вдалося зчитати: "+e.message)}finally{$("caseFields").inert=false}})};
$("saveMeta").onclick=()=>run(saveMetadata);
async function pump(){
    if(!busy)await run(async()=>{
        try{await refreshState()}catch{} // refreshState owns stale-data indicators
        const now=performance.now();
        try{
            if(now>=nextMeta){nextMeta=now+3000;if(!conflict&&(!editing||!meta))await readMetadata(false)}
            if(dirty&&!conflict&&!editing&&now-changedAt>=2000&&now-lastWrite>=15000)await saveMetadata()
        }catch(e){report("Обмін із макетом: "+e.message)}
    });
    setTimeout(pump,1000)
}
pump();
</script></body></html>)WEBPAGE";
