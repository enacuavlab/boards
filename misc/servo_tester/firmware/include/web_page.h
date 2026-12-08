#pragma once
const char PAGE[] PROGMEM=R"HTML(<!doctype html><html lang="fr"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>ServoTester</title><style>
body{font:18px system-ui;background:#101d29;color:#ecf4fa;max-width:560px;margin:30px auto;padding:16px}button,input{font:inherit;border:0;border-radius:8px;padding:12px;margin:5px}button{background:#69dbb5;color:#102b28;cursor:pointer}section{background:#203343;padding:16px;border-radius:14px;margin:15px 0}input{width:110px}small{color:#b6cbdc}button{touch-action:manipulation;transition:transform .08s,background-color .08s}
button:active:not(:disabled){transform:translateY(1px);background:#39bb93}
button:focus-visible{outline:2px solid #fff;outline-offset:2px}
button:disabled{opacity:.4}
.knob-wrap{display:grid;justify-items:center;gap:8px;margin:20px 0}
#parameter-knob{--angle:0deg;position:relative;width:100%;height:100%;box-sizing:border-box;border-radius:50%;background:radial-gradient(circle at 40% 35%,#405c70,#152636);border:3px solid #69dbb5;box-shadow:0 5px 12px #0005;display:grid;place-items:center;touch-action:none;user-select:none;cursor:grab}
#parameter-knob::after{content:"";position:absolute;top:50%;left:calc(50% - 3px);width:6px;height:20px;margin-top:-10px;border-radius:3px;background:#69dbb5;transform:rotate(var(--angle)) translateY(-65px);pointer-events:none}
#parameter-knob:active{cursor:grabbing;background:#294657}
#parameter-knob:focus-visible{outline:2px solid white;outline-offset:5px}
#parameter-knob[aria-disabled="true"]{opacity:.4;cursor:default}
.knob-row{display:grid;grid-template-columns:40px minmax(0,176px) 40px;align-items:end;gap:8px;width:100%;max-width:272px}
.knob-row>button{margin:0;min-height:44px;padding:8px}
.knob-dial{position:relative;width:100%;aspect-ratio:1}
.knob-center{position:absolute;top:50%;left:50%;transform:translate(-50%,-50%);width:68%;height:68%;margin:0;padding:0;border-radius:50%;background:transparent;color:inherit;display:flex;flex-direction:column;justify-content:center;align-items:center;gap:5px}
.knob-center:active:not(:disabled){transform:translate(-50%,-50%) scale(.97);background:#294657}
#knob-value{font-size:clamp(20px,5vw,26px);pointer-events:none}
#knob-mode{font-size:13px;color:#b6cbdc;pointer-events:none}
@media(prefers-reduced-motion:reduce){button{transition:none}}</style>
<h1>ServoTester</h1>
<section><div class="knob-wrap"><label id="knob-label">Durée de l’impulsion</label><div class="knob-row"><button aria-label="Diminuer le paramètre sélectionné" onclick="cmd('step',-1)">−</button><div class="knob-dial"><div id="parameter-knob" role="slider" tabindex="0" aria-labelledby="knob-label" aria-describedby="knob-help" aria-valuemin="500" aria-valuemax="2500" aria-valuenow="1500" aria-disabled="true"></div><button id="knob-center" class="knob-center" type="button" aria-label="Activer le mode rapide" aria-pressed="false" title="Cliquer pour basculer précis / rapide" onclick="cmd('precision')"><output id="knob-value">1500 µs</output><span id="knob-mode">Précis</span></button></div><button aria-label="Augmenter le paramètre sélectionné" onclick="cmd('step',1)">+</button></div><small id="knob-help">Tourner · flèches clavier · 1 µs / cran</small><small id="knob-range">500–2500 µs · centre : précis / rapide</small><button id="selection" aria-pressed="false" onclick="cmd('selection')">Durée / fréquence</button></div><form onsubmit="event.preventDefault();cmd('pulse',Number(this.pulse.value))"><label>Durée µs <input name="pulse" type="number" min="500" max="2500" required></label><button>Appliquer</button></form><form onsubmit="event.preventDefault();cmd('frequency',Number(this.frequency.value))"><label>Fréquence Hz <input name="frequency" type="number" min="50" max="400" required></label><button>Appliquer</button></form><p id="values"></p></section>
<section><p id="mem"></p><button onclick="cmd('recall1')">Rappeler M1</button><button onclick="cmd('store1')">Enregistrer M1</button><br><button onclick="cmd('recall2')">Rappeler M2</button><button onclick="cmd('store2')">Enregistrer M2</button></section><p id="battery"></p><button onclick="cmd('sleep')">Mettre en veille</button><p id="error" role="alert"></p>
<script>
let commandBusy=false,sleeping=false,connected=false,pollInFlight=null;
let latestState=null,knobValue=1500,knobPointer=null,knobAngle=null,knobRemainder=0,knobVisualAngle=0;
let pendingAction='pulse',pendingValue=null,knobInFlight=false,knobTimer=null,lastKnobSend=-Infinity;
const knob=document.querySelector('#parameter-knob');
function frequencySelected(){return !!(latestState&&latestState.frequencyMode)}
function knobAction(){return frequencySelected()?'frequency':'pulse'}
function knobStateValue(){return latestState[knobAction()]}
function knobUnit(){return frequencySelected()?'Hz':'µs'}
function knobMin(){return frequencySelected()?50:500}
function knobMax(){return frequencySelected()?400:2500}
function paintKnob(){
 knob.style.setProperty('--angle',knobVisualAngle+'deg');
 knob.setAttribute('aria-valuenow',knobValue);
 knob.setAttribute('aria-valuetext',knobValue+(frequencySelected()?' hertz':' microsecondes'));
 knob.setAttribute('aria-valuemin',knobMin());knob.setAttribute('aria-valuemax',knobMax());
 document.querySelector('#knob-label').textContent=frequencySelected()?'Fréquence':'Durée de l’impulsion';
 document.querySelector('#knob-range').textContent=knobMin()+'–'+knobMax()+' '+knobUnit()+' · centre : précis / rapide';
 document.querySelector('#knob-value').textContent=knobValue+' '+knobUnit();
}
function knobStep(){return latestState&&latestState.coarse?(frequencySelected()?10:50):1}
function knobDegreesPerStep(){return latestState&&latestState.coarse?270*knobStep()/(knobMax()-knobMin()):4}
function syncKnob(){
 if(!latestState)return;
 if(knobPointer===null&&pendingValue===null&&!knobInFlight){
  knobVisualAngle+=(knobStateValue()-knobValue)*knobDegreesPerStep()/knobStep();
  knobValue=knobStateValue();paintKnob();
 }
 document.querySelector('#knob-help').textContent=(latestState.coarse?'Rapide : plage complète en 270° · ':'Précis : ')+knobStep()+' '+knobUnit()+' / cran';
}
function cancelKnob(){
 pendingValue=null;clearTimeout(knobTimer);knobTimer=null;
 const pointer=knobPointer;knobPointer=null;knobAngle=null;knobRemainder=0;
 if(pointer!==null&&knob.hasPointerCapture(pointer))knob.releasePointerCapture(pointer);
 syncKnob();
}
function scheduleKnob(){
 if(pendingValue===null||knobInFlight||knobTimer!==null)return;
 knobTimer=setTimeout(()=>{knobTimer=null;sendKnob()},Math.max(0,100-(performance.now()-lastKnobSend)));
}
async function sendKnob(){
 if(pendingValue===null||knobInFlight)return;
 if(!connected||sleeping){cancelKnob();return}
 if(commandBusy){knobTimer=setTimeout(()=>{knobTimer=null;sendKnob()},100);return}
 const value=pendingValue,action=pendingAction;pendingValue=null;knobInFlight=true;
 const ok=await cmd(action,value);
 // Leave at least 100 ms after each response before sending the next value.
 lastKnobSend=performance.now();knobInFlight=false;
 if(!ok)cancelKnob();
 syncKnob();scheduleKnob();
}
function setKnobValue(value){
 if(!connected||sleeping)return;
 value=Math.max(knobMin(),Math.min(knobMax(),value));
 if(value===knobValue)return;
 if(knobPointer===null)knobVisualAngle+=(value-knobValue)*knobDegreesPerStep()/knobStep();
 knobValue=value;pendingValue=value;pendingAction=knobAction();paintKnob();scheduleKnob();
}
function turnKnob(crans){
 if(!crans)return;
 const step=knobStep(),grid=crans>0?Math.floor(knobValue/step):Math.ceil(knobValue/step);
 setKnobValue((grid+crans)*step);
}
function pointerAngle(e){
 const box=knob.getBoundingClientRect(),x=e.clientX-box.left-box.width/2,y=e.clientY-box.top-box.height/2;
 return Math.hypot(x,y)<12?null:Math.atan2(y,x)*180/Math.PI;
}
knob.addEventListener('pointerdown',e=>{
 if(!connected||sleeping||knobPointer!==null||e.button!==0)return;
 knobPointer=e.pointerId;knobAngle=pointerAngle(e);knobRemainder=0;
 if(knobAngle!==null){knobVisualAngle=knobAngle+90;paintKnob()}
 knob.setPointerCapture(e.pointerId);knob.focus();e.preventDefault();
});
knob.addEventListener('pointermove',e=>{
 if(e.pointerId!==knobPointer)return;
 const angle=pointerAngle(e);
 if(angle===null||knobAngle===null){
  knobAngle=angle;
  if(angle!==null){knobVisualAngle=angle+90;paintKnob()}
  return;
 }
 const delta=(angle-knobAngle+540)%360-180;knobAngle=angle;
 // The indicator follows every degree of the gesture, including full turns
 // and travel at the pulse limits. Only the pulse value is quantized.
 knobVisualAngle+=delta;paintKnob();
 knobRemainder+=delta;
 const degrees=knobDegreesPerStep();
 // Tolerate floating-point noise when the gesture lands on an exact step.
 const crans=Math.trunc((knobRemainder+Math.sign(knobRemainder)*1e-9)/degrees);
 if(crans){knobRemainder-=crans*degrees;turnKnob(crans)}
});
function finishKnob(e){
 if(e.pointerId!==knobPointer)return;
 knobPointer=null;knobAngle=null;knobRemainder=0;
 if(knob.hasPointerCapture(e.pointerId))knob.releasePointerCapture(e.pointerId);
 syncKnob();scheduleKnob();
}
knob.addEventListener('pointerup',finishKnob);
knob.addEventListener('pointercancel',finishKnob);
knob.addEventListener('lostpointercapture',finishKnob);
knob.addEventListener('keydown',e=>{
 if(!connected||sleeping)return;
 if(['ArrowUp','ArrowRight','ArrowDown','ArrowLeft','Home','End'].includes(e.key)){
  e.preventDefault();
  if(e.key==='Home')setKnobValue(knobMin());
  else if(e.key==='End')setKnobValue(knobMax());
  else turnKnob(e.key==='ArrowUp'||e.key==='ArrowRight'?1:-1);
 }
});
function controls(){document.querySelectorAll('button').forEach(b=>b.disabled=sleeping||!connected);knob.setAttribute('aria-disabled',sleeping||!connected);if(sleeping||!connected)cancelKnob()}
function render(s){
 const selectionChanged=latestState&&latestState.frequencyMode!==s.frequencyMode;
 if(latestState&&latestState.coarse!==s.coarse)knobRemainder=0;
 latestState=s;
 if(selectionChanged){knobValue=knobStateValue();cancelKnob();paintKnob()}
 document.querySelector('#knob-mode').textContent=s.coarse?'Rapide':'Précis';
 document.querySelector('#knob-center').setAttribute('aria-pressed',s.coarse);
 document.querySelector('#knob-center').setAttribute('aria-label',s.coarse?'Activer le mode précis':'Activer le mode rapide');
 document.querySelector('#selection').setAttribute('aria-pressed',s.frequencyMode);
 document.querySelector('#values').textContent=s.pulse+' µs · '+s.frequency+' Hz · 5 V '+(s.power?'actif':'coupé');
 document.querySelector('#mem').textContent='M1 : '+s.m1+' µs / M2 : '+s.m2+' µs';
 document.querySelector('#battery').textContent=s.battery===null?'Batterie : calibration à configurer':('Batterie : '+s.battery.toFixed(2)+' V');
 sleeping=s.sleeping;connected=true;
 controls();syncKnob();
}
async function request(url,options){
 const controller=new AbortController(),timer=setTimeout(()=>controller.abort(),2200);
 try{
  const r=await fetch(url,{...options,signal:controller.signal,cache:'no-store'});
  if(!r.ok)throw Error(await r.text());
  const s=await r.json();render(s);return s;
 }finally{clearTimeout(timer)}
}
async function cmd(action,value=0){
 if(commandBusy||sleeping||!connected)return false;
 commandBusy=true;
 document.querySelector('#error').textContent='';
 try{
  // Preserve clicks made during a background refresh.
  if(pollInFlight)await pollInFlight;
  if(!connected||sleeping)throw Error('Testeur indisponible.');
  await request('/api/command',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams({action,value})});
  return true;
 }catch(e){document.querySelector('#error').textContent=e.message;return false}
 finally{commandBusy=false;scheduleKnob()}
}
async function poll(){
 if(!commandBusy&&!knobInFlight&&pendingValue===null){
  pollInFlight=(async()=>{
   try{await request('/api/state')}
   catch(e){connected=false;controls()}
  })();
  await pollInFlight;pollInFlight=null;
 }
 setTimeout(poll,500);
}
controls();poll();
</script></html>)HTML";
