import {getNativeFunction} from './index.js';
const nat=n=>getNativeFunction(n);
const api=Object.fromEntries(['midiOutputs','setSong','play','stop','monitor','audioSettings','loadPlugin','openPlugin','removePlugin','autosave','loadAutosave','saveSong','openSong','midiInputs','audioInputs','record','trashFiles','test','status'].map(n=>[n,nat(n)]));
const $=s=>document.querySelector(s);
const NOTES=['Do','Do#','Re','Mib','Mi','Fa','Fa#','Sol','Lab','La','Sib','Si'];
let TR=['Basso','Accordi','Lead','Synth 4','Synth 5','Synth 6','Synth 7','Synth 8'];
const ROLE=['bass','chords','lead','lead','lead','lead','lead','lead'];
const COL=['#46d67a','#b58cff','#4fb4ff','#ffd23f','#ff5d73','#46d6c0','#ffab2e','#ff8ad8'];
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
const BASE={house:[p([2,6,10,14]),p([0,3,10]),p([7,14])],
 techno:[p([2,3,6,7,10,11,14,15]),p([0]),p([3,11])],
 ambient:[p([0]),p([0]),p([6,10])]};
let S,cur=0,hist=[];
const blank=(n,b)=>({n,b,d:null,ch:null,trig:null});
const track=i=>({dest:'',channel:1,audioIn:'',midiIn:''});
const eight=f=>Array.from({length:8},(_,i)=>f(i));
function fresh(g,old){const s={v:3,g,bpm:BPM[g],key:9,offset:0,trigch:1,clocks:old?old.clocks:[],routes:old?old.routes:eight(track),names:old?old.names:[...TR],count:old?old.count:4,takes:[],secs:TPL[g].map(x=>blank(...x))};
 s.secs[1].d={on:eight(i=>i<3?1:0),p:eight(i=>i<3?[...BASE[g][i]]:p([])),take:eight(()=>null)};s.secs[1].ch=Object.keys(PROG[g])[0];return s}
// brani salvati con la 0.1: si completano senza perdere niente
function upgrade(s){const old=!s.v;s.v=3;s.takes=s.takes||[];s.count=s.count||4;s.names=s.names||[...TR];s.routes=eight(i=>({...track(i),...s.routes[i]}));
 // fino alla 0.2 il canale partiva da 1,2,3...: i synth ascoltano sull'1
 if(old)s.routes.forEach((r,i)=>{if(r.channel===i+1)r.channel=1});
 s.secs.forEach(x=>{if(!x.d)return;x.d.on=eight(i=>x.d.on[i]||0);x.d.p=eight(i=>x.d.p[i]||p([]));x.d.take=eight(i=>x.d.take?.[i]??null)});return s}
S=fresh('house');cur=1;
let outs=[],ins=[],chans=[],sel=0,recording=null,names=Array(9).fill(''),mode=null,seq=[],timer;
const clone=o=>JSON.parse(JSON.stringify(o));
const prevIdx=()=>{for(let i=cur-1;i>=0;i--)if(S.secs[i].d)return i;return -1};
function source(){let i=prevIdx();if(i<0)i=S.secs.findIndex((s,j)=>j!==cur&&s.d);return i}
function recipe(name,d){const n=name.toLowerCase(),r=clone(d);let t;const on=a=>r.on=eight(i=>i<3?a[i]:r.on[i]);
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

// eventi MIDI: [inizio in tick, nota, durata, forza]
const takeOf=(d,t)=>S.takes.find(k=>k.id===d.take[t]);
// note ricavate dagli accordi per tutto il giro, finché non le cambi a mano
function generated(sec,t){const chs=chordsOf(sec),out=[];chs.forEach((ch,b)=>{const root=48+((S.key+ch[0])%12),n=Q[ch[1]];
 sec.d.p[t].forEach((v,s)=>{if(!v)return;const a=b*96+s*6;
  if(ROLE[t]==='bass')out.push([a,root-12,12,100]);
  else if(ROLE[t]==='chords')n.forEach(x=>out.push([a,root+x,S.g==='ambient'?84:18,90]));
  else out.push([a,root+12+n[(s>>1)%n.length],12,100])})});return out}
const notesOf=(sec,t)=>sec.d.notes?.[t]||generated(sec,t);
function events(e){const sec=S.secs[e.i];if(!sec.d)return[];const out=[];
 for(let t=0;t<S.count;t++){if(!sec.d.on[t])continue;const k=takeOf(sec.d,t);
  // in registrazione: se suoni tu (controller) la traccia tace, altrimenti il synth esegue le note e si registra
  const mine=recording&&recording.track===t&&recording.sec===e.i;
  if(mine&&S.routes[t].midiIn)continue;
  if(k&&k.src==='audio'&&!mine)continue;
  const at=(e.b%(k?k.bars:chordsOf(sec).length))*96;
  (k?k.notes:notesOf(sec,t)).forEach(([a,note,len,vel])=>{if(a>=at&&a<at+96)out.push([a-at,t,note,len,vel])})}
 return out}
function clips(e){const sec=S.secs[e.i],out=[];if(!sec.d)return out;
 for(let t=0;t<S.count;t++){if(!sec.d.on[t]||(recording&&recording.track===t&&recording.sec===e.i))continue;const k=takeOf(sec.d,t);if(k&&k.src==='audio'&&k.file)out.push([k.file,e.b%k.bars])}
 return out}
function plan(m){const bars=(i,from,to)=>{const a=[];for(let b=from;b<to;b++)a.push({i,b});return a};
 const full=S.secs.map((s,i)=>s.d?i:-1).filter(i=>i>=0);
 if(m==='song')return full.flatMap(i=>bars(i,0,S.secs[i].b));
 if(!S.secs[cur].d)return[];
 if(m==='solo')return bars(cur,0,S.secs[cur].b);
 const i=prevIdx();if(i<0)return bars(cur,0,4);return bars(i,S.secs[i].b-4,S.secs[i].b).concat(bars(cur,0,4))}

function push(){if(mode)seq=plan(mode);
 return api.setSong({bpm:S.bpm,offsetMs:S.offset,trigChannel:S.trigch,routes:S.routes,selected:sel,clockOuts:S.clocks,
  loop:(mode?seq:[]).map(e=>({sec:e.i,bar:e.b,trigger:S.secs[e.i].trig??-1,events:events(e),clips:clips(e)}))})}
function changed(){push();clearTimeout(timer);timer=setTimeout(()=>api.autosave(JSON.stringify(S)),5000)}
function el(tag,props={},...kids){const e=Object.assign(document.createElement(tag),props);e.append(...kids);return e}
function inputOptions(){const o=[new Option('nessun ingresso','')];chans.forEach((n,i)=>o.push(new Option('mono: '+n,String(i))));
 for(let i=0;i+1<chans.length;i+=2)o.push(new Option('stereo: '+(i+1)+'+'+(i+2),i+'+'+(i+1)));return o}
function pick(id,title,options,value,set){const s=el('select',{id,title},...options);if(value&&![...s.options].some(o=>o.value===value))s.add(new Option('scollegato',value));s.value=value;s.onchange=()=>set(s.value);return el('label',{},title,s)}
function wave(take){const c=el('canvas',{width:640,height:44,className:'wave'}),g=c.getContext('2d'),w=640/take.bars;
 g.fillStyle='#ffffff14';for(let i=0;i<take.bars;i+=2)g.fillRect(i*w,0,w,44);
 g.fillStyle='#8c93a1';(take.peaks||[]).forEach((v,i)=>{const h=Math.max(1,v*42);g.fillRect(i*4,22-h/2,3,h)});
 g.fillStyle='#fff';take.notes.forEach(([a,n,len])=>g.fillRect(a/(take.bars*96)*640,42-(n%36),Math.max(2,len/(take.bars*96)*640),2));return c}
const noteName=n=>NOTES[n%12]+(Math.floor(n/12)-2);   // Do3 = nota MIDI 60, come in Ableton
const toneNames=ch=>Q[ch[1]].map(x=>NOTES[(S.key+ch[0]+x)%12]).join(' ');
const SCALE=[0,2,3,5,7,8,10];
let health={device:'',levels:[],heard:[],closedInputs:[],failedOutputs:[]},view='song',testMsg=Array(8).fill('');
function state(t){const r=S.routes[t];if(!r.dest)return['','non impostato'];
 if(r.dest==='vst')return names[t+1]?['ok','VST '+names[t+1]]:['bad','VST non caricato'];
 const o=outs.find(o=>o.id===r.dest);if(!o)return['bad','synth scollegato'];
 return health.failedOutputs.includes(r.dest)?['bad',o.name+': porta occupata']:['ok',o.name]}
async function playNote(t,note){const r=S.routes[t];testMsg[t]=await api.test(r.dest,r.channel,note,t)||'';$('#hint').textContent=testMsg[t]?S.names[t]+': '+testMsg[t]:'';
 if(view==='studio'){const e=$('#err'+t);if(e)e.textContent=testMsg[t]}}
function roll(sec,t,small){const take=takeOf(sec.d,t),notes=take?take.notes:notesOf(sec,t),chs=chordsOf(sec),bars=take?take.bars:chs.length;
 // righe: le note della scala e quelle usate, attorno al registro della traccia
 const base=ROLE[t]==='bass'?36:ROLE[t]==='chords'?48:60;
 const used=notes.map(n=>n[1]),lo=used.length?Math.min(...used)-2:base,hi=used.length?Math.max(...used)+2:base+12;
 const rows=[];for(let n=hi;n>=lo;n--)if(used.includes(n)||SCALE.includes((n-S.key+120)%12))rows.push(n);
 const keys=el('div',{className:'keys'},el('div'));
 const inner=el('div',{className:'inner'});inner.style.width=Math.max(100,bars*25)+'%';
 inner.style.setProperty('--bar',100/bars+'%');inner.style.setProperty('--beat',100/(bars*4)+'%');
 const head=el('div',{className:'chead'});for(let b=0;b<bars;b++){const ch=chs[b%chs.length];head.append(el('span',{textContent:small?chordName(ch):chordName(ch)+' ('+toneNames(ch)+')'}))}inner.append(head);
 rows.forEach(n=>{keys.append(el('button',{textContent:noteName(n),title:'Ascolta '+noteName(n),onclick:()=>playNote(t,n)}));
  const tone=Q[chs[0][1]].some(x=>(S.key+chs[0][0]+x)%12===n%12);
  const lane=el('div',{className:'lane'+(tone?' tone':'')});
  notes.filter(x=>x[1]===n).forEach(x=>{const d=el('div',{className:'nt',textContent:noteName(n),title:noteName(n)});d.style.left=x[0]/(bars*96)*100+'%';d.style.width='calc('+x[2]/(bars*96)*100+'% - 1px)';d.dataset.a=x[0];lane.append(d)});
  if(!small&&!take)lane.onclick=ev=>{const list=clone(notesOf(sec,t));
   const tick=ev.target.classList.contains('nt')?+ev.target.dataset.a:Math.floor((ev.clientX-lane.getBoundingClientRect().left)/lane.clientWidth*bars*8)*12;
   const i=list.findIndex(x=>x[1]===n&&x[0]<=tick&&tick<x[0]+x[2]);
   if(i>=0)list.splice(i,1);else{list.push([tick,n,ROLE[t]==='chords'?24:12,100]);playNote(t,n)}
   sec.d.notes=sec.d.notes||{};sec.d.notes[t]=list;draw()};
  inner.append(lane)});
 if(!small)inner.append(el('div',{id:'head2'}));
 const r=el('div',{className:'roll'+(small?' small':'')},keys,el('div',{className:'lanes'},inner));r.style.setProperty('--c',COL[t]);r.dataset.bars=bars;return r}
function tabs(){const box=$('#ttabs'),d=S.secs[cur].d;box.innerHTML='';for(let t=0;t<S.count;t++){const [c,txt]=state(t);
 const b=el('button',{className:(t===sel?'sel':'')+(d&&!d.on[t]?' muted':''),onclick:()=>{sel=t;draw()}},el('b',{textContent:S.names[t]+' '}),el('span',{className:'dot '+c}),document.createTextNode(txt));b.style.setProperty('--c',COL[t]);box.append(b)}}
function editor(){const box=$('#cur'),sec=S.secs[cur],t=sel;box.innerHTML='';tabs();
 if(!sec.d){box.append(el('p',{className:'note',textContent:'Parte vuota: premi «Continua da qui» oppure «Riempi vuota».'}),el('button',{textContent:'Riempi vuota',onclick:()=>{sec.d={on:eight(()=>1),p:eight(()=>p([])),take:eight(()=>null)};sec.ch=Object.keys(PROG[S.g])[0];draw()}}));return}
 const take=takeOf(sec.d,t),row=el('div',{className:'row'});
 row.append(el('button',{textContent:sec.d.on[t]?'✓ Suona in questa parte':'✕ Muta in questa parte',onclick:()=>{sec.d.on[t]^=1;draw()}}),
  el('button',{textContent:'● Registra',className:'recb'+(recording&&recording.track===t?' playing':''),onclick:()=>rec(t)}));
 if(take)row.append(el('button',{textContent:'Riproduci: '+(take.src==='audio'?'audio registrato':'note al synth'),onclick:()=>{if(take.file&&take.notes.length){take.src=take.src==='audio'?'midi':'audio';draw()}}}),
  el('button',{textContent:'Togli la registrazione',title:'Il file resta',onclick:()=>{sec.d.take[t]=null;draw()}}));
 else if(sec.d.notes?.[t])row.append(el('button',{textContent:'Rifai dagli accordi',onclick:()=>{delete sec.d.notes[t];draw()}}));
 row.append(el('span',{className:'note',textContent:take?'Note registrate.':'Clic per aggiungere o togliere una nota. Clic sul nome a sinistra per ascoltarla.'}));
 box.append(row);if(take&&take.peaks?.length)box.append(wave(take));box.append(roll(sec,t,false))}
function previous(sec){const box=$('#prev');box.innerHTML='';if(!sec||!sec.d){box.append(el('p',{className:'note',textContent:'Nessuna parte precedente con contenuto.'}));return}box.append(roll(sec,sel,true))}
function studio(){const box=$('#cards');box.innerHTML='';for(let t=0;t<S.count;t++){const r=S.routes[t];
 const name=el('input',{id:'name'+t,className:'tname',value:S.names[t],title:'Nome traccia',onchange:e=>{S.names[t]=e.target.value||TR[t];draw()}});
 const fields=el('div',{className:'row'},
  pick('ain'+t,'Audio: entra da',inputOptions(),r.audioIn,v=>{r.audioIn=v;sel=t;draw()}),
  pick('min'+t,'Suono con',[new Option('nessun controller',''),...ins.map(o=>new Option(o.name,o.id))],r.midiIn,v=>{r.midiIn=v;sel=t;draw()}),
  pick('dest'+t,'Note verso',[new Option('nessuna',''),new Option('VST: '+(names[t+1]||'carica…'),'vst'),...outs.map(o=>new Option(o.name,o.id))],r.dest,async v=>{r.dest=v;sel=t;testMsg[t]='';if(v==='vst'&&!names[t+1])await load(t+1);else if(v)await push();draw()}),
  pick('ch'+t,'Canale',Array.from({length:16},(_,i)=>new Option(i+1,i+1)),String(r.channel),v=>{r.channel=+v;changed()}),
  el('button',{textContent:'▶ Prova',onclick:()=>{sel=t;changed();playNote(t,ROLE[t]==='bass'?36:60)}}));
 if(r.dest==='vst')fields.append(el('button',{textContent:'Apri VST',onclick:()=>names[t+1]?api.openPlugin(t+1):load(t+1)}));
 const meters=el('div',{className:'row'},el('span',{className:'note',textContent:'audio'}),el('div',{className:'lvl'},el('i',{id:'lvl'+t})),el('span',{className:'note',id:'heard'+t}));
 const card=el('div',{className:'card'},el('div',{className:'row'},name,el('span',{className:'note',id:'st'+t})),fields,meters,el('p',{className:'err',id:'err'+t,textContent:testMsg[t]}));card.style.setProperty('--c',COL[t]);box.append(card)}
 const k=$('#clocks');k.innerHTML='';outs.forEach(o=>{const x=el('input',{type:'checkbox',checked:S.clocks.includes(o.id),onchange:()=>{S.clocks=x.checked?[...S.clocks,o.id]:S.clocks.filter(i=>i!==o.id);changed()}});k.append(el('label',{},x,o.name))});
 live()}
// spie: livello dell'ingresso, ultima nota ricevuta, porte che non si aprono
function live(){$('#dev').textContent=health.device?'In uso: '+health.device:'Nessuna scheda audio aperta';
 $('#shint').textContent=health.device?'':'Senza scheda audio non parte niente, nemmeno il MIDI: premi «Scheda audio» e scegline una.';
 for(let t=0;t<S.count;t++){const r=S.routes[t],l=$('#lvl'+t);if(!l)return;l.style.width=Math.min(100,Math.sqrt(health.levels[t]||0)*100)+'%';
  const h=health.heard.find(x=>x[0]===r.midiIn);
  $('#heard'+t).textContent=!r.midiIn?'':health.closedInputs.includes(r.midiIn)?'Il controller non si apre: è usato da un altro programma?':h?'MIDI ricevuto: '+noteName(h[1]):'Suona un tasto del controller…';
  const [,txt]=state(t);$('#st'+t).textContent=txt}}
async function rec(t){const r=S.routes[t],s=S.secs[cur];if(!s.d)return;
 if(!r.audioIn&&!r.midiIn){$('#hint').textContent='Per registrare «'+S.names[t]+'» scegli in Studio un ingresso audio o un controller.';return}
 await stop();sel=t;recording={track:t,sec:cur};s.d.on[t]=1;mode='solo';draw();await push();await api.record(t,s.b)}
function takeList(){const box=$('#takes');box.innerHTML='';const used=new Set(S.secs.flatMap(x=>x.d?x.d.take:[]));
 S.takes.forEach(k=>box.append(el('div',{className:'tk'},S.names[k.track]+' · '+k.name+' · '+(k.bytes/1048576).toFixed(1)+' MB'+(used.has(k.id)?' · in uso':''),
  el('button',{textContent:'Usa qui',onclick:()=>{const s=S.secs[cur];if(s.d){s.d.take[k.track]=k.id;draw()}}}))));
 $('#size').textContent=S.takes.length?'Audio del brano: '+(S.takes.reduce((a,k)=>a+k.bytes,0)/1048576).toFixed(1)+' MB':'Nessuna take ancora.'}
async function load(slot){const r=await api.loadPlugin(slot);if(!r)return;if(r.error){$('#hint').textContent=r.error;return}names[slot]=r.name;draw()}
function draw(){
 cur=Math.min(cur,S.secs.length-1);const s=S.secs[cur],pi=prevIdx();
 $('#genre').value=S.g;$('#bpm').value=S.bpm;$('#key').value=S.key;$('#offset').value=S.offset;$('#trig').value=s.trig??'';$('#trigch').value=S.trigch;
 $('#mname').textContent=names[0]||'nessun plugin caricato';
 const L=$('#line');L.innerHTML='';S.secs.forEach((x,i)=>{const b=el('button',{className:'sec'+(i===cur?' cur':'')+(x.d?'':' empty'),onclick:()=>{cur=i;hint='';draw()}},el('span',{textContent:x.n}),el('canvas',{width:160,height:42}),el('small',{textContent:x.b+' batt.'}));
  b.style.flex=Math.max(x.b,8)+' 1 0';b.style.setProperty('--c',secColor(x.n));
  if(x.d){const g=b.querySelector('canvas').getContext('2d');for(let t=0;t<S.count;t++){if(!x.d.on[t])continue;g.fillStyle=COL[t];const y=t*(42/S.count)+1,h=Math.max(2,42/S.count-2);if(x.d.take[t])g.fillRect(1,y,158,h);else{const w=chordsOf(x).length*96;notesOf(x,t).forEach(([a,,len])=>g.fillRect(a/w*160,y,Math.max(2,len/w*160-1),h))}}}L.append(b)});
 $('#sname').value=s.n;$('#sbars').value=s.b;
 $('#ptitle').textContent=pi<0?'Parte precedente':'Parte precedente: '+S.secs[pi].n;
 $('#ctitle').textContent=s.n+', '+s.b+' battute';$('#hint').textContent=hint;
 sel=Math.min(sel,S.count-1);previous(S.secs[pi]);editor();studio();
 const c=$('#chords');c.innerHTML='';if(s.d)chordsOf(s).forEach(ch=>c.append(el('b',{textContent:chordName(ch)})));
 const pr=$('#prog');pr.innerHTML='';Object.keys(PROG[S.g]).forEach(k=>pr.add(new Option(k,k)));if(s.ch)pr.value=s.ch;
 takeList();changed()}
window.__JUCE__.backend.addEventListener('count',n=>{$('#now').textContent='Registro tra '+n+'…'});
window.__JUCE__.backend.addEventListener('take',async t=>{if(!recording)return;const s=S.secs[recording.sec];recording=null;
 if(t.error){$('#hint').textContent=t.error}else if(s?.d&&(t.file||t.notes.length)){const id=Date.now();
  S.takes.push({id,track:t.track,name:s.n+' '+new Date().toLocaleTimeString('it-IT'),bars:t.bars,notes:t.notes,peaks:t.peaks,file:t.file||'',bytes:t.bytes||0,src:t.file?'audio':'midi'});s.d.take[t.track]=id}
 else $('#hint').textContent='Non è arrivato niente: controlla ingresso e controller.';
 draw()});
window.__JUCE__.backend.addEventListener('pos',({bar,step})=>{if(!mode)return;const e=seq[bar];if(!e||!S.secs[e.i])return;
 document.querySelectorAll('#chords .ph').forEach(x=>x.classList.remove('ph'));
 const h2=$('#head2');if(h2){const n=+h2.closest('.roll').dataset.bars;h2.style.display=e.i===cur?'block':'none';h2.style.left=((e.b%n)+step/16)/n*100+'%'}
 if(e.i===cur){const c=document.querySelectorAll('#chords b');if(c.length)c[e.b%c.length].classList.add('ph')}
 const abs=S.secs.slice(0,e.i).reduce((a,s)=>a+s.b,0)+e.b;$('#pos').textContent=String(abs+1).padStart(3,'0')+' . '+(Math.floor(step/4)+1)+' . '+(step%4+1);
 $('#now').textContent='Suona: '+S.secs[e.i].n+', battuta '+(e.b+1);
 const b=$('#line').children[e.i],h=$('#head');if(b){h.style.display='block';h.style.left=(b.offsetLeft+b.offsetWidth*(e.b+step/16)/S.secs[e.i].b)+'px'}});
async function stop(){const was=recording;recording=null;mode=null;await api.stop();$('#now').textContent='';$('#head').style.display='none';if($('#head2'))$('#head2').style.display='none';document.querySelectorAll('.ph,.playing').forEach(x=>x.classList.remove('ph','playing'));if(was)draw()}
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
function apply(r){if(!r||!r.ui)return false;S=upgrade(JSON.parse(r.ui));names=r.plugins;cur=Math.min(1,S.secs.length-1);return true}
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
function show(v){view=v;$('#pbrano').hidden=v!=='song';$('#pstudio').hidden=v!=='studio';$('#parr').hidden=$('#ptakes').hidden=v!=='song';$('#vsong').setAttribute('aria-pressed',v==='song');$('#vstudio').setAttribute('aria-pressed',v==='studio');draw()}
$('#vsong').onclick=()=>show('song');$('#vstudio').onclick=()=>show('studio');
setInterval(async()=>{const h=await api.status();if(!h)return;const changedPorts=String(h.failedOutputs)!==String(health.failedOutputs);health=h;if(view==='studio')live();else if(changedPorts)tabs()},200);
$('#addtr').onclick=()=>{S.count=Math.min(8,S.count+1);draw()};
let armedClean=$('#clean');armedClean.onclick=e=>twice(e.target,async()=>{await stop();const used=new Set(S.secs.flatMap(x=>x.d?x.d.take:[]));
 const gone=S.takes.filter(k=>!used.has(k.id));S.takes=S.takes.filter(k=>used.has(k.id));await api.trashFiles(gone.map(k=>k.file).filter(Boolean));draw()});
outs=await api.midiOutputs();ins=await api.midiInputs();chans=await api.audioInputs();apply(await api.loadAutosave());draw();
setInterval(async()=>{if(recording||['INPUT','SELECT'].includes(document.activeElement?.tagName))return;
 const n=[await api.midiOutputs(),await api.midiInputs(),await api.audioInputs()];if(JSON.stringify(n)!==JSON.stringify([outs,ins,chans])){[outs,ins,chans]=n;draw()}},3000);
