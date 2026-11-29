/* Isolated portable OBS, actual native/browser sources and recorded output. */
const fs=require('fs'),path=require('path'),crypto=require('crypto');
const {spawn,execFileSync}=require('child_process');const WebSocket=require('ws');
const sleep=ms=>new Promise(r=>setTimeout(r,ms));
class Obs {
  constructor(url,password){this.url=url;this.password=password;this.pending=new Map();this.events=[];}
  async connect(){
    this.ws=new WebSocket(this.url,'obswebsocket.json');
    await new Promise((resolve,reject)=>{
      const timeout=setTimeout(()=>reject(Error('OBS handshake timed out')),10000);
      this.ws.on('error',reject);
      this.ws.on('message',raw=>{
        const m=JSON.parse(raw);
        if(m.op===0){const d={rpcVersion:1,eventSubscriptions:1|64|128|256|65536};
          if(m.d.authentication){const a=m.d.authentication;
            const secret=crypto.createHash('sha256').update(this.password+a.salt).digest('base64');
            d.authentication=crypto.createHash('sha256').update(secret+a.challenge).digest('base64');}
          this.ws.send(JSON.stringify({op:1,d}));
        }else if(m.op===2){clearTimeout(timeout);resolve();}
        else if(m.op===7){const p=this.pending.get(m.d.requestId);if(p){this.pending.delete(m.d.requestId);clearTimeout(p.timer);m.d.requestStatus.result?p.resolve(m.d.responseData||{}):p.reject(Error(JSON.stringify(m.d.requestStatus)));}}
        else if(m.op===5){this.events.push({time:Date.now(),...m.d});
          if(this.events.length>20000){this.events.splice(0,10000);this.historyLimited=true;}}
      });
    });
  }
  request(requestType,requestData={}){return new Promise((resolve,reject)=>{const requestId=crypto.randomUUID();const timer=setTimeout(()=>{this.pending.delete(requestId);reject(Error('OBS request timeout: '+requestType));},15000);this.pending.set(requestId,{resolve,reject,timer});this.ws.send(JSON.stringify({op:6,d:{requestId,requestType,requestData}}));});}
  close(){this.ws?.close();}
}
function setIni(text,section,key,value){
  const regex=new RegExp('(\\['+section+'\\]\\r?\\n)([\\s\\S]*?)(?=\\r?\\n\\[|$)');
  if(!regex.test(text))return text+'\n['+section+']\n'+key+'='+value+'\n';
  return text.replace(regex,(_,heading,body)=>heading+(new RegExp('^'+key+'=.*$','m').test(body)?body.replace(new RegExp('^'+key+'=.*$','m'),key+'='+value):body+'\n'+key+'='+value));
}
async function start(root,output,{paired=false,fps=30,requireNinjaPlugin=true,softwareWebGL=false}={}){
  root=path.resolve(root);fs.mkdirSync(output,{recursive:true});
  const config=path.join(root,'config/obs-studio'),configFile=path.join(config,'plugin_config/obs-websocket/config.json');
  // This helper only owns the disposable portable copy under the QA report.
  if(!root.includes(path.join('qa','reports')))throw Error('An isolated QA copy of OBS is required');
  const sentinel=path.join(config,'.sentinel');
  if(fs.existsSync(sentinel))for(const entry of fs.readdirSync(sentinel,{withFileTypes:true}))if(entry.isFile()&&entry.name.startsWith('run_'))fs.unlinkSync(path.join(sentinel,entry.name));
  const password=crypto.randomBytes(18).toString('hex'),port=4458;
  const configJson=JSON.parse(fs.readFileSync(configFile,'utf8').replace(/^\ufeff/,''));
  Object.assign(configJson,{server_enabled:true,auth_required:true,server_password:password,server_port:port,alerts_enabled:false});
  fs.writeFileSync(configFile,JSON.stringify(configJson));
  const profiles=path.join(config,'basic/profiles');const profile=fs.readdirSync(profiles).map(n=>path.join(profiles,n,'basic.ini')).find(p=>fs.existsSync(p));
  let ini=fs.readFileSync(profile,'utf8');
  for(const [s,k,v] of [['Video','BaseCX',1280],['Video','BaseCY',720],['Video','OutputCX',1280],['Video','OutputCY',720],
    ['Video','FPSType',0],['Video','FPSCommon',fps],
    ['Output','Mode','Simple'],['SimpleOutput','FilePath',output.replaceAll('\\','/')],['SimpleOutput','RecFormat2','mkv'],
    ['SimpleOutput','RecQuality','HQ'],['SimpleOutput','RecEncoder','x264'],['SimpleOutput','ABitrate',320],
    ['SimpleOutput','RecTracks',paired?3:1]])ini=setIni(ini,s,k,v);
  fs.writeFileSync(profile,ini);
  const profileName=ini.match(/^Name=(.*)$/m)?.[1]?.trim();
  if(!profileName)throw Error('Portable OBS profile has no name');
  // OBS 32 stores first-run state in user.ini; older versions use global.ini.
  for(const name of ['user.ini','global.ini']){
    const file=path.join(config,name);
    let settings=fs.existsSync(file)?fs.readFileSync(file,'utf8'):'';
    // FirstRun means the first-run wizard has already been offered.
    settings=setIni(settings,'General','FirstRun','true');
    settings=setIni(settings,'General','ConfirmOnExit','false');
    fs.writeFileSync(file,settings);
  }
  const exe=path.join(root,'bin/64bit/obs64.exe'),log=fs.createWriteStream(path.join(output,'obs-process.log'));
  const graphicsArgs = softwareWebGL ? ['--use-gl=angle', '--use-angle=d3d11-warp', '--enable-webgl', '--ignore-gpu-blocklist'] : [];
  const proc=spawn(exe,['--portable','--profile',profileName,'--disable-shutdown-check','--disable-updater',...graphicsArgs],{cwd:path.dirname(exe),windowsHide:true,stdio:['ignore','pipe','pipe']});
  proc.stdout.pipe(log);proc.stderr.pipe(log);const closed=new Promise(r=>proc.once('close',r));
  let client;
  try{
    // A freshly extracted OBS can spend tens of seconds loading/scanning its
    // modules before obs-websocket starts. Keep the wait bounded by wall time.
    const startupDeadline=Date.now()+90000;
    for(;;){try{client=new Obs('ws://127.0.0.1:'+port,password);await client.connect();break;}catch(e){client?.close();if(proc.exitCode!==null)throw Error('OBS exited '+proc.exitCode);if(Date.now()>=startupDeadline)throw e;await sleep(500);}}
    let version;
    const readyDeadline=Date.now()+60000;
    for(;;){try{version=await client.request('GetVersion');await client.request('GetSceneList');break;}catch(e){
      if(!String(e).includes('"code":207')||Date.now()>=readyDeadline)throw e;
      await sleep(250);
    }}
    await client.request('SetRecordDirectory',{recordDirectory:output});
    const modules=JSON.parse(execFileSync('powershell.exe',['-NoProfile','-Command',`(Get-Process -Id ${proc.pid}).Modules | Where-Object { $_.ModuleName -match 'obs-vdoninja|obs.dll|obs64|obs-browser' } | Select-Object ModuleName,FileName | ConvertTo-Json`],{encoding:'utf8',windowsHide:true}));
    const plugin=modules.find(m=>m.ModuleName==='obs-vdoninja.dll');
    if((requireNinjaPlugin&&!plugin)||(plugin&&!plugin.FileName.toLowerCase().startsWith(root.toLowerCase())))throw Error('Wrong OBS plugin module path');
    fs.writeFileSync(path.join(output,'obs-identity.json'),JSON.stringify({pid:proc.pid,exe,version,modules,pluginSha256:plugin?crypto.createHash('sha256').update(fs.readFileSync(plugin.FileName)).digest('hex'):null},null,2));
    // Silence unrelated global OBS inputs in this disposable profile. Monitoring
    // stays off so the receiver cannot feed back into publisher loopback audio.
    const inputs=await client.request('GetInputList');for(const input of inputs.inputs)await client.request('SetInputMute',{inputName:input.inputName,inputMuted:true}).catch(()=>{});
    return {client,proc,closed,log,root,output,paired};
  }catch(e){proc.kill();await closed;throw e;}
}
async function receive(obs,c,dir,url,seconds,source){
  const client=obs.client,scene='Quality-'+c.id,input=scene+'-receiver',r={case:c,seconds};
  const paired=obs.paired&&!c.direct,reference=input+'-reference';
  const viewer=new URL(url);const stream=viewer.searchParams.get('view');
  try{
    const existingScenes=await client.request('GetSceneList');
    if(existingScenes.scenes.some(s=>s.sceneName===scene))await client.request('RemoveScene',{sceneName:scene});
    await client.request('CreateScene',{sceneName:scene});await client.request('SetCurrentProgramScene',{sceneName:scene});
    // Retain actual viewer startup as well as steady playback in the recording.
    r.before=await client.request('GetStats');r.recordStart=Date.now();r.recordingIncludesInputStartup=true;
    await client.request('StartRecord');
    const recordDeadline=Date.now()+15000;
    while(!(await client.request('GetRecordStatus')).outputActive){
      if(Date.now()>=recordDeadline)throw Error('OBS recording did not become active');
      await sleep(250);
    }
    const settings=c.direct?{method:2,capture_cursor:false,capture_audio:!!c.processAudio}:c.external&&!c.obsBrowser?
      {input:url,is_local_file:false,restart_on_activate:true,close_when_inactive:true,reconnect_delay_sec:1,buffering_mb:1}:
      c.obsBrowser?{url:c.external?url+'?muted=false&controls=false':url+'&autostart&cleanoutput',width:1280,height:720,reroute_audio:true,shutdown:true}:
      {stream_id:stream,password:'false',room_id:'',use_native_receiver:true,enable_data_channel:true,auto_reconnect:true,width:1280,height:720};
    const created=await client.request('CreateInput',{sceneName:scene,inputName:input,inputKind:c.direct?'window_capture':c.obsBrowser?'browser_source':c.external?'ffmpeg_source':'vdoninja_source',inputSettings:settings,sceneItemEnabled:true});
    if(c.obsRenderDelayMs){
      if(!c.obsBrowser||c.obsRenderDelayMs<0||c.obsRenderDelayMs>500)throw Error('Invalid browser render-delay calibration');
      await client.request('CreateSourceFilter',{sourceName:input,filterName:'Measured browser sync',filterKind:'gpu_delay',filterSettings:{delay_ms:c.obsRenderDelayMs}});
      r.receiverFilters=await client.request('GetSourceFilterList',{sourceName:input});
    }
    if(c.direct){
      const items=await client.request('GetInputPropertiesListPropertyItems',{inputName:input,propertyName:'window'});
      const item=items.propertyItems.find(i=>i.itemName.includes('Game Capture Quality Source'));if(!item)throw Error('OBS cannot find calibration fixture');
      await client.request('SetInputSettings',{inputName:input,inputSettings:{window:item.itemValue,method:2,capture_cursor:false},overlay:true});
      await client.request('CreateInput',{sceneName:scene,inputName:input+'-audio',inputKind:'wasapi_output_capture',inputSettings:{device_id:'default'},sceneItemEnabled:true});
      await client.request('SetInputAudioMonitorType',{inputName:input+'-audio',monitorType:'OBS_MONITORING_TYPE_NONE'});
    }
    await client.request('SetSceneItemTransform',{sceneName:scene,sceneItemId:created.sceneItemId,sceneItemTransform:{positionX:paired?640:0,positionY:0,boundsType:'OBS_BOUNDS_SCALE_INNER',boundsWidth:paired?640:1280,boundsHeight:720}});
    if(paired){
      r.pairedReference={videoHalf:'left',audioStream:0,receiverVideoHalf:'right',receiverAudioStream:1};
      await client.request('SetInputAudioTracks',{inputName:input,inputAudioTracks:{'1':false,'2':true,'3':false,'4':false,'5':false,'6':false}});
      const ref=await client.request('CreateInput',{sceneName:scene,inputName:reference,inputKind:'window_capture',inputSettings:{method:2,capture_cursor:false,capture_audio:!!c.processAudio},sceneItemEnabled:true});
      const items=await client.request('GetInputPropertiesListPropertyItems',{inputName:reference,propertyName:'window'});
      const item=items.propertyItems.find(i=>i.itemName.includes('Game Capture Quality Source'));if(!item)throw Error('Missing simultaneous source reference');
      await client.request('SetInputSettings',{inputName:reference,inputSettings:{window:item.itemValue,method:2,capture_cursor:false},overlay:true});
      await client.request('SetSceneItemTransform',{sceneName:scene,sceneItemId:ref.sceneItemId,sceneItemTransform:{positionX:0,positionY:0,boundsType:'OBS_BOUNDS_SCALE_INNER',boundsWidth:640,boundsHeight:720}});
      const referenceAudio=c.processAudio?reference:reference+'-audio';
      if(!c.processAudio)await client.request('CreateInput',{sceneName:scene,inputName:referenceAudio,inputKind:'wasapi_output_capture',inputSettings:{device_id:'default'},sceneItemEnabled:true});
      await client.request('SetInputMute',{inputName:referenceAudio,inputMuted:false});
      await client.request('SetInputAudioMonitorType',{inputName:referenceAudio,monitorType:'OBS_MONITORING_TYPE_NONE'});
      await client.request('SetInputAudioTracks',{inputName:referenceAudio,inputAudioTracks:{'1':true,'2':false,'3':false,'4':false,'5':false,'6':false}});
    }
    if(!c.direct){await client.request('SetInputMute',{inputName:input,inputMuted:false});
    await client.request('SetInputAudioMonitorType',{inputName:input,monitorType:'OBS_MONITORING_TYPE_NONE'});}
    await sleep(16000);
    r.settings=await client.request('GetInputSettings',{inputName:input});
    console.log(c.id,'OBS recording',seconds+'s');await sleep(seconds*1000);
    r.recordStop=Date.now();const recording=await client.request('StopRecord');r.recording=recording.outputPath;
    // StopRecord can return while the muxer is still draining. Closing OBS then
    // opens its active-output confirmation instead of completing shutdown.
    const stopDeadline=Date.now()+30000;
    while((await client.request('GetRecordStatus')).outputActive){
      if(Date.now()>stopDeadline)throw Error('OBS recording did not stop');
      await sleep(100);
    }
    await client.request('SaveSourceScreenshot',{sourceName:scene,imageFormat:'png',imageFilePath:path.join(dir,'obs-output.png'),imageWidth:1280,imageHeight:720});
    r.after=await client.request('GetStats');
    r.source=await source.evaluate(()=>({epoch:quality.epoch,calibrations:quality.calibrations}));
    r.audioMeters=client.events.filter(e=>e.eventType==='InputVolumeMeters'&&e.time>=r.recordStart&&e.time<=r.recordStop).map(e=>({time:e.time,inputs:e.eventData.inputs.filter(i=>i.inputName===input)}));
    r.audioMeterHistoryLimited=!!client.historyLimited;
    r.ok=true;
  }catch(e){r.error=String(e);throw e;}
  finally{await client.request('RemoveInput',{inputName:input}).catch(()=>{});if(c.direct)await client.request('RemoveInput',{inputName:input+'-audio'}).catch(()=>{});if(paired)for(const name of [reference,reference+'-audio'])await client.request('RemoveInput',{inputName:name}).catch(()=>{});fs.writeFileSync(path.join(dir,'obs-receiver.json'),JSON.stringify(r,null,2));}
  return r;
}
async function stop(obs){
  const started=Date.now();
  obs.client.close();
  const python=path.resolve(__dirname,'../.cache/desktop-ui-python/Scripts/python.exe');
  execFileSync(python,['-c',`import win32gui,win32process,win32con; pid=${obs.proc.pid}\ndef visit(h,_):\n if win32process.GetWindowThreadProcessId(h)[1]==pid and win32gui.GetWindowText(h).startswith('OBS '): win32gui.PostMessage(h,win32con.WM_CLOSE,0,0)\nwin32gui.EnumWindows(visit,None)`],{windowsHide:true});
  await Promise.race([obs.closed,sleep(15000)]);const forced=obs.proc.exitCode===null;
  if(forced)obs.proc.kill();await obs.closed;
  const result={pid:obs.proc.pid,forced,exitCode:obs.proc.exitCode,elapsedMs:Date.now()-started};
  fs.writeFileSync(path.join(obs.output,'shutdown.json'),JSON.stringify(result,null,2));
  if(forced||result.exitCode!==0)throw Error('OBS did not shut down cleanly: '+JSON.stringify(result));
}
module.exports={start,receive,stop,Obs};
