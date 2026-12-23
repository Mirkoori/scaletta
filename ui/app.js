import {getNativeFunction} from './index.js';
const nat=n=>getNativeFunction(n);
const api=Object.fromEntries(['midiOutputs','setSong','play','stop','monitor','audioSettings','loadPlugin','openPlugin','removePlugin','autosave','loadAutosave','saveSong','openSong'].map(n=>[n,nat(n)]));
const $=s=>document.querySelector(s);
const NOTES=['Do','Do#','Re','Mib','Mi','Fa','Fa#','Sol','Lab','La','Sib','Si'];
const TR=['Basso','Accordi','Lead','Extra'];
const COL=['#46d67a','#b58cff','#4fb4ff','#ffd23f'];
const secColor=n=>/intro|apert/i.test(n)?'#4fb4ff':/break|sosp/i.test(n)?'#b58cff':/salit|cresc/i.test(n)?'#ffd23f':/drop|pieno/i.test(n)?'#ff5d73':/outro|coda/i.test(n)?'#8c93a1':'#46d6c0';
// accordi: [semitoni dalla tonica, tipo]
const Q={m:[0,3,7],M:[0,4,7],m7:[0,3,7,10],M7:[0,4,7,11],m9:[0,3,7,10,14]};
const PROG={
 house:{'i7 – iv7':[[0,'m7'],[0,'m7'],[5,'m7'],[5,'m7']],'i – VII – VI – VII':[[0,'m'],[10,'M'],[8,'M'],[10,'M']],'VI – VII – i':[[8,'M7'],[10,'M'],[0,'m7'],[0,'m7']]},
 techno:{'Tonica fissa con bII':[[0,'m'],[0,'m'],[0,'m'],[1,'M']],'Tonica fissa':[[0,'m'],[0,'m'],[0,'m'],[0,'m']],'i – VI':[[0,'m'],[0,'m'],[8,'M'],[8,'M']]},
 ambient:{'VI – III – i – VII':[[8,'M7'],[3,'M7'],[0,'m9'],[10,'M']],'i – III':[[0,'m9'],[0,'m9'],[3,'M7'],[3,'M7']],'iv – i':[[5,'m9'],[5,'m9'],[0,'m9'],[0,'m9']]}};
const TPL={house:[['Intro',16],['Groove',16],['Break',8],['Salita',8],['Drop',32],['Outro',16]],
 techno:[['Intro',32],['Groove',32],['Break',16],['Salita',8],['Drop',32],['Outro',32]],
 ambient:[['Apertura',16],['Tema',16],['Sospensione',8],['Crescita',8],['Pieno',16],['Coda',16]]};
const BPM={house:124,techno:132,ambient:80};
const p=a=>Array.from({length:16},(_,i)=>a.includes(i)?1:0);
const BASE={house:[p([2,6,10,14]),p([0,3,10]),p([7,14]),p([])],
 techno:[p([2,3,6,7,10,11,14,15]),p([0]),p([3,11]),p([])],
 ambient:[p([0]),p([0]),p([6,10]),p([])]};
let S,cur=0,hist=[];
const blank=(n,b)=>({n,b,d:null,ch:null,trig:null});
function fresh(g,old){const s={g,bpm:BPM[g],key:9,offset:0,trigch:1,clocks:old?old.clocks:[],routes:old?old.routes:TR.map((_,i)=>({dest:'',channel:i+1})),secs:TPL[g].map(x=>blank(...x))};
 s.secs[1].d={on:[1,1,1,0],p:BASE[g].map(r=>[...r])};s.secs[1].ch=Object.keys(PROG[g])[0];return s}
S=fresh('house');cur=1;
let outs=[],names=['','','','',''],mode=null,seq=[],timer;
const clone=o=>JSON.parse(JSON.stringify(o));
const prevIdx=()=>{for(let i=cur-1;i>=0;i--)if(S.secs[i].d)return i;return -1};
function source(){let i=prevIdx();if(i<0)i=S.secs.findIndex((s,j)=>j!==cur&&s.d);return i}
function recipe(name,d){const n=name.toLowerCase(),r=clone(d);let t;const on=a=>r.on=a.slice();
 if(/intro|apert/.test(n)){on([0,1,0,0]);t='Intro: solo accordi. In Maschine lascia cassa leggera o hat.'}
 else if(/break|sosp/.test(n)){on([0,1,1,0]);r.p[1]=p([0,8]);t='Break: via il basso. In Maschine togli la cassa.'}
 else if(/salit|cresc/.test(n)){on([0,1,1,0]);r.p[2]=p([0,2,4,6,8,10,12,14]);t='Salita: lead più fitto, il basso aspetta il drop.'}
 else if(/drop|pieno/.test(n)){on([1,1,1,0]);r.p[2]=p([3,7,11,14]);t='Drop: rientra tutto, con un lead nuovo.'}
 else if(/outro|coda/.test(n)){on([1,0,0,0]);t='Outro: resta il basso.'}
 else{on([1,1,1,0]);t='Variazione della parte precedente.'}
 return [r,t]}
let hint='';
function cont(){const s=S.secs[cur];
 let target=cur;
 if(s.d){target=S.secs.findIndex((x,i)=>i>cur&&!x.d);if(target<0)target=S.secs.findIndex(x=>!x.d);
  if(target<0){hint='Tutte le parti sono già riempite.';return draw()}cur=target}
 const i=source();if(i<0){hint='Serve almeno una parte con qualcosa dentro.';return draw()}
 const [d,t]=recipe(S.secs[cur].n,S.secs[i].d);S.secs[cur].d=d;S.secs[cur].ch=S.secs[i].ch;hint=t+' Modifica quello che vuoi.';draw()}
function chordName([o,q]){return NOTES[(S.key+o)%12]+({m:'m',M:'',m7:'m7',M7:'maj7',m9:'m9'})[q]}
const chordsOf=s=>(s.vary?s.vary:PROG[S.g][s.ch]||Object.values(PROG[S.g])[0]);

// eventi MIDI di una battuta: [passo, traccia, nota, durata in passi]
function events(e){const s=S.secs[e.i];if(!s.d)return[];const chs=chordsOf(s),ch=chs[e.b%chs.length],root=48+((S.key+ch[0])%12),n=Q[ch[1]],out=[];
 s.d.p.forEach((r,t)=>{if(!s.d.on[t])return;r.forEach((v,k)=>{if(!v)return;
  if(t===0)out.push([k,0,root-12,2]);
  else if(t===1)n.forEach(x=>out.push([k,1,root+12+x,S.g==='ambient'?14:3]));
  else out.push([k,t,root+24+n[(k>>1)%n.length],2])})});return out}
function plan(m){const bars=(i,from,to)=>{const a=[];for(let b=from;b<to;b++)a.push({i,b});return a};
 const full=S.secs.map((s,i)=>s.d?i:-1).filter(i=>i>=0);
 if(m==='song')return full.flatMap(i=>bars(i,0,S.secs[i].b));
 if(!S.secs[cur].d)return[];
 if(m==='solo')return bars(cur,0,S.secs[cur].b);
 const i=prevIdx();if(i<0)return bars(cur,0,4);return bars(i,S.secs[i].b-4,S.secs[i].b).concat(bars(cur,0,4))}

function push(){if(mode)seq=plan(mode);
 return api.setSong({bpm:S.bpm,offsetMs:S.offset,trigChannel:S.trigch,routes:S.routes,clockOuts:S.clocks,
  loop:(mode?seq:[]).map(e=>({sec:e.i,bar:e.b,trigger:S.secs[e.i].trig??-1,events:events(e)}))})}
function changed(){push();clearTimeout(timer);timer=setTimeout(()=>api.autosave(JSON.stringify(S)),5000)}
function el(tag,props={},...kids){const e=Object.assign(document.createElement(tag),props);e.append(...kids);return e}
function grid(box,sec,ro){box.innerHTML='';if(!sec||!sec.d){box.append(el('p',{className:'note',textContent:ro?'Nessuna parte precedente con contenuto.':'Parte vuota: premi «Continua da qui».'}));return}
 TR.forEach((n,t)=>{const row=el('div',{className:'tr'+(sec.d.on[t]?'':' off')}),nm=el('div',{className:'nm'});row.style.setProperty('--c',COL[t]);
  if(ro)nm.textContent=n;else{const r=S.routes[t];
   const b=el('button',{textContent:n,className:sec.d.on[t]?'on':'',onclick:()=>{sec.d.on[t]^=1;draw()}});
   const d=el('select',{id:'dest'+t,title:'Dove vanno le note'},new Option('nessuna uscita',''),new Option('VST: '+(names[t+1]||'carica…'),'vst'),...outs.map(o=>new Option(o.name,o.id)));
   if(r.dest&&![...d.options].some(o=>o.value===r.dest))d.add(new Option('uscita scollegata',r.dest));d.value=r.dest;
   d.onchange=async()=>{r.dest=d.value;if(d.value==='vst'&&!names[t+1])await load(t+1);draw()};
   const c=el('select',{id:'ch'+t,className:'ch',title:'Canale MIDI'});for(let k=1;k<=16;k++)c.add(new Option(k,k));c.value=r.channel;c.onchange=()=>{r.channel=+c.value;changed()};
   nm.append(b,d,c);if(r.dest==='vst')nm.append(el('button',{className:'vst',textContent:'Apri',onclick:()=>names[t+1]?api.openPlugin(t+1):load(t+1)}))}
  const st=el('div',{className:'steps'});sec.d.p[t].forEach((v,i)=>{const b=el('button',{className:'st'+(v?' x':''),title:'Passo '+(i+1)});b.dataset.i=i;
   if(!ro)b.onclick=()=>{sec.d.p[t][i]^=1;b.classList.toggle('x');changed()};st.append(b)});
  row.append(nm,st);box.append(row)})}
async function load(slot){const r=await api.loadPlugin(slot);if(!r)return;if(r.error){$('#hint').textContent=r.error;return}names[slot]=r.name;draw()}
function draw(){
 cur=Math.min(cur,S.secs.length-1);const s=S.secs[cur],pi=prevIdx();
 $('#genre').value=S.g;$('#bpm').value=S.bpm;$('#key').value=S.key;$('#offset').value=S.offset;$('#trig').value=s.trig??'';$('#trigch').value=S.trigch;
 $('#mname').textContent=names[0]||'nessun plugin caricato';
 const L=$('#line');L.innerHTML='';S.secs.forEach((x,i)=>{const b=el('button',{className:'sec'+(i===cur?' cur':'')+(x.d?'':' empty'),onclick:()=>{cur=i;hint='';draw()}},el('span',{textContent:x.n}),el('canvas',{width:160,height:42}),el('small',{textContent:x.b+' batt.'}));
  b.style.flex=Math.max(x.b,8)+' 1 0';b.style.setProperty('--c',secColor(x.n));
  if(x.d){const g=b.querySelector('canvas').getContext('2d');x.d.p.forEach((r,t)=>{if(!x.d.on[t])return;g.fillStyle=COL[t];r.forEach((v,k)=>{if(v)g.fillRect(k*10+1,t*10+2,8,7)})})}L.append(b)});
 $('#sname').value=s.n;$('#sbars').value=s.b;
 $('#ptitle').textContent=pi<0?'Parte precedente':'Parte precedente: '+S.secs[pi].n;
 $('#ctitle').textContent=s.n+', '+s.b+' battute';$('#hint').textContent=hint;
 grid($('#prev'),S.secs[pi],true);grid($('#cur'),s,false);
 const c=$('#chords');c.innerHTML='';if(s.d)chordsOf(s).forEach(ch=>c.append(el('b',{textContent:chordName(ch)})));
 const pr=$('#prog');pr.innerHTML='';Object.keys(PROG[S.g]).forEach(k=>pr.add(new Option(k,k)));if(s.ch)pr.value=s.ch;
 const k=$('#clocks');k.innerHTML='';outs.forEach(o=>{const x=el('input',{type:'checkbox',checked:S.clocks.includes(o.id),onchange:()=>{S.clocks=x.checked?[...S.clocks,o.id]:S.clocks.filter(i=>i!==o.id);changed()}});k.append(el('label',{},x,o.name))});
 changed()}
window.__JUCE__.backend.addEventListener('pos',({bar,step})=>{if(!mode)return;const e=seq[bar];if(!e||!S.secs[e.i])return;
 document.querySelectorAll('.st.ph,#chords .ph').forEach(x=>x.classList.remove('ph'));
 const box=e.i===cur?'#cur':e.i===prevIdx()?'#prev':null;if(box)document.querySelectorAll(box+' .st[data-i="'+step+'"]').forEach(x=>x.classList.add('ph'));
 if(e.i===cur){const c=document.querySelectorAll('#chords b');if(c.length)c[e.b%c.length].classList.add('ph')}
 const abs=S.secs.slice(0,e.i).reduce((a,s)=>a+s.b,0)+e.b;$('#pos').textContent=String(abs+1).padStart(3,'0')+' . '+(Math.floor(step/4)+1)+' . '+(step%4+1);
 $('#now').textContent='Suona: '+S.secs[e.i].n+', battuta '+(e.b+1);
 const b=$('#line').children[e.i],h=$('#head');if(b){h.style.display='block';h.style.left=(b.offsetLeft+b.offsetWidth*(e.b+step/16)/S.secs[e.i].b)+'px'}});
async function stop(){mode=null;await api.stop();$('#now').textContent='';$('#head').style.display='none';document.querySelectorAll('.ph,.playing').forEach(x=>x.classList.remove('ph','playing'))}
async function start(m){await stop();if(!plan(m).length){$('#now').textContent='Questa parte è vuota.';return}mode=m;await push();await api.play();$('#'+m).classList.add('playing')}
$('#trans').onclick=()=>start('trans');$('#solo').onclick=()=>start('solo');$('#song').onclick=()=>start('song');$('#stop').onclick=stop;$('#cont').onclick=cont;
NOTES.forEach((n,i)=>$('#key').add(new Option(n+' minore',i)));
$('#key').onchange=e=>{S.key=+e.target.value;draw()};
$('#bpm').onchange=e=>{S.bpm=Math.min(200,Math.max(60,+e.target.value||124));draw()};
$('#offset').onchange=e=>{S.offset=+e.target.value||0;changed()};
$('#trig').onchange=e=>{S.secs[cur].trig=e.target.value===''?null:Math.min(127,Math.max(0,+e.target.value));changed()};
$('#trigch').onchange=e=>{S.trigch=Math.min(16,Math.max(1,+e.target.value||1));changed()};
$('#mload').onclick=()=>load(0);$('#mopen').onclick=()=>names[0]?api.openPlugin(0):load(0);
$('#audio').onclick=()=>api.audioSettings();$('#mon').onchange=e=>api.monitor(e.target.checked);
function apply(r){if(!r||!r.ui)return false;S=JSON.parse(r.ui);names=r.plugins;cur=Math.min(1,S.secs.length-1);return true}
$('#save').onclick=async()=>{await stop();await api.saveSong(JSON.stringify(S))};
$('#open').onclick=async()=>{await stop();if(apply(await api.openSong()))draw()};
let armed=null;
function twice(btn,fn){if(armed!==btn){armed=btn;const t=btn.textContent;btn.textContent='Sicuro? Premi ancora';setTimeout(()=>{btn.textContent=t;if(armed===btn)armed=null},3000);return}armed=null;fn()}
$('#new').onclick=e=>twice(e.target,async()=>{await stop();S=fresh($('#genre').value,S);cur=1;hint='';draw()});
$('#genre').onchange=()=>{$('#hint').textContent='Premi «Nuovo brano» per creare la scaletta di questo genere.'};
$('#sname').onchange=e=>{S.secs[cur].n=e.target.value.trim()||'Parte';draw()};
$('#sbars').onchange=e=>{S.secs[cur].b=+e.target.value;draw()};
document.querySelectorAll('[data-a]').forEach(b=>b.onclick=()=>{const a=b.dataset.a,x=S.secs,i=cur;
 const run=async()=>{await stop();if(a==='add'){x.splice(i+1,0,blank('Nuova',8));cur=i+1}else if(a==='del'){x.splice(i,1);cur=Math.max(0,i-1)}
  else{const j=i+(a==='left'?-1:1);if(j<0||j>=x.length)return;[x[i],x[j]]=[x[j],x[i]];cur=j}draw()};
 if(a==='del'){if(x.length>1)twice(b,run)}else run()});
document.querySelectorAll('[data-c]').forEach(b=>b.onclick=()=>{const s=S.secs[cur],i=prevIdx();if(!s.d)return;
 if(b.dataset.c==='keep'){if(i<0)return;s.ch=S.secs[i].ch;s.vary=S.secs[i].vary&&clone(S.secs[i].vary)}
 else{const c=clone(chordsOf(s));const alt=[[10,'M'],[8,'M7'],[5,'m7'],[3,'M7']];c[3]=alt[(alt.findIndex(a=>a[0]===c[3][0])+1)%4];s.vary=c}draw()});
$('#prog').onchange=e=>{const s=S.secs[cur];if(!s.d)return;s.ch=e.target.value;delete s.vary;draw()};
outs=await api.midiOutputs();apply(await api.loadAutosave());draw();
setInterval(async()=>{const n=await api.midiOutputs();if(JSON.stringify(n)!==JSON.stringify(outs)){outs=n;draw()}},3000);
