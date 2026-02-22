#pragma once

/*
 * Single-page dashboard for the ESP32 Printer Bridge.
 * Served at GET / by root_handler() in web_server.c.
 *
 * All HTML attribute values use single quotes so the C string
 * needs no internal escaping.  JS also uses single-quoted strings.
 *
 * Features:
 *   - 4 status cards: WiFi (SSID + IP), Printer, Jobs, Uptime
 *   - Live WebSocket log console (color-coded I/W/E/D)
 *   - Connection indicator with auto-reconnect
 *   - Clear-log and Restart buttons
 *   - OTA firmware upload (file picker + progress bar → POST /update)
 */

static const char WEB_UI_HTML[] =

/* ---- DOCTYPE / head ---- */
"<!DOCTYPE html>"
"<html lang='en'>"
"<head>"
"<meta charset='UTF-8'>"
"<meta name='viewport' content='width=device-width,initial-scale=1'>"
"<title>ESP32 Printer Bridge</title>"

/* ---- CSS ---- */
"<style>"
"*{box-sizing:border-box;margin:0;padding:0}"
"body{background:#0d1117;color:#e6edf3;font-family:system-ui,sans-serif;padding:1.2rem}"
"h1{font-size:1.15rem;margin-bottom:.9rem;color:#58a6ff}"
".cards{display:grid;grid-template-columns:repeat(auto-fit,minmax(170px,1fr));"
       "gap:.65rem;margin-bottom:.9rem}"
".card{background:#161b22;border:1px solid #30363d;border-radius:8px;padding:.8rem}"
".lbl{font-size:.7rem;color:#8b949e;margin-bottom:.3rem;"
     "text-transform:uppercase;letter-spacing:.06em}"
".val{font-size:.95rem;font-weight:600;display:flex;align-items:center;gap:.45rem}"
".dot{width:9px;height:9px;border-radius:50%;flex-shrink:0;transition:background .4s}"
".g{background:#3fb950}.r{background:#f85149}"
".sub{font-size:.72rem;color:#8b949e;margin-top:.25rem}"
".wsbar{display:flex;align-items:center;gap:.45rem;margin-bottom:.7rem;"
       "font-size:.78rem;color:#8b949e}"
".btns{margin-bottom:.7rem;display:flex;gap:.45rem}"
"button{background:#21262d;border:1px solid #30363d;border-radius:6px;"
       "color:#e6edf3;cursor:pointer;padding:.35rem .8rem;font-size:.8rem}"
"button:hover{background:#30363d}"
".danger{border-color:#f85149!important;color:#f85149!important}"
".danger:hover{background:#f8514920!important}"
"#con{background:#0d1117;border:1px solid #30363d;border-radius:8px;"
     "font-family:'Courier New',monospace;font-size:.77rem;height:420px;"
     "overflow-y:auto;padding:.6rem;line-height:1.45}"
".I{color:#3fb950}.W{color:#d29922}.E{color:#f85149}.D{color:#58a6ff}.O{color:#8b949e}"
".ota{background:#161b22;border:1px solid #30363d;border-radius:8px;"
    "padding:.8rem;margin-bottom:.9rem}"
".ota-row{display:flex;align-items:center;gap:.45rem;margin-top:.45rem}"
"input[type=file]{font-size:.78rem;color:#8b949e;flex:1;min-width:0;"
               "background:none;border:none;outline:none}"
".bar-wrap{background:#0d1117;border:1px solid #30363d;border-radius:4px;"
          "height:12px;overflow:hidden;margin-top:.4rem}"
".bar-fill{background:#58a6ff;height:100%;width:0%;transition:width .15s}"
".ota-msg{font-size:.74rem;color:#8b949e;margin-top:.25rem}"
"</style>"
"</head>"

/* ---- body ---- */
"<body>"
"<h1>ESP32 Printer Bridge</h1>"

/* WebSocket status bar */
"<div class='wsbar'>"
"<div class='dot r' id='wd'></div>"
"<span id='ws'>Connecting...</span>"
"</div>"

/* Status cards */
"<div class='cards'>"

"<div class='card'>"
"<div class='lbl'>WiFi</div>"
"<div class='val'><div class='dot r' id='wfd'></div><span id='ssid'>--</span></div>"
"<div class='sub' id='ip'>--</div>"
"</div>"

"<div class='card'>"
"<div class='lbl'>Printer</div>"
"<div class='val'><div class='dot r' id='pd'></div><span id='ps'>--</span></div>"
"</div>"

"<div class='card'>"
"<div class='lbl'>Jobs</div>"
"<div class='val' id='jc'>--</div>"
"</div>"

"<div class='card'>"
"<div class='lbl'>Uptime</div>"
"<div class='val' id='up'>--</div>"
"</div>"

"</div>" /* .cards */

/* Action buttons */
"<div class='btns'>"
"<button onclick='clearLog()'>Clear log</button>"
"<button class='danger' onclick='restartESP()'>Restart ESP32</button>"
"</div>"

/* OTA firmware update */
"<div class='ota'>"
"<div class='lbl'>Firmware Update (OTA)</div>"
"<div class='ota-row'>"
"<input type='file' id='fw' accept='.bin'>"
"<button onclick='doOta()'>Flash OTA</button>"
"</div>"
"<div id='prw' style='display:none'>"
"<div class='bar-wrap'><div class='bar-fill' id='bfill'></div></div>"
"<div class='ota-msg' id='pst'></div>"
"</div>"
"</div>"

/* Log console */
"<div id='con'></div>"

/* ---- JavaScript ---- */
"<script>"
"var ws,rd=1000,MAX=200;"

/* connect() — opens WebSocket with exponential back-off reconnect */
"function conn(){"
"ws=new WebSocket('ws://'+location.host+'/ws');"
"ws.onopen=function(){dot('wd',1);txt('ws','Connected');rd=1000;ws.send('status')};"
"ws.onclose=function(){dot('wd',0);txt('ws','Disconnected');"
"  setTimeout(conn,rd);rd=Math.min(rd*2,16000)};"
"ws.onerror=function(){ws.close()};"
"ws.onmessage=function(e){"
"  try{var d=JSON.parse(e.data);"
"  if(d.type==='log')addLog(d.text);"
"  else if(d.type==='status')updSt(d);}catch(x){}"
"};"
"}"

/* helpers */
"function dot(id,on){document.getElementById(id).className='dot '+(on?'g':'r')}"
"function txt(id,t){document.getElementById(id).textContent=t}"

/* updateStatus() — fills all four status cards */
"function updSt(d){"
"dot('wfd',d.wifi);txt('ssid',d.ssid||'--');txt('ip',d.ip||'--');"
"dot('pd',d.printer);txt('ps',d.printer?'Connected':'Disconnected');"
"txt('jc',d.jobs!=null?d.jobs:'--');txt('up',fmt(d.uptime));"
"}"

/* fmt() — converts seconds to "1h 2m 3s" */
"function fmt(s){"
"if(s==null)return'--';"
"var h=Math.floor(s/3600),m=Math.floor(s%3600/60),sc=s%60;"
"return(h?h+'h ':'')+( m?m+'m ':'')+sc+'s';"
"}"

/* addLog() — appends one log line to the console div, color-coded by level */
"function addLog(t){"
"var c=document.getElementById('con'),d=document.createElement('div');"
"var lv=t.charAt(0);"
"d.className='IWED'.indexOf(lv)>=0?lv:'O';"
"d.textContent=t;c.appendChild(d);"
"while(c.children.length>MAX)c.removeChild(c.firstChild);"
"c.scrollTop=c.scrollHeight;"
"}"

"function clearLog(){document.getElementById('con').innerHTML=''}"
"function restartESP(){"
"if(confirm('Restart the ESP32?'))"
"fetch('/restart',{method:'POST'}).catch(function(){})"
"}"

/* doOta() — uploads selected .bin file, shows progress, reboots on success */
"function doOta(){"
"var f=document.getElementById('fw').files[0];"
"if(!f){alert('Select a .bin file first');return}"
"if(!confirm('Flash '+f.name+' ('+Math.round(f.size/1024)+' KB)?\\nDevice will reboot after upload.'))return;"
"var xhr=new XMLHttpRequest();"
"var prw=document.getElementById('prw');"
"var fill=document.getElementById('bfill');"
"var pst=document.getElementById('pst');"
"prw.style.display='block';"
"xhr.upload.onprogress=function(e){"
"  if(e.lengthComputable){var p=Math.round(e.loaded/e.total*100);"
"  fill.style.width=p+'%';pst.textContent='Uploading '+p+'%'}"
"};"
"xhr.onload=function(){"
"  if(xhr.status===200){fill.style.width='100%';"
"  pst.textContent='Done — rebooting, reconnecting...';}"
"  else{pst.textContent='Failed: '+xhr.responseText;prw.style.display='none'}"
"};"
"xhr.onerror=function(){pst.textContent='Upload error — check connection'};"
"xhr.open('POST','/update');"
"xhr.setRequestHeader('Content-Type','application/octet-stream');"
"xhr.send(f);"
"}"

/* Poll status every 5 s */
"setInterval(function(){if(ws&&ws.readyState===1)ws.send('status')},5000);"
"conn();"
"</script>"
"</body>"
"</html>";
