#include "web_server.h"
#include "mlb_teams.h"
#include "mlb_api.h"
#include "wifi_portal.h"
#include "ota_manager.h"
#include "animations.h"
#include "imu_driver.h"
#include "display/display_driver.h"
#include "ui/scorebug_ui.h"
#include "events.h"

#include <Arduino.h>
#include <WebServer.h>
#include <WiFi.h>
#include <Update.h>
#include <ArduinoJson.h>
#include "esp_heap_caps.h"
#include "esp_task_wdt.h"

#ifndef FW_VERSION
#define FW_VERSION "1.0.0"
#endif

static WebServer s_server(80);
static DeviceConfig* s_cfg = nullptr;
static ModeChangeCallback s_mode_cb = nullptr;
static ConfigChangedCallback s_cfg_cb = nullptr;
static AnimTriggerCallback s_anim_cb = nullptr;
static AnimDemoToggleCallback s_demo_cb = nullptr;
static DisplayMode s_cur_mode = MODE_AUTO;
static ScreenState s_cur_state = STATE_BOOT;
static char s_poll_detail[96] = "Initializing";
static char s_err_code[16] = "";
static bool s_upload_ok = false;

static const char kControlHtml[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>MLB Scorebug</title>
<style>
*{box-sizing:border-box;margin:0;padding:0}
body{background:#000;color:#fff;font-family:-apple-system,BlinkMacSystemFont,'Inter',system-ui,sans-serif;padding:20px;max-width:720px;margin:0 auto;line-height:1.45}
h1{font-size:20px;font-weight:700;letter-spacing:.06em;text-transform:uppercase}
.sub{color:#71717a;font-size:13px;margin-top:4px;margin-bottom:20px}
.card{border-top:1px solid #1f1f23;padding:18px 0}
.lbl{font-size:11px;font-weight:600;letter-spacing:.1em;color:#71717a;text-transform:uppercase;margin-bottom:10px}
.sublbl{font-size:11px;font-weight:600;letter-spacing:.08em;color:#52525b;text-transform:uppercase;margin:12px 0 8px}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(150px,1fr));gap:8px}
button,.btn{background:#141416;color:#fff;border:1px solid #27272a;padding:10px 12px;font-size:13px;font-weight:600;cursor:pointer;text-align:left;transition:background .12s}
button:hover{background:#27272a}
button.active{background:#fff;color:#000;border-color:#fff}
button.primary{background:#fff;color:#000;border-color:#fff;text-align:center}
button.warn{background:#141416;color:#f59e0b;border-color:#3f3f46;text-align:center}
button.demo-on{background:#f59e0b;color:#000;border-color:#f59e0b;text-align:center}
input,select{width:100%;background:#141416;color:#fff;border:1px solid #27272a;padding:10px;font-size:14px;margin-bottom:10px}
.row{display:flex;gap:10px;align-items:center}
.row>*{flex:1}
.stat{display:flex;justify-content:space-between;font-size:13px;padding:4px 0;color:#a1a1aa}
.stat b{color:#fff;font-weight:600}
.pill{display:inline-block;padding:2px 8px;background:#141416;color:#f59e0b;font-size:11px;font-weight:600;margin-left:8px}
.swatch{display:inline-block;width:10px;height:10px;vertical-align:middle;margin-right:6px}
#toast{position:fixed;bottom:16px;right:16px;background:#fff;color:#000;padding:10px 16px;font-size:13px;font-weight:600;display:none;z-index:99}
</style>
</head>
<body>
<h1>MLB Scorebug <span id="fw" class="pill">v1.0.0</span></h1>
<div class="sub" id="subtitle">Loading device status...</div>

<div class="card" id="modeCard">
  <div class="lbl">Display Mode &amp; Live Preview</div>
  <div class="grid" id="modeGrid"></div>
</div>

<div class="card" id="animCard">
  <div class="row" style="margin-bottom:12px">
    <div class="lbl" style="margin:0">Animation Test Bench</div>
    <label style="flex:0 0 auto;font-size:13px;color:#e4e4e7;cursor:pointer">
      <input type="checkbox" id="anim_en" style="width:auto;margin-right:6px" onchange="toggleAnimEnabled(this.checked)">Enable Animations
    </label>
  </div>
  <div class="row" style="margin-bottom:8px">
    <button id="demoBtn" class="warn" onclick="toggleDemo()">Start Animation Demo Reel</button>
    <button style="flex:0 0 140px;text-align:center" onclick="cancelAnim()">Stop / Clear</button>
  </div>
  <div style="font-size:12px;color:#71717a;margin-bottom:10px">Live durations: 20s HR/Run/Triple Play · 3m Win/Walk-Off (Demo Reel uses fast 5s preview pacing; Stop/Clear interrupts anytime)</div>
  <div class="sublbl">Full-Screen Takeovers (Tracked Team)</div>
  <div class="grid" id="animHeroGrid"></div>
  <div class="sublbl">Contextual Plays (Tracked Team)</div>
  <div class="grid" id="animTeamGrid"></div>
  <div class="sublbl">Opponent &amp; Neutral</div>
  <div class="grid" id="animOppGrid"></div>
</div>

<div class="card">
  <div class="lbl">Team &amp; Timezone (Instant Theme Switch)</div>
  <div class="row" style="margin-bottom:8px">
    <button onclick="quickTeam(147)"><span class="swatch" style="background:#fff"></span>NYY · Yankees</button>
    <button onclick="quickTeam(137)"><span class="swatch" style="background:#fd5a1e"></span>SFG · Giants</button>
  </div>
  <select id="team_id"></select>
  <select id="tz_preset" onchange="if(this.value)document.getElementById('tz_posix').value=this.value">
    <option value="">Timezone Quick Presets...</option>
    <option value="PST8PDT,M3.2.0,M11.1.0">Pacific Time (PT)</option>
    <option value="MST7MDT,M3.2.0,M11.1.0">Mountain Time (MT)</option>
    <option value="CST6CDT,M3.2.0,M11.1.0">Central Time (CT)</option>
    <option value="EST5EDT,M3.2.0,M11.1.0">Eastern Time (ET)</option>
    <option value="MST7">Arizona (MST, no DST)</option>
  </select>
  <input id="tz_posix" placeholder="POSIX TZ (e.g. PST8PDT,M3.2.0,M11.1.0)">
  <input id="device_name" placeholder="mDNS hostname (e.g. yankees-scorebug)">
</div>

<div class="card">
  <div class="lbl">Display Brightness &amp; Night Dim</div>
  <div class="row" style="margin-bottom:10px">
    <span style="flex:0 0 95px;font-size:13px;color:#a1a1aa">Day: <b id="brVal">85</b>%</span>
    <input type="range" id="brightness" min="5" max="100" value="85" style="margin:0" oninput="document.getElementById('brVal').textContent=this.value;liveBrightness(this.value)">
  </div>
  <div class="row" style="margin-bottom:10px">
    <label style="font-size:13px;color:#a1a1aa"><input type="checkbox" id="night_dim" style="width:auto;margin-right:6px">Auto-Dim / Off at Night</label>
  </div>
  <div class="row">
    <div><div class="lbl">Night Start</div><input type="time" id="night_start" value="23:30"></div>
    <div><div class="lbl">Night End</div><input type="time" id="night_end" value="06:30"></div>
    <div><div class="lbl">Night %</div><input type="number" id="night_br" min="0" max="50" value="0"></div>
  </div>
  <div style="font-size:12px;color:#71717a;margin-top:2px">Night dim automatically pauses during live games (+ 20 min after Final). Double-tap unit to wake for 60s.</div>
</div>

<div class="card">
  <div class="lbl">Anti-Spoiler Broadcast Delay &amp; Smart Modes</div>
  <div class="row" style="margin-bottom:8px">
    <span style="flex:0 0 120px;font-size:13px;color:#a1a1aa">Delay: <b id="dlyVal">0s (Live)</b></span>
    <input type="range" id="stream_delay" min="0" max="90" step="5" value="0" style="margin:0" oninput="updateDelayLabel(this.value)">
  </div>
  <div class="row" style="margin-bottom:14px">
    <button style="text-align:center" onclick="setDelayPreset(0)">Cable / Live (0s)</button>
    <button style="text-align:center" onclick="setDelayPreset(35)">Streaming (35s)</button>
    <button style="text-align:center" onclick="setDelayPreset(55)">Delayed (55s)</button>
  </div>
  <div style="display:flex;flex-direction:column;gap:8px;font-size:13px;color:#e4e4e7">
    <label style="cursor:pointer"><input type="checkbox" id="ps_follow" style="width:auto;margin:0 8px 0 0">Postseason Auto-Follow (follow October games when your team isn't playing)</label>
    <label style="cursor:pointer"><input type="checkbox" id="os_clock" style="width:auto;margin:0 8px 0 0">Off-Season Desk Clock (switches to Spring Training countdown &le; 30 days out)</label>
    <label style="cursor:pointer"><input type="checkbox" id="imu_flip" style="width:auto;margin:0 8px 0 0">Auto-180&deg; Orientation Flip (QMI8658 IMU)</label>
  </div>
</div>

<div class="card">
  <div class="lbl">Wi-Fi &amp; Remote OTA</div>
  <input id="ssid" placeholder="Wi-Fi Network Name (SSID)" autocomplete="off" autocorrect="off" autocapitalize="none" spellcheck="false">
  <div class="row" style="margin-bottom:10px">
    <input id="pass" type="password" placeholder="Wi-Fi Password (leave blank to keep current)" style="margin:0" autocomplete="off" autocorrect="off" autocapitalize="none" spellcheck="false">
    <button type="button" style="flex:0 0 72px;text-align:center" onclick="toggleCtrlPw(this)">Show</button>
  </div>
  <div class="row">
    <input id="ota_url" placeholder="OTA Manifest Base URL (optional)">
    <select id="ota_channel" style="flex:0 0 130px"><option value="beta">beta</option><option value="stable">stable</option></select>
  </div>
  <button class="primary" style="width:100%" onclick="saveSettings()">Save Settings</button>
</div>

<div class="card" id="otaCard">
  <div class="lbl">Firmware Updates</div>
  <div class="row" style="margin-bottom:10px">
    <button class="warn" onclick="checkOta()">Check for OTA Update Now</button>
    <button style="text-align:center" onclick="rebootDev()">Reboot Device</button>
  </div>
  <form id="otaForm" method="POST" action="/api/ota/upload" enctype="multipart/form-data" class="row">
    <input type="file" name="firmware" accept=".bin" style="margin:0;font-size:12px">
    <button type="submit" style="flex:0 0 150px;text-align:center">Upload .bin</button>
  </form>
</div>

<div class="card">
  <div class="lbl">Diagnostics</div>
  <div id="diag"></div>
</div>

<div style="border-top:1px solid #1f1f23;padding:16px 0 8px;font-size:12px;color:#52525b;display:flex;justify-content:space-between;flex-wrap:wrap;gap:8px">
  <span>MLB Scorebug <span id="footFw">v1.0.0</span></span>
  <a href="/setup" style="color:#71717a;text-decoration:none">Guided Setup Wizard</a>
  <a href="https://github.com/TheOtherLawnchair/mlbscorebug" target="_blank" rel="noopener" style="color:#71717a;text-decoration:none">github.com/TheOtherLawnchair/mlbscorebug</a>
</div>

<div id="toast"></div>
<script>
const MODES=[
  ['AUTO','AUTO (Live API)'],
  ['PREVIEW_LIVE','Live Inning'],
  ['PREVIEW_BETWEEN','Between Innings'],
  ['PREVIEW_PREGAME','Pre-Game (Reg)'],
  ['PREVIEW_ST_PREGAME','Pre-Game (ST)'],
  ['PREVIEW_POSTGAME_WIN','Post-Game (Reg)'],
  ['PREVIEW_ST_POSTGAME','Post-Game (ST)'],
  ['PREVIEW_OFFDAY','Off-Day Standings'],
  ['PREVIEW_ST_OFFDAY','ST Off-Day'],
  ['PREVIEW_OFFSEASON','Off-Season Hero'],
  ['PREVIEW_OFFSEASON_CLOCK','Off-Season Clock'],
  ['PREVIEW_CYCLE','Auto-Cycle (10s)']
];
const ANIM_HERO=[
  ['walk_off',0,'Walk-Off (3m)'],
  ['grand_slam',0,'Grand Slam (20s)'],
  ['home_run',3,'Home Run (3-Run · 20s)'],
  ['home_run',2,'Home Run (2-Run · 20s)'],
  ['home_run',1,'Home Run (Solo · 20s)'],
  ['team_run',1,'Run Scored (20s)'],
  ['game_win',0,'Game Win (3m)'],
  ['triple_play',0,'Triple Play (20s)']
];
const ANIM_TEAM=[
  ['team_k',0,'Strikeout (K)'],
  ['team_k_looking',0,'Strikeout (Looking ꓘ)'],
  ['team_dp',0,'Double Play'],
  ['team_sb',0,'Stolen Base'],
  ['team_cs_def',0,'Caught Stealing (Def)'],
  ['team_xbh',2,'Extra-Base Hit (2B)'],
  ['team_xbh',3,'Extra-Base Hit (3B)']
];
const ANIM_OPP=[
  ['opp_hr',0,'Opponent HR'],
  ['opp_run',0,'Opponent Run'],
  ['opp_k',0,'Opponent Strikeout'],
  ['game_loss',0,'Game Loss'],
  ['pitching_change',0,'Pitching Change'],
  ['challenge',0,'Challenge / Review']
];
let demoActive=false;
function toast(m){const t=document.getElementById('toast');t.textContent=m;t.style.display='block';setTimeout(()=>t.style.display='none',2600);}
function minsToHHMM(m){return String(Math.floor(m/60)).padStart(2,'0')+':'+String(m%60).padStart(2,'0');}
function hhmmToMins(s){const p=s.split(':');return (+p[0]||0)*60+(+p[1]||0);}
function renderAnimGrids(){
  const fill=(id,list)=>{
    const el=document.getElementById(id); el.innerHTML='';
    list.forEach(([ev,v,lbl])=>{
      const b=document.createElement('button'); b.textContent=lbl;
      b.onclick=()=>triggerAnim(ev,v,lbl); el.appendChild(b);
    });
  };
  fill('animHeroGrid',ANIM_HERO);
  fill('animTeamGrid',ANIM_TEAM);
  fill('animOppGrid',ANIM_OPP);
}
async function triggerAnim(ev,v,lbl){
  await fetch('/api/anim/trigger?event='+encodeURIComponent(ev)+'&v='+v,{method:'POST'});
  toast('Playing: '+lbl);
}
async function toggleDemo(){
  demoActive=!demoActive;
  await fetch('/api/anim/demo?active='+(demoActive?'1':'0'),{method:'POST'});
  updateDemoBtn();
  toast(demoActive?'Demo Reel Started':'Demo Reel Stopped');
}
async function cancelAnim(){
  demoActive=false; updateDemoBtn();
  await fetch('/api/anim/cancel',{method:'POST'});
  toast('Animations cleared');
}
function updateDemoBtn(){
  const b=document.getElementById('demoBtn');
  b.textContent=demoActive?'Stop Animation Demo Reel':'Start Animation Demo Reel';
  b.className=demoActive?'demo-on':'warn';
}
async function toggleAnimEnabled(en){
  await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({animations_enabled:en})});
  toast('Animations: '+(en?'ON':'OFF'));
}
async function loadStatus(){
  const r=await fetch('/api/status'); const d=await r.json();
  document.getElementById('fw').textContent='v'+d.fw_version;
  const ffw=document.getElementById('footFw'); if(ffw) ffw.textContent='v'+d.fw_version;
  document.getElementById('subtitle').textContent=(d.ap_mode?'SETUP MODE · 192.168.4.1':d.device_name+'.local · '+d.ip)+' · State: '+d.state+' · Theme: '+d.win_headline;
  const mg=document.getElementById('modeGrid'); mg.innerHTML='';
  MODES.forEach(([k,lbl])=>{
    const b=document.createElement('button'); b.textContent=lbl;
    if(d.mode===k) b.className='active';
    b.onclick=()=>setMode(k); mg.appendChild(b);
  });
  document.getElementById('anim_en').checked=d.animations_enabled;
  demoActive=!!d.demo_active; updateDemoBtn();
  const sel=document.getElementById('team_id');
  if(sel.options.length===0 && d.teams){
    d.teams.forEach(t=>{const o=document.createElement('option');o.value=t.id;o.textContent=t.tri+' — '+t.name;sel.appendChild(o);});
  }
  sel.value=String(d.team_id);
  document.getElementById('tz_posix').value=d.tz_posix;
  document.getElementById('device_name').value=d.device_name;
  document.getElementById('brightness').value=d.brightness;
  document.getElementById('brVal').textContent=d.brightness;
  document.getElementById('night_dim').checked=d.night_dim_enabled;
  document.getElementById('night_start').value=minsToHHMM(d.night_start_min);
  document.getElementById('night_end').value=minsToHHMM(d.night_end_min);
  document.getElementById('night_br').value=d.night_brightness;
  document.getElementById('stream_delay').value=d.stream_delay_sec||0;
  updateDelayLabel(d.stream_delay_sec||0);
  document.getElementById('ps_follow').checked=d.postseason_auto_follow!==false;
  document.getElementById('os_clock').checked=d.offseason_clock_enabled!==false;
  document.getElementById('imu_flip').checked=d.imu_auto_flip!==false;
  document.getElementById('ssid').value=d.wifi_ssid;
  document.getElementById('ota_url').value=d.ota_manifest_base_url;
  document.getElementById('ota_channel').value=d.ota_channel;
  document.getElementById('diag').innerHTML=
    `<div class="stat"><span>Local Time</span><b>${d.local_time}</b></div>`+
    `<div class="stat"><span>Free Heap / PSRAM</span><b>${d.free_heap_kb} KB / ${d.free_psram_kb} KB</b></div>`+
    `<div class="stat"><span>Wi-Fi RSSI / Uptime</span><b>${d.rssi} dBm / ${d.uptime_s}s</b></div>`+
    `<div class="stat"><span>IMU / Orientation</span><b>${d.imu_present?(d.imu_flipped?'Flipped 180°':'Normal'):'Not detected'}</b></div>`+
    `<div class="stat"><span>Stream Delay / Postseason</span><b>${d.stream_delay_sec||0}s / ${d.postseason_auto_follow?'ON':'OFF'}</b></div>`+
    `<div class="stat"><span>Active Animation</span><b>${d.active_anim} (Demo: ${d.demo_active?'ON':'OFF'})</b></div>`+
    `<div class="stat"><span>OTA Status / Partition</span><b>${d.ota_status} · ${d.partition||'app0'} (${d.rollback_ok?'Verified':'Pending'})</b></div>`+
    `<div class="stat"><span>Last Poll / Health</span><b>${d.poll_detail}${d.error_code?' · '+d.error_code:''}</b></div>`;
}
function updateDelayLabel(v){v=+v||0;document.getElementById('dlyVal').textContent=v===0?'0s (Live)':v+'s';}
function setDelayPreset(v){document.getElementById('stream_delay').value=v;updateDelayLabel(v);}
async function setMode(m){await fetch('/api/mode?set='+encodeURIComponent(m),{method:'POST'});toast('Mode: '+m);loadStatus();}
function quickTeam(id){document.getElementById('team_id').value=String(id);saveSettings();}
let brTimer=null;
function liveBrightness(v){clearTimeout(brTimer);brTimer=setTimeout(()=>fetch('/api/brightness?val='+v,{method:'POST'}),120);}
async function saveSettings(){
  const body={
    team_id:+document.getElementById('team_id').value,
    tz_posix:document.getElementById('tz_posix').value.trim(),
    device_name:document.getElementById('device_name').value.trim(),
    brightness:+document.getElementById('brightness').value,
    night_dim_enabled:document.getElementById('night_dim').checked,
    night_start_min:hhmmToMins(document.getElementById('night_start').value),
    night_end_min:hhmmToMins(document.getElementById('night_end').value),
    night_brightness:+document.getElementById('night_br').value,
    animations_enabled:document.getElementById('anim_en').checked,
    stream_delay_sec:+document.getElementById('stream_delay').value,
    postseason_auto_follow:document.getElementById('ps_follow').checked,
    offseason_clock_enabled:document.getElementById('os_clock').checked,
    imu_auto_flip:document.getElementById('imu_flip').checked,
    wifi_ssid:document.getElementById('ssid').value.trim(),
    wifi_pass:document.getElementById('pass').value,
    ota_manifest_base_url:document.getElementById('ota_url').value.trim(),
    ota_channel:document.getElementById('ota_channel').value
  };
  const r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});
  const d=await r.json(); toast(d.message||'Saved');
  if(!d.rebooting) loadStatus();
}
function toggleCtrlPw(btn){const p=document.getElementById('pass');const show=p.type==='password';p.type=show?'text':'password';btn.textContent=show?'Hide':'Show';}
async function checkOta(){await fetch('/api/ota/check',{method:'POST'});toast('OTA check queued');setTimeout(loadStatus,3000);}
async function rebootDev(){await fetch('/api/reboot',{method:'POST'});toast('Rebooting...');}
renderAnimGrids();
loadStatus();
</script>
</body></html>)HTML";

static const char kSetupHtml[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>MLB Scorebug — Setup</title>
<style>
*{box-sizing:border-box;margin:0;padding:0}
body{background:#000;color:#fff;font-family:-apple-system,BlinkMacSystemFont,'Inter',system-ui,sans-serif;padding:24px 18px 40px;max-width:640px;margin:0 auto;line-height:1.45;-webkit-font-smoothing:antialiased}
.kicker{font-size:11px;font-weight:600;letter-spacing:.12em;color:#71717a;text-transform:uppercase;margin-bottom:6px}
h1{font-size:26px;font-weight:700;letter-spacing:-.02em;margin-bottom:6px}
.sub{color:#a1a1aa;font-size:14px;margin-bottom:20px}
.status-pill{display:none;align-items:center;gap:8px;background:#141416;border:1px solid #1f1f23;padding:10px 12px;font-size:13px;color:#e4e4e7;margin-bottom:20px}
.dot{width:8px;height:8px;background:#22c55e;flex:0 0 8px}
.section{border-top:1px solid #1f1f23;padding:20px 0}
.sec-head{display:flex;justify-content:space-between;align-items:baseline;margin-bottom:12px}
.lbl{font-size:11px;font-weight:600;letter-spacing:.1em;color:#71717a;text-transform:uppercase}
.tag{font-size:11px;color:#71717a}
.flbl{display:block;font-size:12px;font-weight:600;color:#d4d4d8;margin-bottom:6px}
input{width:100%;background:#141416;color:#fff;border:1px solid #27272a;padding:12px;font-size:16px;margin-bottom:12px;border-radius:0;-webkit-appearance:none}
input:focus{outline:none;border-color:#fff}
.pw-row{display:flex;gap:8px;margin-bottom:8px}
.pw-row input{margin:0;flex:1}
.pw-btn{background:#141416;color:#d4d4d8;border:1px solid #27272a;padding:0 14px;font-size:13px;font-weight:600;cursor:pointer;flex:0 0 auto}
.pw-btn:hover{border-color:#52525b;color:#fff}
.hint{font-size:12px;color:#71717a;margin-top:2px}
.warn-box{display:none;background:#141416;border:1px solid #3f3f46;border-left:3px solid #f59e0b;padding:10px 12px;font-size:13px;color:#e4e4e7;margin-bottom:14px}
.err{font-size:13px;color:#f59e0b;margin-top:8px;min-height:18px}
.sel-bar{position:relative;background:#141416;border:1px solid #27272a;padding:11px 12px 11px 16px;margin-bottom:12px;display:flex;justify-content:space-between;align-items:center;gap:10px}
.sel-bar .tbar{width:4px}
.sel-meta{font-size:11px;font-weight:600;letter-spacing:.08em;color:#71717a;text-transform:uppercase}
.sel-val{font-size:15px;font-weight:700;color:#fff;margin-top:1px}
.div-title{font-size:11px;font-weight:600;letter-spacing:.1em;color:#52525b;text-transform:uppercase;margin:14px 0 8px}
.div-title:first-child{margin-top:0}
.team-scroll{max-height:260px;overflow-y:auto;-webkit-overflow-scrolling:touch;border:1px solid #1f1f23;background:#09090b;padding:10px}
.team-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(130px,1fr));gap:8px}
.tbtn{position:relative;background:#141416;color:#fff;border:1px solid #1f1f23;padding:10px 10px 10px 14px;text-align:left;cursor:pointer;transition:border-color .12s,background .12s}
.tbtn:hover{border-color:#52525b}
.tbtn.sel{background:#18181b;border-color:#fff}
.tbar{position:absolute;left:0;top:0;bottom:0;width:4px}
.ttri{font-size:15px;font-weight:700;letter-spacing:.04em}
.tname{font-size:11px;color:#a1a1aa;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;margin-top:2px}
.tz-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(120px,1fr));gap:8px;margin-bottom:10px}
.tzbtn{background:#141416;color:#d4d4d8;border:1px solid #1f1f23;padding:11px 10px;font-size:13px;font-weight:600;cursor:pointer;text-align:center}
.tzbtn:hover{border-color:#52525b;color:#fff}
.tzbtn.sel{background:#fff;color:#000;border-color:#fff}
details{margin-top:14px;border-top:1px solid #1f1f23;padding-top:12px}
summary{font-size:12px;font-weight:600;color:#71717a;cursor:pointer;list-style:none}
summary::-webkit-details-marker{display:none}
summary::after{content:' +';color:#52525b}
details[open] summary::after{content:' −'}
.adv-body{margin-top:12px}
.cta{width:100%;background:#fff;color:#000;border:1px solid #fff;padding:15px 16px;font-size:15px;font-weight:700;letter-spacing:.01em;cursor:pointer;margin-top:18px}
.cta:disabled{opacity:.5;cursor:wait}
.done-card{display:none;position:relative;background:#141416;border:1px solid #27272a;padding:24px 20px 24px 24px;margin-top:8px}
.done-card h2{font-size:22px;font-weight:700;letter-spacing:-.01em;margin:6px 0 10px}
.done-card p{font-size:14px;color:#a1a1aa;margin-bottom:14px}
.done-tip{border-top:1px solid #27272a;padding-top:12px;font-size:13px;color:#d4d4d8}
.foot{border-top:1px solid #1f1f23;margin-top:24px;padding-top:14px;font-size:12px;color:#52525b;display:flex;justify-content:space-between;flex-wrap:wrap;gap:8px}
.foot a{color:#71717a;text-decoration:none}
</style>
</head>
<body>
<div class="kicker" id="kicker">MLB Scorebug · Setup</div>
<h1 id="title">Set Up Your Scorebug</h1>
<p class="sub" id="subtitle">Enter your home Wi-Fi, pick your team, and launch in one step.</p>

<div id="staPill" class="status-pill"><span class="dot"></span><span id="staText">Connected to Wi-Fi</span></div>

<div id="formWrap">
  <div class="section" id="wifiSec">
    <div class="sec-head"><div class="lbl" id="wifiLbl">1. Home Wi-Fi</div><span class="tag">2.4 GHz</span></div>
    <div id="retryWarn" class="warn-box"></div>
    <label class="flbl" for="ssid">Wi-Fi Network Name (SSID)</label>
    <input id="ssid" placeholder="Enter your home Wi-Fi name" autocomplete="off" autocorrect="off" autocapitalize="none" spellcheck="false">
    <label class="flbl" for="pass">Wi-Fi Password</label>
    <div class="pw-row">
      <input id="pass" type="password" placeholder="Enter Wi-Fi password" autocomplete="off" autocorrect="off" autocapitalize="none" spellcheck="false">
      <button type="button" class="pw-btn" onclick="togglePw(this)">Show</button>
    </div>
    <div class="hint" id="pwHint">Case-sensitive. Leave blank only for an open network.</div>
    <div class="err" id="wifiErr"></div>
  </div>

  <div class="section">
    <div class="sec-head"><div class="lbl" id="teamLbl">2. Favorite MLB Team</div><span class="tag">30 Clubs</span></div>
    <div class="sel-bar">
      <span class="tbar" id="selBar" style="background:#fff"></span>
      <div>
        <div class="sel-meta">Selected Team</div>
        <div class="sel-val" id="selVal">Loading...</div>
      </div>
    </div>
    <input id="filter" placeholder="Search team (e.g. Yankees, Giants, Dodgers, NYY)..." oninput="renderTeams()">
    <div id="teamWrap" class="team-scroll" style="color:#71717a;font-size:13px">Loading teams...</div>
  </div>

  <div class="section">
    <div class="sec-head"><div class="lbl" id="tzLbl">3. Timezone</div><span class="tag" id="tzTag"></span></div>
    <div class="tz-grid" id="tzGrid"></div>
    <input id="tzPosix" placeholder="POSIX TZ (e.g. EST5EDT,M3.2.0,M11.1.0)" style="display:none;margin-top:4px" autocomplete="off" autocorrect="off" autocapitalize="none" spellcheck="false">
    <details>
      <summary>Optional: Local Device Name (.local)</summary>
      <div class="adv-body">
        <label class="flbl" for="devName">mDNS Hostname</label>
        <input id="devName" placeholder="scorebug" autocomplete="off" autocorrect="off" autocapitalize="none" spellcheck="false">
        <div class="hint">Used to open settings later at http://&lt;name&gt;.local</div>
      </div>
    </details>
    <button id="saveBtn" class="cta" type="button" onclick="launch()">Connect &amp; Launch Scorebug</button>
    <div class="err" id="msg"></div>
  </div>
</div>

<div id="doneCard" class="done-card">
  <span class="tbar" id="doneBar" style="background:#fff"></span>
  <div class="kicker" id="doneKicker">All Set</div>
  <h2 id="doneTitle">Connecting...</h2>
  <p id="doneBody"></p>
  <div class="done-tip" id="doneTip"></div>
</div>

<div class="foot">
  <span>MLB Scorebug <span id="fw">v1.0.0</span></span>
  <a href="/?full=1">Control Panel</a>
  <a href="https://github.com/TheOtherLawnchair/mlbscorebug" target="_blank" rel="noopener">github.com/TheOtherLawnchair/mlbscorebug</a>
</div>

<script>
const DIV_ORDER=['AL EAST','AL CENTRAL','AL WEST','NL EAST','NL CENTRAL','NL WEST'];
const TZ_OPTS=[
  ['Pacific (PT)','PST8PDT,M3.2.0,M11.1.0'],
  ['Mountain (MT)','MST7MDT,M3.2.0,M11.1.0'],
  ['Central (CT)','CST6CDT,M3.2.0,M11.1.0'],
  ['Eastern (ET)','EST5EDT,M3.2.0,M11.1.0'],
  ['Arizona (MST)','MST7'],
  ['Custom...','__custom']
];
let apMode=true, allTeams=[], selectedTeam=147, selectedTz='PST8PDT,M3.2.0,M11.1.0';

function togglePw(btn){
  const p=document.getElementById('pass');
  const show=p.type==='password';
  p.type=show?'text':'password';
  btn.textContent=show?'Hide':'Show';
}

function detectBrowserTz(){
  try{
    const iana=Intl.DateTimeFormat().resolvedOptions().timeZone||'';
    if(/Phoenix/.test(iana)) return 'MST7';
    if(/Los_Angeles|Vancouver|Tijuana/.test(iana)) return 'PST8PDT,M3.2.0,M11.1.0';
    if(/Denver|Boise|Edmonton|Salt_Lake/.test(iana)) return 'MST7MDT,M3.2.0,M11.1.0';
    if(/Chicago|Winnipeg|Mexico_City/.test(iana)) return 'CST6CDT,M3.2.0,M11.1.0';
    if(/New_York|Toronto|Detroit|Indiana|Kentucky/.test(iana)) return 'EST5EDT,M3.2.0,M11.1.0';
  }catch(e){}
  return '';
}

function curTeam(){
  return allTeams.find(t=>t.id===selectedTeam)||{id:selectedTeam,tri:'MLB',name:'MLB Team',accent:'#ffffff'};
}

function updateSelectedUi(){
  const t=curTeam();
  document.getElementById('selBar').style.background=t.accent||'#fff';
  document.getElementById('selVal').textContent=t.tri+' · '+t.name;
  const btn=document.getElementById('saveBtn');
  if(!btn.disabled){
    btn.textContent=(apMode?'Connect & Launch ':'Save & Launch ')+t.tri;
  }
}

function renderTz(){
  const g=document.getElementById('tzGrid'); g.innerHTML='';
  const isPreset=TZ_OPTS.some(o=>o[1]===selectedTz && o[1]!=='__custom');
  TZ_OPTS.forEach(([lbl,val])=>{
    const b=document.createElement('button');
    b.type='button';
    const active=(val==='__custom')?!isPreset:(selectedTz===val);
    b.className='tzbtn'+(active?' sel':'');
    b.textContent=lbl;
    b.onclick=()=>{
      const inp=document.getElementById('tzPosix');
      if(val==='__custom'){
        selectedTz='__custom';
        inp.style.display='block';
        inp.focus();
      }else{
        selectedTz=val;
        inp.value=val;
        inp.style.display='none';
      }
      renderTz();
    };
    g.appendChild(b);
  });
}

function renderTeams(){
  const q=document.getElementById('filter').value.trim().toLowerCase();
  const wrap=document.getElementById('teamWrap'); wrap.innerHTML='';
  let shown=0;
  DIV_ORDER.forEach(div=>{
    const items=allTeams.filter(t=>(t.div===div)&&(!q||t.name.toLowerCase().includes(q)||t.tri.toLowerCase().includes(q)||div.toLowerCase().includes(q)));
    if(!items.length) return;
    shown+=items.length;
    const h=document.createElement('div'); h.className='div-title'; h.textContent=div; wrap.appendChild(h);
    const g=document.createElement('div'); g.className='team-grid';
    items.forEach(t=>{
      const b=document.createElement('button');
      b.type='button';
      b.className='tbtn'+(t.id===selectedTeam?' sel':'');
      b.innerHTML=`<span class="tbar" style="background:${t.accent||'#fff'}"></span><div class="ttri">${t.tri}</div><div class="tname">${t.name}</div>`;
      b.onclick=()=>{selectedTeam=t.id;renderTeams();updateSelectedUi();};
      g.appendChild(b);
    });
    wrap.appendChild(g);
  });
  if(!shown){wrap.innerHTML='<div style="color:#71717a;font-size:13px;padding:8px 0">No teams match that search.</div>';}
}

async function init(){
  try{
    const r=await fetch('/api/status'); const d=await r.json();
    apMode=!!d.ap_mode;
    document.getElementById('fw').textContent='v'+d.fw_version;
    allTeams=d.teams||[];
    selectedTeam=d.team_id||147;
    document.getElementById('devName').value=d.device_name||'scorebug';

    if(apMode){
      document.getElementById('wifiSec').style.display='block';
      document.getElementById('staPill').style.display='none';
      document.getElementById('kicker').textContent='MLB Scorebug · One-Step Setup';
      document.getElementById('title').textContent='Set Up Your Scorebug';
      document.getElementById('subtitle').textContent='Enter your home Wi-Fi, choose your team, and launch — no second QR scan needed.';
      document.getElementById('teamLbl').textContent='2. Favorite MLB Team';
      document.getElementById('tzLbl').textContent='3. Timezone';
      if(d.wifi_ssid){
        document.getElementById('ssid').value=d.wifi_ssid;
        document.getElementById('pwHint').textContent='Re-enter your Wi-Fi password, or leave blank to keep the saved password.';
        if(d.setup_complete){
          const w=document.getElementById('retryWarn');
          w.textContent='Could not connect to "'+d.wifi_ssid+'". Check the network name (2.4 GHz) and re-enter the password below.';
          w.style.display='block';
        }
      }
    }else{
      document.getElementById('wifiSec').style.display='none';
      document.getElementById('staPill').style.display='flex';
      document.getElementById('staText').textContent='Connected to '+(d.wifi_ssid||'Wi-Fi')+(d.ip?' · '+d.ip:'');
      document.getElementById('kicker').textContent='Wi-Fi Connected · Final Step';
      document.getElementById('title').textContent='Pick Your MLB Team';
      document.getElementById('subtitle').textContent='Choose your club and timezone to launch your live scorebug.';
      document.getElementById('teamLbl').textContent='1. Favorite MLB Team';
      document.getElementById('tzLbl').textContent='2. Timezone';
    }

    const detected=(!d.setup_complete)?detectBrowserTz():'';
    const tz=detected||d.tz_posix||'PST8PDT,M3.2.0,M11.1.0';
    selectedTz=tz;
    document.getElementById('tzPosix').value=tz;
    const isPreset=TZ_OPTS.some(o=>o[1]===tz && o[1]!=='__custom');
    if(!isPreset) document.getElementById('tzPosix').style.display='block';
    if(detected) document.getElementById('tzTag').textContent='Auto-detected';

    renderTz();
    renderTeams();
    updateSelectedUi();
  }catch(e){
    document.getElementById('msg').textContent='Could not reach Scorebug — reload this page to retry.';
  }
}

async function launch(){
  const btn=document.getElementById('saveBtn');
  const msg=document.getElementById('msg');
  const werr=document.getElementById('wifiErr');
  msg.textContent=''; werr.textContent='';

  const tz=(selectedTz==='__custom'?document.getElementById('tzPosix').value.trim():selectedTz)||'PST8PDT,M3.2.0,M11.1.0';
  const dn=document.getElementById('devName').value.trim()||'scorebug';
  const payload={team_id:selectedTeam,tz_posix:tz,device_name:dn,setup_complete:true};

  let ssid='';
  if(apMode){
    ssid=document.getElementById('ssid').value.trim();
    if(!ssid){
      werr.textContent='Please enter your Wi-Fi network name (SSID).';
      document.getElementById('ssid').scrollIntoView({behavior:'smooth',block:'center'});
      document.getElementById('ssid').focus();
      return;
    }
    payload.wifi_ssid=ssid;
    payload.wifi_pass=document.getElementById('pass').value;
  }

  const t=curTeam();
  btn.disabled=true;
  btn.textContent=apMode?'Connecting...':'Saving...';

  const showDone=()=>{
    document.getElementById('formWrap').style.display='none';
    const card=document.getElementById('doneCard');
    document.getElementById('doneBar').style.background=t.accent||'#fff';
    if(apMode){
      document.getElementById('doneKicker').textContent='All Set · Rebooting';
      document.getElementById('doneTitle').textContent='Connecting to '+ssid;
      document.getElementById('doneBody').textContent='Your Scorebug is restarting and will automatically launch '+t.name+' in about 10 seconds. You can close this window — no second QR scan is needed.';
      document.getElementById('doneTip').textContent='Tip: Double-tap the enclosure anytime to see its settings URL and QR code for brightness, broadcast delay, or animations.';
    }else{
      document.getElementById('doneKicker').textContent='Saved';
      document.getElementById('doneTitle').textContent='Launching '+t.name;
      document.getElementById('doneBody').textContent='Your Scorebug is updating now. Opening the Control Panel...';
      document.getElementById('doneTip').textContent='Double-tap the enclosure anytime to pull up this page again.';
      setTimeout(()=>{window.location.href='/?full=1';},1200);
    }
    card.style.display='block';
  };

  try{
    const r=await fetch('/api/config',{
      method:'POST',
      headers:{'Content-Type':'application/json'},
      body:JSON.stringify(payload)
    });
    const d=await r.json();
    if(d.ok){
      showDone();
    }else{
      msg.textContent=d.message||'Failed to save settings.';
      btn.disabled=false; updateSelectedUi();
    }
  }catch(e){
    if(apMode){
      // SoftAP may drop right as ESP32 reboots after persisting config
      showDone();
    }else{
      msg.textContent='Connection error — please retry.';
      btn.disabled=false; updateSelectedUi();
    }
  }
}
init();
</script>
</body></html>)HTML";

static void handle_setup() {
    s_server.sendHeader("Cache-Control", "no-store");
    s_server.send_P(200, "text/html", kSetupHtml);
}

static void handle_root() {
    if ((wifi_portal_is_ap_active() || (s_cfg && !s_cfg->setup_complete)) && !s_server.hasArg("full")) {
        s_server.sendHeader("Cache-Control", "no-store");
        s_server.send_P(200, "text/html", kSetupHtml);
        return;
    }
    s_server.sendHeader("Cache-Control", "no-store");
    s_server.send_P(200, "text/html", kControlHtml);
}

static void handle_captive_redirect() {
    if (wifi_portal_is_ap_active()) {
        s_server.sendHeader("Location", "http://192.168.4.1/", true);
        s_server.send(302, "text/plain", "");
    } else {
        handle_root();
    }
}

static void handle_status() {
    JsonDocument doc;
    doc["fw_version"] = FW_VERSION;
    doc["ap_mode"] = wifi_portal_is_ap_active();
    doc["connected"] = wifi_portal_is_connected();
    doc["ip"] = wifi_portal_ip_str();
    doc["rssi"] = wifi_portal_rssi();
    doc["uptime_s"] = millis() / 1000;
    doc["mode"] = display_mode_name(s_cur_mode);
    doc["state"] = screen_state_name(s_cur_state);
    doc["poll_detail"] = s_poll_detail;
    doc["free_heap_kb"] = heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024;
    doc["free_psram_kb"] = heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024;
    doc["ota_status"] = ota_last_status();
    doc["partition"] = ota_running_partition_label();
    doc["rollback_ok"] = ota_is_rollback_confirmed();
    doc["error_code"] = s_err_code;
    doc["last_http_code"] = mlb_api_last_http_code();
    doc["active_anim"] = event_type_name(anim_current_event());
    doc["demo_active"] = anim_demo_is_active();
    doc["imu_present"] = imu_driver_available();
    doc["imu_flipped"] = display_is_flipped();

    time_t now = time(nullptr);
    char tbuf[40] = "Unsynced";
    if (now > 1735689600L) {
        struct tm lt = {};
        localtime_r(&now, &lt);
        strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S %Z", &lt);
    }
    doc["local_time"] = tbuf;

    if (s_cfg) {
        const TeamTheme& th = mlb_team_theme_by_id(s_cfg->team_id);
        doc["team_id"] = s_cfg->team_id;
        doc["win_headline"] = th.win_headline;
        char hexbuf[10];
        snprintf(hexbuf, sizeof(hexbuf), "#%06lX", (unsigned long)th.takeover_bg);
        doc["takeover_bg"] = hexbuf;
        doc["tz_posix"] = s_cfg->tz_posix;
        doc["device_name"] = s_cfg->device_name;
        doc["brightness"] = s_cfg->brightness;
        doc["night_dim_enabled"] = s_cfg->night_dim_enabled;
        doc["night_start_min"] = s_cfg->night_start_min;
        doc["night_end_min"] = s_cfg->night_end_min;
        doc["night_brightness"] = s_cfg->night_brightness;
        doc["animations_enabled"] = s_cfg->animations_enabled;
        doc["stream_delay_sec"] = s_cfg->stream_delay_sec;
        doc["postseason_auto_follow"] = s_cfg->postseason_auto_follow;
        doc["offseason_clock_enabled"] = s_cfg->offseason_clock_enabled;
        doc["imu_auto_flip"] = s_cfg->imu_auto_flip;
        doc["wifi_ssid"] = s_cfg->wifi_ssid;
        doc["setup_complete"] = s_cfg->setup_complete;
        doc["ota_manifest_base_url"] = s_cfg->ota_manifest_base_url;
        doc["ota_channel"] = s_cfg->ota_channel;
    }

    JsonArray teams = doc["teams"].to<JsonArray>();
    for (size_t i = 0; i < mlb_team_count(); ++i) {
        const MlbTeamInfo* t = mlb_team_by_index(i);
        JsonObject o = teams.add<JsonObject>();
        o["id"] = t->id;
        o["tri"] = t->tricode;
        o["name"] = t->name;
        o["div"] = t->div_name;
        char ax[10];
        snprintf(ax, sizeof(ax), "#%06lX", (unsigned long)t->theme.accent_primary);
        o["accent"] = ax;
    }

    String out;
    serializeJson(doc, out);
    s_server.send(200, "application/json", out);
}

static void handle_mode() {
    String m = s_server.arg("set");
    DisplayMode dm = display_mode_from_name(m.c_str());
    s_cur_mode = dm;
    if (s_mode_cb) s_mode_cb(dm);
    s_server.send(200, "application/json", String("{\"ok\":true,\"mode\":\"") + display_mode_name(dm) + "\"}");
}

static void handle_anim_trigger() {
    String ev = s_server.arg("event");
    int variant = s_server.hasArg("v") ? s_server.arg("v").toInt() : 0;
    ScorebugEventType et = event_type_from_name(ev.c_str());
    if (et == EVT_NONE) {
        s_server.send(400, "application/json", "{\"ok\":false,\"error\":\"unknown event\"}");
        return;
    }
    if (s_anim_cb) s_anim_cb(et, variant);
    s_server.send(200, "application/json", String("{\"ok\":true,\"event\":\"") + event_type_name(et) + "\"}");
}

static void handle_anim_demo() {
    bool active = (s_server.arg("active") == "1" || s_server.arg("active") == "true");
    if (s_demo_cb) s_demo_cb(active);
    s_server.send(200, "application/json", String("{\"ok\":true,\"demo_active\":") + (active ? "true}" : "false}"));
}

static void handle_anim_cancel() {
    if (s_demo_cb) s_demo_cb(false);
    if (display_lock(300)) {
        anim_cancel_all();
        display_unlock();
    }
    s_server.send(200, "application/json", "{\"ok\":true}");
}

static void handle_brightness() {
    int val = s_server.arg("val").toInt();
    if (val < 0) val = 0;
    if (val > 100) val = 100;
    display_set_brightness((uint8_t)val);
    if (s_cfg) s_cfg->brightness = (uint8_t)val;
    s_server.send(200, "application/json", "{\"ok\":true}");
}

static void handle_config() {
    if (!s_cfg) {
        s_server.send(500, "application/json", "{\"ok\":false}");
        return;
    }
    JsonDocument doc;
    if (deserializeJson(doc, s_server.arg("plain"))) {
        s_server.send(400, "application/json", "{\"ok\":false,\"message\":\"Invalid JSON\"}");
        return;
    }

    bool wifi_changed = false;
    bool team_changed = false;
    bool tz_changed = false;
    bool was_setup_complete = s_cfg->setup_complete;

    if (doc["team_id"].is<int>()) {
        uint16_t tid = (uint16_t)doc["team_id"].as<int>();
        if (tid != s_cfg->team_id) { s_cfg->team_id = tid; team_changed = true; }
        if (!wifi_portal_is_ap_active()) {
            s_cfg->setup_complete = true;
        }
    }
    if (doc["setup_complete"].is<bool>()) {
        s_cfg->setup_complete = doc["setup_complete"].as<bool>();
    }
    if (!was_setup_complete && s_cfg->setup_complete) {
        team_changed = true; // Force immediate exit from STATE_SETUP_TEAM + fresh MLB poll
    }
    if (doc["tz_posix"].is<const char*>()) {
        const char* tz = doc["tz_posix"];
        if (tz[0] && strcmp(tz, s_cfg->tz_posix) != 0) {
            strlcpy(s_cfg->tz_posix, tz, sizeof(s_cfg->tz_posix));
            tz_changed = true;
        }
    }
    if (doc["device_name"].is<const char*>()) {
        const char* dn = doc["device_name"];
        if (dn[0]) strlcpy(s_cfg->device_name, dn, sizeof(s_cfg->device_name));
    }
    if (doc["brightness"].is<int>()) {
        int b = doc["brightness"].as<int>();
        s_cfg->brightness = (uint8_t)constrain(b, 5, 100);
        display_set_brightness(s_cfg->brightness);
    }
    if (doc["night_dim_enabled"].is<bool>()) s_cfg->night_dim_enabled = doc["night_dim_enabled"].as<bool>();
    if (doc["night_start_min"].is<int>())    s_cfg->night_start_min = (uint16_t)doc["night_start_min"].as<int>();
    if (doc["night_end_min"].is<int>())      s_cfg->night_end_min = (uint16_t)doc["night_end_min"].as<int>();
    if (doc["night_brightness"].is<int>())   s_cfg->night_brightness = (uint8_t)constrain(doc["night_brightness"].as<int>(), 0, 100);
    if (doc["animations_enabled"].is<bool>()) {
        s_cfg->animations_enabled = doc["animations_enabled"].as<bool>();
        if (display_lock(300)) {
            anim_set_enabled(s_cfg->animations_enabled);
            display_unlock();
        }
    }
    if (doc["stream_delay_sec"].is<int>()) {
        s_cfg->stream_delay_sec = (uint8_t)constrain(doc["stream_delay_sec"].as<int>(), 0, 90);
    }
    if (doc["postseason_auto_follow"].is<bool>()) {
        s_cfg->postseason_auto_follow = doc["postseason_auto_follow"].as<bool>();
    }
    if (doc["offseason_clock_enabled"].is<bool>()) {
        s_cfg->offseason_clock_enabled = doc["offseason_clock_enabled"].as<bool>();
    }
    if (doc["imu_auto_flip"].is<bool>()) {
        s_cfg->imu_auto_flip = doc["imu_auto_flip"].as<bool>();
        if (!s_cfg->imu_auto_flip && display_lock(300)) {
            display_set_flipped(false);
            display_unlock();
        }
    }

    if (doc["ota_manifest_base_url"].is<const char*>()) {
        strlcpy(s_cfg->ota_manifest_base_url, doc["ota_manifest_base_url"], sizeof(s_cfg->ota_manifest_base_url));
    }
    if (doc["ota_channel"].is<const char*>()) {
        const char* ch = doc["ota_channel"];
        if (strcmp(ch, "beta") == 0 || strcmp(ch, "stable") == 0) {
            strlcpy(s_cfg->ota_channel, ch, sizeof(s_cfg->ota_channel));
        }
    }
    bool ssid_changed = false;
    if (doc["wifi_ssid"].is<const char*>()) {
        const char* ss = doc["wifi_ssid"];
        if (ss[0] && strcmp(ss, s_cfg->wifi_ssid) != 0) {
            strlcpy(s_cfg->wifi_ssid, ss, sizeof(s_cfg->wifi_ssid));
            wifi_changed = true;
            ssid_changed = true;
        }
    }
    if (doc["wifi_pass"].is<const char*>()) {
        const char* pw = doc["wifi_pass"];
        if (ssid_changed || pw[0]) {
            strlcpy(s_cfg->wifi_pass, pw, sizeof(s_cfg->wifi_pass));
            wifi_changed = true;
        }
    }

    config_save(*s_cfg);
    if (s_cfg_cb) s_cfg_cb(wifi_changed, team_changed, tz_changed);

    if (wifi_changed || wifi_portal_is_ap_active()) {
        s_server.sendHeader("Connection", "close");
        s_server.send(200, "application/json", "{\"ok\":true,\"rebooting\":true,\"message\":\"Saved! Rebooting to connect...\"}");
        s_server.client().flush();
        delay(800);
        ESP.restart();
    } else {
        s_server.send(200, "application/json", "{\"ok\":true,\"rebooting\":false,\"message\":\"Settings saved\"}");
    }
}

static void handle_ota_check() {
    ota_request_check_now(false);
    s_server.send(200, "application/json", "{\"ok\":true}");
}

static void handle_ota_upload_data() {
    HTTPUpload& up = s_server.upload();
    esp_task_wdt_reset();
    if (up.status == UPLOAD_FILE_START) {
        s_upload_ok = false;
        Serial.printf("[WEB-OTA] Starting local upload: %s\n", up.filename.c_str());
        if (display_lock(400)) {
            anim_cancel_all();
            display_unlock();
        }
        ui_show_ota_progress(0, "LOCAL UPLOAD");
        if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) {
            Update.printError(Serial);
        }
    } else if (up.status == UPLOAD_FILE_WRITE) {
        if (Update.write(up.buf, up.currentSize) != up.currentSize) {
            Update.printError(Serial);
        } else {
            static uint32_t last_ui_ms = 0;
            if (millis() - last_ui_ms > 250) {
                last_ui_ms = millis();
                uint8_t approx_pct = (uint8_t)min<size_t>(95, up.totalSize / 20500);
                ui_show_ota_progress(approx_pct, "FLASHING .BIN");
            }
        }
    } else if (up.status == UPLOAD_FILE_END) {
        if (Update.end(true)) {
            s_upload_ok = true;
            ui_show_ota_progress(100, "REBOOTING");
            Serial.printf("[WEB-OTA] Upload complete (%u bytes) — rebooting\n", (unsigned)up.totalSize);
        } else {
            Update.printError(Serial);
        }
    } else if (up.status == UPLOAD_FILE_ABORTED) {
        Update.abort();
        Serial.println("[WEB-OTA] Local upload aborted");
    }
}

static void handle_ota_upload_done() {
    if (s_upload_ok) {
        s_server.send(200, "text/plain", "Firmware uploaded! Rebooting...");
        delay(500);
        ESP.restart();
    } else {
        s_server.send(500, "text/plain", "Firmware upload failed.");
    }
}

static void handle_reboot() {
    s_server.send(200, "application/json", "{\"ok\":true}");
    delay(400);
    ESP.restart();
}

void web_server_init(DeviceConfig* cfg,
                     ModeChangeCallback on_mode_change,
                     ConfigChangedCallback on_cfg_change,
                     AnimTriggerCallback on_anim_trigger,
                     AnimDemoToggleCallback on_demo_toggle) {
    s_cfg = cfg;
    s_mode_cb = on_mode_change;
    s_cfg_cb = on_cfg_change;
    s_anim_cb = on_anim_trigger;
    s_demo_cb = on_demo_toggle;

    s_server.on("/", HTTP_GET, handle_root);
    s_server.on("/setup", HTTP_GET, handle_setup);
    s_server.on("/api/status", HTTP_GET, handle_status);
    s_server.on("/api/mode", HTTP_POST, handle_mode);
    s_server.on("/api/anim/trigger", HTTP_POST, handle_anim_trigger);
    s_server.on("/api/anim/demo", HTTP_POST, handle_anim_demo);
    s_server.on("/api/anim/cancel", HTTP_POST, handle_anim_cancel);
    s_server.on("/api/brightness", HTTP_POST, handle_brightness);
    s_server.on("/api/config", HTTP_POST, handle_config);
    s_server.on("/api/ota/check", HTTP_POST, handle_ota_check);
    s_server.on("/api/ota/upload", HTTP_POST, handle_ota_upload_done, handle_ota_upload_data);
    s_server.on("/api/reboot", HTTP_POST, handle_reboot);

    // Captive portal probe endpoints
    s_server.on("/generate_204", handle_captive_redirect);
    s_server.on("/hotspot-detect.html", handle_captive_redirect);
    s_server.on("/connecttest.txt", handle_captive_redirect);
    s_server.on("/ncsi.txt", handle_captive_redirect);
    s_server.on("/redirect", handle_captive_redirect);
    s_server.onNotFound(handle_captive_redirect);

    s_server.begin();
    Serial.println("[WEB] HTTP server listening on port 80");
}

void web_server_loop() {
    s_server.handleClient();
}

void web_server_set_runtime_info(DisplayMode mode, ScreenState state, const char* last_poll_detail) {
    s_cur_mode = mode;
    s_cur_state = state;
    if (last_poll_detail) strlcpy(s_poll_detail, last_poll_detail, sizeof(s_poll_detail));
}

void web_server_set_error_code(const char* error_code) {
    strlcpy(s_err_code, error_code ? error_code : "", sizeof(s_err_code));
}
