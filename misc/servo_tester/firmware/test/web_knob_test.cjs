// Run with Node.js: node test/web_knob_test.cjs
const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict');
const source=fs.readFileSync('include/web_page.h','utf8').split('<script>')[1].split('</script>')[0].replace('controls();poll();','');
const elements=new Map(),requests=[],timers=[];
function element(id){
 if(!elements.has(id))elements.set(id,{textContent:'',attrs:{},style:{values:{},setProperty(k,v){this.values[k]=v}},listeners:{},
 setAttribute(k,v){this.attrs[k]=v},addEventListener(k,v){this.listeners[k]=v},
 getBoundingClientRect(){return {left:0,top:0,width:176,height:176}},
 setPointerCapture(){},hasPointerCapture(){return false},releasePointerCapture(){},focus(){}});
 return elements.get(id);
}
const context=vm.createContext({document:{querySelector:element,querySelectorAll:()=>[]},
 setTimeout:(callback,delay)=>{timers.push({callback,delay});return timers.length},clearTimeout(){},performance:{now:()=>1000},AbortController,URLSearchParams,
 fetch:(url,options)=>new Promise((resolve,reject)=>requests.push({url,options,resolve,reject}))});
const run=code=>vm.runInContext(code,context);
run(source);
const state={pulse:1537,frequency:50,m1:1000,m2:1500,coarse:false,frequencyMode:false,battery:null,power:true,sleeping:false};
const render=s=>run('render('+JSON.stringify(s)+')');
function ack(request,pulse){request.resolve({ok:true,json:async()=>({...state,pulse})})}
(async()=>{
 render(state);run('turnKnob(1)');assert.equal(run('knobValue'),1538);
 const sending=run('knobTimer=null;sendKnob()');assert.equal(requests.length,1);
 for(let i=0;i<10;i++)run('turnKnob(1)');
 assert.equal(run('pendingValue'),1548);assert.equal(requests.length,1);
 ack(requests[0],1538);await sending;
 assert.equal(run('knobValue'),1548); // old acknowledgements cannot snap the knob back
 assert.equal(timers[timers.length-1].delay,100); // next send waits 100 ms after the response
 const final=run('knobTimer=null;sendKnob()');assert.equal(requests.length,2);
 assert.equal(requests[1].options.body.get('value'),'1548');ack(requests[1],1548);await final;
 assert.equal(run('pendingValue'),null);assert.equal(run('knobValue'),1548);
 render({...state,coarse:true});run('turnKnob(1)');
 assert.equal(run('knobValue'),1550); // coarse reaches the next multiple of its 50 us step
 run('turnKnob(-1)');assert.equal(run('knobValue'),1500);
 run('cancelKnob()');render({...state,coarse:true});run('turnKnob(-1)');assert.equal(run('knobValue'),1500);
 run('cancelKnob()');render({...state,coarse:true});run('turnKnob(2)');assert.equal(run('knobValue'),1600);
 run('cancelKnob()');render({...state,coarse:true});run('turnKnob(-2)');assert.equal(run('knobValue'),1450);
 run('cancelKnob()');render(state);
 const point=(angle)=>({pointerId:1,button:0,clientX:88+70*Math.cos(angle*Math.PI/180),clientY:88+70*Math.sin(angle*Math.PI/180),preventDefault(){}});
 element('#parameter-knob').listeners.pointerdown(point(179));
 element('#parameter-knob').listeners.pointermove(point(-177));
 assert.equal(run('knobValue'),1538); // +4 degrees across the +/-180 seam
 assert.equal(run('knobVisualAngle'),273);
 element('#parameter-knob').listeners.pointermove(point(-175));
 assert.equal(run('knobValue'),1538); // indicator moves even below one pulse step
 assert.equal(run('knobVisualAngle'),275);
 for(let angle=-171;angle<=185;angle+=4)element('#parameter-knob').listeners.pointermove(point(angle));
 assert.equal(run('knobVisualAngle'),635); // one full turn, no 270-degree mapping
 assert.equal(run('knobValue'),1628);
 const visual=run('knobVisualAngle');

 render({...state,pulse:1000});assert.equal(run('knobValue'),1628);
 assert.equal(run('knobVisualAngle'),visual); // polling during drag
 element('#parameter-knob').listeners.pointerup(point(-177));
 assert.equal(run('pendingValue'),1628); // preserve the final unsent position
 assert.equal(run('knobVisualAngle'),visual); // release does not reset the angle
 run('cancelKnob()');render(state);run('setKnobValue(9999)');assert.equal(run('knobValue'),2500);
 element('#parameter-knob').listeners.pointerdown(point(0));
 element('#parameter-knob').listeners.pointermove(point(4));
 assert.equal(run('knobValue'),2500);assert.equal(run('knobVisualAngle'),94);
 element('#parameter-knob').listeners.pointermove(point(0));
 assert.equal(run('knobValue'),2499); // reverse immediately at the limit
 element('#parameter-knob').listeners.pointerup(point(0));
 run('setKnobValue(0)');assert.equal(run('knobValue'),500);
 render({...state,sleeping:true});assert.equal(run('pendingValue'),null);
 run('turnKnob(1)');assert.equal(run('pendingValue'),null);
 run('cancelKnob()');render({...state,pulse:500,coarse:true});
 element('#parameter-knob').listeners.pointerdown(point(0));
 for(let angle=1;angle<=135;angle++)element('#parameter-knob').listeners.pointermove(point(angle));
 assert.equal(run('knobValue'),1500); // half the range in 135 degrees
 for(let angle=136;angle<=270;angle++)element('#parameter-knob').listeners.pointermove(point(angle));
 assert.equal(run('knobValue'),2500); // full range in 3/4 turn
 assert.ok(Math.abs(run('knobVisualAngle')-360)<1e-9); // still follows the finger 1:1
 for(let angle=269;angle>=0;angle--)element('#parameter-knob').listeners.pointermove(point(angle));
 assert.equal(run('knobValue'),500); // symmetric on reversal
 element('#parameter-knob').listeners.pointerup(point(0));
 run('cancelKnob()');
 render(state);run('turnKnob(1)');const failed=run('knobTimer=null;sendKnob()');run('turnKnob(5)');
 requests[2].reject(Error('offline'));await failed;
 assert.equal(run('pendingValue'),null);assert.equal(run('knobInFlight'),false);
 assert.equal(element('#error').textContent,'offline');
 render(state);
 const toggle=run("cmd('precision')");
 assert.equal(requests[3].options.body.get('action'),'precision');
 requests[3].resolve({ok:true,json:async()=>({...state,coarse:true})});await toggle;
 assert.equal(element('#knob-mode').textContent,'Rapide');
 assert.equal(element('#knob-center').attrs['aria-pressed'],true);
 run('turnKnob(1)');assert.equal(run('knobValue'),1550);
 const frequencyState={...state,frequencyMode:true,coarse:true};
 render(frequencyState); // changing selection drops a queued duration command
 assert.equal(run('pendingValue'),null);assert.equal(run('knobValue'),50);
 assert.equal(element('#knob-value').textContent,'50 Hz');
 assert.equal(element('#knob-label').textContent,'Fréquence');
 assert.equal(element('#parameter-knob').attrs['aria-valuemin'],50);
 assert.equal(element('#parameter-knob').attrs['aria-valuemax'],400);
 run('turnKnob(1)');assert.equal(run('knobValue'),60);
 const frequencySend=run('knobTimer=null;sendKnob()');
 assert.equal(requests[4].options.body.get('action'),'frequency');
 assert.equal(requests[4].options.body.get('value'),'60');
 requests[4].resolve({ok:true,json:async()=>({...frequencyState,frequency:60})});await frequencySend;
 assert.equal(run('latestState.pulse'),1537); // frequency commands preserve duration
 render(frequencyState);
 element('#parameter-knob').listeners.pointerdown(point(0));
 for(let angle=1;angle<=270;angle++)element('#parameter-knob').listeners.pointermove(point(angle));
 assert.equal(run('knobValue'),400); // full frequency range in 270 degrees
 render(state); // physical selection change during a gesture
 assert.equal(run('pendingValue'),null);assert.equal(run('knobPointer'),null);
 assert.equal(element('#knob-value').textContent,'1537 µs');
 render({...frequencyState,coarse:false,frequency:399});run('turnKnob(1)');
 assert.equal(run('knobValue'),400);run('turnKnob(1)');assert.equal(run('knobValue'),400);
 run('cancelKnob()');render({...frequencyState,coarse:false,frequency:50});
 run('turnKnob(-1)');assert.equal(run('knobValue'),50);
 console.log('Knob tests passed: continuous/coalesced commands, final value, fine/coarse, angle wrap, sleep and failures');
})().catch(e=>{console.error(e);process.exitCode=1});
