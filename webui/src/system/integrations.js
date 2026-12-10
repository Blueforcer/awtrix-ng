//linux:begin
document.head.append(el('style',null,`
#sec-voice .badge{flex:none;font-size:12.5px;padding:5px 11px;white-space:nowrap;word-break:normal}
#sec-voice .badge:not(.good,.bad){border:1px solid var(--brd2)}
#sec-voice .badge::before{content:'';display:inline-block;width:8px;height:8px;margin-right:7px;border-radius:50%;background:currentColor}
#sec-voice>.rows{padding-bottom:0;margin-bottom:-1px}
#sec-voice .cfggrp{font-size:13.5px;font-weight:500;margin:0}
@media(max-width:760px){
  #sec-voice .vcstate{grid-template-columns:auto minmax(0,1fr)}
  #sec-voice .vcstate .lab{display:contents}
  #sec-voice .vcstate .ctl{justify-content:flex-end}
  #sec-voice .vcstate .help{grid-row:2;grid-column:1/-1}
  #sec-voice .badge{flex:initial;white-space:normal}
}
#sec-voice .ctl,.cfgsection.secret .ctl{flex-wrap:wrap}
#sec-voice .ctl input[type=password],.cfgsection.secret .ctl input[type=password]{flex:1 1 180px}
`));
const GPSTATE={ready:'mqup',waiting:'mqdown',connecting:'mqbusy',pairing:'scanning'};
function gamepadSection(page){
  const pair=el('button',null,t('gpPairBtn')),help=el('span');
  const phones=[1,2].map(player=>{
    const state=el('div',{class:'badge good','data-phone':player});
    const row=actionRow(t('gpPhone')+' '+player,null,[state]);
    row.style.display='none';
    return {player,state,row};
  });
  let cur=null,pending=false;
  const load=async()=>paint((await api('/api/v1/gamepad',{timeout:4000})).data);
  const rows=[1,2].map(id=>{
    const state=el('div',{class:'badge','data-gamepad':id});
    const forget=armable(el('button',{style:'display:none','aria-label':t('gpForget')+' '+t('gpDevice')+' '+id},t('gpForget')),async()=>{
      forget.disabled=true;
      try{await req('DELETE','/api/v1/gamepad/'+id);await load();}
      catch(e){toastErr(e);}
      finally{forget.disabled=false;}
    });
    return {id,state,forget,row:actionRow(t('gpDevice')+' '+id,null,[state,forget])};
  });
  const paint=d=>{
    cur=d;
    const devices=d.devices||[],pairing=devices.some(p=>p.state==='pairing');
    const full=devices.length===2&&devices.every(p=>p.address);
    for(const row of rows){
      const p=devices.find(p=>p.id===row.id)||{state:'unpaired'};
      row.state.className='badge'+(p.state==='ready'?' good':'');
      row.state.replaceChildren(t(GPSTATE[p.state]||'gpNone')+(p.name?' · '+p.name:'')+
        (p.player?' · '+t('gpPlayer')+' '+p.player:''));
      row.forget.style.display=p.address?'':'none';
    }
    for(const p of phones){
      const r=(d.remotes||[]).find(r=>r.player===p.player);
      p.row.style.display=r?'':'none';
      p.state.replaceChildren(r?r.name+' · '+t('gpPlayer')+' '+r.player:'');
    }
    pair.disabled=pending||pairing||full;
    help.replaceChildren(t(full?'gpFull':'gpPairH'));
  };
  pair.disabled=true;
  pair.addEventListener('click',async()=>{
    pending=true;pair.disabled=true;
    try{await post('/api/v1/gamepad/pair');await load();}
    catch(e){toastErr(e);}
    finally{pending=false;if(cur)paint(cur);}
  });
  page.section('gamepad','Gamepad','',[
    ...rows.map(r=>r.row),...phones.map(p=>p.row),actionRow(t('gpPair'),help,[pair])]);
  poller(load,()=>!cur||cur.devices?.some(p=>p.state==='pairing'||p.state==='connecting')?2000:5000);
}
function voiceSection(page){
  const OFF='off',HA='ha',APP='app:',UNLINKED=['offline','connecting','error'];
  const assist=el('select',{'aria-label':t('vcAssist')});
  assist.addEventListener('change',()=>store({assistant:assist.value}));
  const state=el('div',{class:'badge'}),hint=el('span');
  const stateRow=actionRow(t('oaStatus'),hint,[state]);
  stateRow.classList.add('vcstate');
  const wakeHint=el('span');
  const wake=mkSwitch(false,()=>store({wakeWord:wake.input.checked}));
  const wakeRow=actionRow(t('vcWake'),wakeHint,[wake.node]);
  const WW='/api/v1/voice/wake-word';
  const word=el('div',{class:'badge good'}),wordHint=el('span',null,t('vcWordH'));
  const wordIn=el('input',{type:'file',accept:'.tflite,.json',multiple:'',style:'display:none'});
  const wordUp=el('button',null,t('svUpload'));wordUp.addEventListener('click',()=>wordIn.click());
  const wordBack=armable(el('button',{style:'display:none'},t('svBuiltin')),()=>sendWord('DELETE'));
  const wordRow=actionRow(t('vcWord'),wordHint,[word,wordBack,wordUp,wordIn]);
  let wordAsked=false;
  const paintWord=w=>{
    wordHint.replaceChildren(w.error?t('vcWordBad').replace('{s}',w.error):t('vcWordH'));
    warn(wordHint,!!w.error);
  };
  wordIn.addEventListener('change',()=>{
    const files=[...wordIn.files];wordIn.value='';
    if(!files.length)return;
    const model=files.find(f=>/\.tflite$/i.test(f.name)),settings=files.find(f=>/\.json$/i.test(f.name));
    if(files.length!==2||!model||!settings)return toast(t('vcWordPick'),false);
    const fd=new FormData();fd.append('model',model,model.name);fd.append('settings',settings,settings.name);
    sendWord('POST',fd);
  });
  async function sendWord(method,body){
    wordUp.disabled=true;
    try{
      paintWord((await api(WW,{method,body,headers:{'X-Awtrix-Voice':'1'},timeout:60000})).data);
      toast(t('saved'));
    }catch(e){toastErr(e);}
    wordUp.disabled=false;
    try{await load();}catch(e){}
  }
  const sens=el('select',{'aria-label':t('vcSens')},['low','normal','high','custom'].map(v=>el('option',{value:v},t('vcSens'+v))));
  const cut=el('input',{type:'number',min:'0.3',max:'0.99',step:'0.01',placeholder:'0.30–0.99','aria-label':t('vcCut')});
  let custom=false;
  sens.addEventListener('change',()=>{
    custom=sens.value==='custom';
    if(!custom)return store({wakeSensitivity:sens.value,wakeCutoff:null});
    cut.value='';
    show([cutRow],true);
    cut.focus();
  });
  cut.addEventListener('change',()=>{
    const v=+cut.value;
    if(cut.value&&v>=.3&&v<=.99)store({wakeCutoff:v});
    else toast(t('vcfwakeCutoff'),false);
  });
  const sensRow=actionRow(t('vcSens'),t('vcSensH'),[sens]),cutRow=actionRow(t('vcCut'),t('vcCutH'),[cut]);
  const stop=mkSwitch(true,()=>store({wakeInterrupts:stop.input.checked}));
  const stopRow=actionRow(t('vcStop'),t('vcStopH'),[stop.node]);
  const early=mkSwitch(true,()=>store({earlyAnswer:early.input.checked}));
  const earlyRow=actionRow(t('vcEarly'),t('vcEarlyH'),[early.node]);
  const report=mkSwitch(false,()=>store({reportExchanges:report.input.checked}));
  const reportRow=actionRow(t('vcReport'),t('vcReportH'),[report.node]);
  const listen=mkSwitch(false,()=>store({listenAfterAgent:listen.input.checked}));
  const listenRow=actionRow(t('vcListen'),t('vcListenH'),[listen.node]);
  const LOOK=['house','eyes'];
  const look=el('select',{'aria-label':t('vcLook')},LOOK.map(v=>el('option',{value:v},t('vcLook'+v))));
  look.addEventListener('change',()=>store({look:look.value}));
  const lookRow=actionRow(t('vcLook'),t('vcLookH'),[look]);
  const CONFIRM=['speech','tone','areas'];
  const confirm=el('select',{'aria-label':t('vcConfirm')},CONFIRM.map(v=>el('option',{value:v},t('vcConfirm'+v))));
  confirm.addEventListener('change',()=>store({confirm:confirm.value}));
  const confirmRow=actionRow(t('vcConfirm'),t('vcConfirmH'),[confirm]);
  const areaBoxes=el('div',{class:'days'}),areaHint=el('span',null,t('vcAreasH'));
  const areasRow=actionRow(t('vcAreas'),areaHint,[areaBoxes]);
  const areaInputs=new Map();
  let areaSig='';
  // The areas Home Assistant lists, then any chosen one it no longer lists, so it can be unticked.
  function paintAreas(d){
    const chosen=Array.isArray(d.config.confirmAreas)?d.config.confirmAreas:[];
    const listed=(Array.isArray(d.areas)?d.areas:[]).filter(a=>a&&typeof a.id==='string'&&a.id);
    const known=new Set(listed.map(a=>a.id));
    const areas=[...listed.map(a=>[a.id,a.name||a.id]),...chosen.filter(id=>!known.has(id)).map(id=>[id,id])];
    const sig=JSON.stringify(areas);
    if(sig!==areaSig){
      areaSig=sig;
      areaInputs.clear();
      areaBoxes.replaceChildren(...areas.map(([id,name])=>{
        const box=el('input',{type:'checkbox'});
        box.addEventListener('change',()=>store({confirmAreas:[...areaInputs].filter(([,b])=>b.checked).map(([a])=>a)}));
        areaInputs.set(id,box);
        return el('label',{class:'daybox'},box,el('span',null,name));
      }));
    }
    for(const[id,box]of areaInputs)box.checked=chosen.includes(id);
    const bad=typeof d.areasError==='string'?d.areasError:'';
    areaHint.replaceChildren(bad?t('vcAreasBad').replace('{s}',bad):listed.length?t('vcAreasH'):t('vcAreasWait'));
    warn(areaHint,!!bad);
  }
  const url=el('input',{type:'text',inputmode:'url',autocomplete:'off',spellcheck:'false',placeholder:'http://homeassistant.local:8123','aria-label':t('vcUrl')});
  const token=el('input',{type:'password',autocomplete:'new-password',spellcheck:'false','aria-label':t('vcToken')});
  const clear=armable(el('button',null,t('seRemove')),()=>store({clearToken:true}));
  const connect=el('button',{class:'pri'},t('vcConnect'));
  const pipe=el('select',{'aria-label':t('vcPipe')});
  pipe.addEventListener('change',()=>store({pipeline:pipe.value}));
  const pipeRow=actionRow(t('vcPipe'),t('vcPipeH'),[pipe]);
  const dev=el('input',{type:'text',autocomplete:'off',spellcheck:'false',placeholder:t('vcDevP'),'aria-label':t('vcDev')});
  dev.addEventListener('change',()=>{
    dev.value=dev.value.trim().split(/[/?#]/).filter(Boolean).pop()||'';
    store({device:dev.value});
  });
  const devRow=actionRow(t('vcDev'),t('vcDevH'),[dev]);
  const{box,rows}=scriptSectionBox('haset',t('vcHaBox'));
  rows.append(actionRow(t('vcUrl'),null,[url]),actionRow(t('vcToken'),t('vcTokenH'),[token,clear]),
    el('div',{class:'frow full'},el('div',{class:'ctl'},connect)),pipeRow,devRow);
  let cur=null,pipes='',apps='',opened=false;
  const reason=code=>STR['vce'+code]?t('vce'+code):code;
  const fix=code=>STR['vcx'+code]||'';
  const show=(nodes,on)=>{for(const node of nodes)node.style.display=on?'':'none';};
  const warn=(node,on)=>node.parentNode.classList.toggle('warn',on);
  const originOf=v=>{
    try{return new URL(/^https?:\/\//i.test(v)?v:'http://'+v).origin;}
    catch(e){return v;}
  };
  const checkConnect=()=>{
    const c=cur.config,kept=c.tokenSet&&originOf(url.value.trim())===originOf(c.url);
    connect.disabled=!url.value.trim()||!(token.value.trim()||kept);
    token.placeholder=kept?t('oaKeep'):c.tokenSet?t('vcTokenAgain'):'';
  };
  function status(d,setUp){
    if(d.error)return[reason(d.error),' bad',fix(d.error)];
    if(!setUp)return[t('vcUnset'),'',t('vcUnsetH')];
    const last=d.lastError?t('vcLast')+' '+reason(d.lastError)+'. '+fix(d.lastError):'';
    if(UNLINKED.includes(d.state))return[t('mqbusy'),'',last];
    return[t('vc'+d.state),' good',last];
  }
  function paint(d){
    const first=!cur;cur=d;
    const c=d.config,target=c.assistant,off=target===OFF,ha=target===HA;
    const app=target.startsWith(APP)?target.slice(APP.length):'';
    if(first){url.value=c.url;dev.value=c.device;}
    const names=d.assistantApps,listed=app&&!names.includes(app)?[...names,app]:names;
    const appsSig=JSON.stringify(listed);
    if(appsSig!==apps){
      apps=appsSig;
      assist.replaceChildren(el('option',{value:OFF},t('mqoff')),el('option',{value:HA},t('vcAssistHa')),
        ...listed.map(n=>el('option',{value:APP+n},n)));
    }
    assist.value=target;
    const setUp=!ha||(!!c.url&&c.tokenSet),linked=!UNLINKED.includes(d.state);
    const[text,cls,help]=status(d,setUp);
    state.className='badge'+cls;
    state.replaceChildren(text);
    hint.replaceChildren(help);
    warn(hint,!d.error&&!!d.lastError);
    show([stateRow],!off||!!d.error);
    const hears=d.wakeWordAvailable&&!off&&setUp;
    const waiting=c.wakeWord&&!d.wakeListening&&(d.state==='ready'||!linked);
    wake.input.checked=c.wakeWord;
    const cutoff=typeof c.wakeCutoff==='number';
    if(cutoff)custom=false;
    sens.value=cutoff||custom?'custom':c.wakeSensitivity;
    if(cutoff&&document.activeElement!==cut)cut.value=c.wakeCutoff;
    const name=typeof d.wakeWordName==='string'?d.wakeWordName:'';
    wakeHint.replaceChildren(waiting?t('vcWakeWait'):t('vcWakeH').replace('{w}',name||'Hey AWTRIX'));
    warn(wakeHint,waiting);
    show([wakeRow],hears);
    const words=hears&&c.wakeWord&&!!name;
    show([wordRow],words);
    if(words){
      word.replaceChildren(name+(d.wakeWordUploaded?'':' · '+t('svBuiltinTag')));
      wordBack.style.display=d.wakeWordUploaded?'':'none';
      if(!wordAsked){wordAsked=true;api(WW,{timeout:4000}).then(r=>paintWord(r.data),()=>{});}
    }
    show([sensRow],hears&&c.wakeWord);
    show([cutRow],hears&&c.wakeWord&&sens.value==='custom');
    stop.input.checked=c.wakeInterrupts!==false;
    show([stopRow],ha&&hears&&c.wakeWord);
    early.input.checked=c.earlyAnswer!==false;
    show([earlyRow],ha&&setUp);
    report.input.checked=c.reportExchanges===true;
    show([reportRow],ha&&setUp);
    listen.input.checked=c.listenAfterAgent===true;
    show([listenRow],ha&&setUp);
    look.value=LOOK.includes(c.look)?c.look:'house';
    show([lookRow],ha&&setUp);
    confirm.value=CONFIRM.includes(c.confirm)?c.confirm:'speech';
    show([confirmRow],ha&&setUp);
    paintAreas(d);
    show([areasRow],ha&&setUp&&confirm.value==='areas');
    show([box],ha);
    const want=ha&&(!setUp||(!linked&&!!d.error))?true:linked?false:opened;
    if(want!==opened&&!box.contains(document.activeElement?.closest('input'))){opened=want;box.open=want;}
    show([clear],c.tokenSet);
    checkConnect();
    const speech=d.pipelines.filter(p=>p.stt_engine&&p.tts_engine).map(p=>[p.id,p.name||p.id]);
    const choices=c.pipeline&&!speech.some(([id])=>id===c.pipeline)?[...speech,[c.pipeline,c.pipeline]]:speech;
    const sig=JSON.stringify(choices);
    if(sig!==pipes){
      pipes=sig;
      pipe.replaceChildren(el('option',{value:''},t('vcPipeDef')),...choices.map(([id,name])=>el('option',{value:id},name)));
    }
    pipe.value=c.pipeline;
    show([pipeRow],speech.length>0);
    show([devRow],linked||!!c.device);
  }
  async function load(){paint((await api('/api/v1/voice',{timeout:4000})).data);}
  async function store(body){
    connect.disabled=true;
    try{
      await ownPageSend('/api/v1/voice','X-Awtrix-Voice','POST',body);
      if(body.token)token.value='';
      toast(t('saved'));
    }catch(e){
      toast(e.code==='validationFailed'&&STR['vcf'+e.field]?t('vcf'+e.field):e.message,false);
    }
    checkConnect();
    try{await load();}catch(e){}
  }
  url.addEventListener('input',checkConnect);
  token.addEventListener('input',checkConnect);
  connect.addEventListener('click',()=>{
    connect.focus();
    const body={url:originOf(url.value.trim())},secret=token.value.trim();
    url.value=body.url;
    if(secret)body.token=secret;
    store(body);
  });
  for(const field of[url,token])field.addEventListener('keydown',e=>{if(e.key==='Enter'&&!connect.disabled)connect.click();});
  const details=[stateRow,wakeRow,wordRow,sensRow,cutRow,stopRow,earlyRow,reportRow,listenRow,lookRow,confirmRow,areasRow,box];
  show(details,false);
  page.section('voice',t('vcSection'),t('vcSectionH'),[actionRow(t('vcAssist'),t('vcAssistH'),[assist]),...details]);
  poller(load,2000);
}
const SV='/api/v1/speech/voice';
function speechVoiceSection(page){
  const info=el('div',{class:'badge'});
  const fileIn=el('input',{type:'file',accept:'.atts',style:'display:none'});
  const up=el('button',null,t('svUpload'));up.addEventListener('click',()=>fileIn.click());
  const done=r=>{paint(r.data);toast(t('saved'));};
  const builtin=armable(el('button',{style:'display:none'},t('svBuiltin')),()=>req('DELETE',SV).then(done,toastErr));
  const line=el('input',{type:'text',placeholder:t('svLineP'),'aria-label':t('svLine')});
  const say=el('button',null,t('svSay'));
  say.addEventListener('click',()=>post('/api/v1/audio/play',{speech:line.value.trim()||t('svLineP')}).catch(toastErr));
  fileIn.addEventListener('change',async()=>{
    const f=fileIn.files[0];fileIn.value='';
    if(!f)return;
    const fd=new FormData();fd.append('voice',f,f.name);
    up.disabled=true;
    try{done(await api(SV,{method:'POST',body:fd,timeout:60000}));}catch(e){toastErr(e);}
    up.disabled=false;
  });
  function paint(d){
    info.className='badge'+(d.name?' good':' bad');
    info.replaceChildren(d.name?d.name+' · '+String(d.language).toUpperCase()+(d.uploaded?'':' · '+t('svBuiltinTag')):t('svNone'));
    builtin.style.display=d.uploaded?'':'none';
  }
  page.section('speechvoice',t('svSection'),t('svSectionH'),[
    actionRow(t('svActive'),null,[info,builtin]),
    actionRow(t('svPack'),t('svPackH'),[up,fileIn]),
    actionRow(t('svLine'),null,[line,say])]);
  api(SV,{timeout:4000}).then(r=>paint(r.data),()=>{});
}
const IPSTATE={off:'mqoff',waiting:'ipWait',connecting:'mqbusy',ready:'mqup'};
function brokerTrustRows(page){
  const cIn=el('input',{type:'file',accept:'.pem,.crt,.cer',multiple:''});
  cIn.addEventListener('change',async()=>{
    const x=await Promise.all([...cIn.files].map(f=>f.text()));cIn.value='';
    if(x.length)req('PUT','/api/v1/mqtt/tls/ca',{certificate:x.join('\n')}).then(done,toastErr);
  });
  const up=el('button',null,'Upload');up.addEventListener('click',()=>cIn.click());
  const done=r=>{paint(r.data);toast(t('saved'));};
  const load=async()=>paint((await api('/api/v1/mqtt/tls',{timeout:4000})).data);
  const fp=el('div',{class:'badge bad'}),ca=el('div',{class:'badge'});
  const cDel=armable(el('button',null,t('del')),()=>req('DELETE','/api/v1/mqtt/tls/ca').then(done,toastErr));
  let pending='';
  const trust=el('button',{class:'pri'},'Trust');
  trust.addEventListener('click',()=>req('PUT','/api/v1/system',{mqttTlsPin:pending}).then(()=>{toast(t('saved'));load();},toastErr));
  const mRow=actionRow('Broker certificate',
    'Not trusted. Compare the SHA-256 with your broker.',[fp,trust]);
  const cRow=actionRow('Broker CA',
    'Replaces public CAs and trusted certificates.',[ca,up,cDel,cIn]);
  function paint(d){
    pending=d.pending||'';
    mRow.style.display=pending?'':'none';
    fp.replaceChildren(pending);
    const bad=d.ca==='unusable';
    ca.className=bad?'badge bad':'badge';
    ca.replaceChildren(bad?'Unusable':d.ca==='uploaded'?'Uploaded':'Public CAs');
    cDel.style.display=bad||d.ca==='uploaded'?'':'none';
  }
  page.panel.querySelector('#sec-mqtt .rows')?.append(mRow,cRow);
  paint({});
  poller(load,5000);
}
function iphoneSection(page){
  const state=el('div',{class:'badge'});
  const sw=mkSwitch(false,()=>store({enabled:sw.input.checked}));
  let cur={};
  const load=async()=>paint((await api('/api/v1/iphone',{timeout:4000})).data);
  const store=body=>req('PUT','/api/v1/iphone',body).then(r=>paint(r.data),e=>{toastErr(e);load().catch(()=>{});});
  const forget=armable(el('button',{style:'display:none'},t('ipForget')),()=>
    req('DELETE','/api/v1/iphone/phone').then(r=>{paint(r.data);toast(t('ipForgot'));},toastErr));
  function paint(d){
    cur=d;
    const p=d.phone;
    sw.input.checked=!!d.enabled;
    state.className='badge'+(d.state==='ready'?' good':'');
    state.replaceChildren(t(IPSTATE[d.state]||'mqoff')+(p?' · '+(p.name||p.addr):''));
    forget.style.display=p?'':'none';
  }
  page.section('iphone','iPhone','',[
    actionRow(t('ipOn'),t('ipOnH'),[sw.node]),
    actionRow(t('mqStatus'),null,[state,forget])]);
  poller(load,()=>cur.state==='connecting'?2000:5000);
}
//linux:end
