#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""青秋工具面板后台：脚本下载、音乐/图片管理、截图展示与清理。零第三方依赖。
   所有接口统一走 /api/cmd，带 sharecode 访问控制。"""
import os, json, time, threading, base64
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs, unquote

BASE = os.path.dirname(os.path.abspath(__file__))
STATE_FILE = os.path.join(BASE, "state.json")
SHOT_DIR = os.path.join(BASE, "shots")
MEDIA_DIR = os.path.join(BASE, "media")
os.makedirs(SHOT_DIR, exist_ok=True)
os.makedirs(MEDIA_DIR, exist_ok=True)
CHUNK = 65536          # 分块大小（上传/下载统一）
_lock = threading.Lock()

_state = {
    "shots": [],                       # [{"name":..,"time":..,"size":..}]
    "device": {"seen": 0, "status": "未连接"},
    # 设备端配置：倒计时/音乐/图片
    "cfg": {
        "music": "",           # 服务器当前音乐文件名
        "image": "",           # 服务器当前图片文件名
        "music_title": "",     # 音乐标题（显示用）
        "autoplay": 1,         # 音乐下载后自动播放
    },
}

def b64enc(s):
    if isinstance(s, str):
        s = s.encode("utf-8")
    return base64.b64encode(s).decode("ascii")

def b64dec(s):
    try:
        raw = base64.b64decode(s.encode("ascii"))
    except Exception:
        return b""
    return raw

def b64dec_text(s):
    return b64dec(s).decode("utf-8", "ignore")

def get_version():
    """读取版本标记，用于生成随版本变化的下载文件名，如 imgui_sf_v11.sh"""
    try:
        with open(os.path.join(BASE, "version.txt"), "r", encoding="utf-8") as f:
            v = f.read().strip()
        if v:
            return v
    except Exception:
        pass
    return "v11"

def load_state():
    global _state
    try:
        with open(STATE_FILE, "r", encoding="utf-8") as f:
            d = json.load(f)
            if isinstance(d, dict):
                for k in ("shots", "device", "cfg"):
                    if k in d:
                        _state[k] = d[k]
    except Exception:
        pass

def save_state():
    try:
        with open(STATE_FILE, "w", encoding="utf-8") as f:
            json.dump(_state, f, ensure_ascii=False)
    except Exception:
        pass

load_state()

SC = "Z2DXMDREBK"  # sharecode，公网 WAF 放行参数

PAGE = r"""<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>青秋 · 控制台</title>
<style>
/* ============ Material Design 3 ============ */
:root{
  --primary:#6750A4; --on-primary:#FFFFFF; --primary-container:#EADDFF; --on-primary-container:#21005D;
  --secondary:#625B71; --secondary-container:#E8DEF8; --on-secondary-container:#1D192B;
  --tertiary:#7D5260; --tertiary-container:#FFD8E4; --on-tertiary-container:#31111D;
  --error:#B3261E; --error-container:#F9DEDC; --on-error-container:#410E0B;
  --surface:#FFFBFE; --surface-1:#F7F2FA; --surface-2:#F3EDF7; --surface-3:#ECE6F0;
  --surface-4:#E6E0E9; --on-surface:#1C1B1F; --on-surface-variant:#49454F;
  --outline:#CAC4D0; --outline-variant:#E7E0EC;
  --success:#2E6C4F; --success-container:#B8F2D6;
  --radius-l:16px; --radius-m:12px; --radius-s:8px; --radius-full:999px;
  --elev1:0 1px 2px rgba(0,0,0,.30), 0 1px 3px 1px rgba(0,0,0,.15);
  --elev2:0 1px 2px rgba(0,0,0,.30), 0 2px 6px 2px rgba(0,0,0,.15);
  --elev3:0 4px 8px 3px rgba(0,0,0,.15), 0 1px 3px rgba(0,0,0,.30);
  --ease:cubic-bezier(.2,0,0,1);
}
@media(prefers-color-scheme:dark){
  :root{
    --primary:#D0BCFF; --on-primary:#381E72; --primary-container:#4F378B; --on-primary-container:#EADDFF;
    --secondary:#CCC2DC; --secondary-container:#4A4458; --on-secondary-container:#E8DEF8;
    --tertiary:#EFB8C8; --tertiary-container:#633B48; --on-tertiary-container:#FFD8E4;
    --error:#F2B8B5; --error-container:#8C1D18; --on-error-container:#F9DEDC;
    --surface:#141218; --surface-1:#211F26; --surface-2:#25232A; --surface-3:#2B2930; --surface-4:#2E2B33;
    --on-surface:#E6E0E9; --on-surface-variant:#CAC4D0;
    --outline:#938F99; --outline-variant:#49454F;
    --success:#9CD9B8; --success-container:#14512F;
    --elev1:0 1px 2px rgba(0,0,0,.45), 0 1px 3px 1px rgba(0,0,0,.22);
    --elev2:0 1px 2px rgba(0,0,0,.45), 0 2px 6px 2px rgba(0,0,0,.22);
    --elev3:0 4px 8px 3px rgba(0,0,0,.28), 0 1px 3px rgba(0,0,0,.45);
  }
}
*{box-sizing:border-box}
body{margin:0;background:var(--surface);color:var(--on-surface);
  font:400 14px/1.5 Roboto,"Noto Sans SC","PingFang SC",system-ui,-apple-system,sans-serif;
  -webkit-font-smoothing:antialiased}
.wrap{max-width:960px;margin:0 auto;padding:24px 20px 64px}

/* ---- top app bar ---- */
.appbar{display:flex;align-items:center;gap:14px;padding:8px 0 22px}
.appbar .logo{width:40px;height:40px;border-radius:var(--radius-m);background:var(--primary-container);
  display:grid;place-items:center;font-size:20px;box-shadow:var(--elev1)}
.appbar h1{font-size:24px;font-weight:400;margin:0;letter-spacing:0}
.appbar .sub{font-size:13px;color:var(--on-surface-variant);margin-top:2px}
.spacer{flex:1}

/* ---- chips ---- */
.chip{display:inline-flex;align-items:center;gap:6px;height:32px;padding:0 14px;border-radius:var(--radius-full);
  font-size:13px;font-weight:500;background:var(--surface-2);color:var(--on-surface-variant);
  border:1px solid var(--outline-variant);white-space:nowrap}
.chip.on{background:var(--success-container);color:var(--success);border-color:transparent}
.chip.off{background:var(--surface-3);color:var(--on-surface-variant)}
.chip.warn{background:var(--error-container);color:var(--error);border-color:transparent}
.dot{width:8px;height:8px;border-radius:50%;background:currentColor;flex:none}

/* ---- cards ---- */
.card{background:var(--surface-1);border-radius:var(--radius-l);padding:20px;margin-bottom:16px;
  box-shadow:var(--elev1);border:1px solid var(--outline-variant)}
.card h2{font-size:16px;font-weight:500;margin:0 0 14px;display:flex;align-items:center;gap:8px}
.card h2 .ic{width:24px;height:24px;border-radius:var(--radius-s);background:var(--primary-container);
  display:grid;place-items:center;font-size:13px}
.card h2 .tail{margin-left:auto;font-weight:400;font-size:12px;color:var(--on-surface-variant)}

/* ---- state rows ---- */
.rows{display:flex;flex-direction:column;gap:1px;background:var(--outline-variant);
  border-radius:var(--radius-m);overflow:hidden}
.row{display:flex;align-items:center;gap:12px;padding:11px 14px;background:var(--surface-1);font-size:13px}
.row .k{color:var(--on-surface-variant);min-width:76px;flex:none}
.row .v{font-weight:500;word-break:break-all}

/* ---- form ---- */
label{display:block;font-size:12px;font-weight:500;color:var(--on-surface-variant);margin-bottom:7px}
textarea{width:100%;min-height:84px;background:var(--surface-3);color:var(--on-surface);
  border:1px solid var(--outline);border-radius:var(--radius-m);padding:13px 15px;
  font:400 13px/1.6 ui-monospace,Menlo,Consolas,monospace;resize:vertical;outline:none;
  transition:border-color .15s var(--ease),box-shadow .15s var(--ease)}
textarea:focus{border-color:var(--primary);box-shadow:0 0 0 3px color-mix(in srgb,var(--primary) 22%,transparent)}
input[type=number],input[type=text],select{background:var(--surface-3);color:var(--on-surface);
  border:1px solid var(--outline);border-radius:var(--radius-s);padding:9px 13px;font-size:13px;outline:none;min-height:40px}
input:focus,select:focus{border-color:var(--primary)}
.btn{height:40px;padding:0 22px;border-radius:var(--radius-full);border:none;cursor:pointer;
  font:500 14px/1 Roboto,"Noto Sans SC",system-ui,sans-serif;background:var(--primary);color:var(--on-primary);
  transition:box-shadow .15s var(--ease),transform .1s var(--ease);white-space:nowrap}
.btn:hover{box-shadow:var(--elev1)}
.btn:active{transform:scale(.97)}
.btn.sec{background:var(--secondary-container);color:var(--on-secondary-container)}
.btn.ter{background:transparent;color:var(--primary);border:1px solid var(--outline)}
.btn.dan{background:var(--error);color:#fff}
.btn:disabled{opacity:.5;cursor:default}
.row-btns{display:flex;gap:10px;align-items:center;flex-wrap:wrap;margin-top:14px}
.hint{font-size:12px;color:var(--on-surface-variant);margin-top:11px;line-height:1.6}
.hint code{background:var(--surface-3);padding:2px 7px;border-radius:6px;font-size:11px}

/* ---- history list ---- */
.hist{display:flex;flex-direction:column;gap:8px;max-height:260px;overflow:auto}
.hitem{background:var(--surface-2);border-radius:var(--radius-m);padding:10px 13px;
  border-left:3px solid var(--primary);font-size:13px}
.hitem .t{font-size:11px;color:var(--on-surface-variant);display:flex;gap:8px;align-items:center}
.hitem pre{margin:5px 0 0;white-space:pre-wrap;word-break:break-all;color:var(--on-surface);
  font:400 12px/1.55 ui-monospace,Menlo,Consolas,monospace}

/* ---- shots ---- */
.shotgrid{display:grid;grid-template-columns:repeat(5,1fr);gap:12px}
@media(max-width:760px){.shotgrid{grid-template-columns:repeat(3,1fr)}}
@media(max-width:460px){.shotgrid{grid-template-columns:repeat(2,1fr)}}
.shot{position:relative;border-radius:var(--radius-m);overflow:hidden;background:var(--surface-3);
  border:1px solid var(--outline-variant);aspect-ratio:9/16;display:block;width:100%}
.shot img{width:100%;height:100%;object-fit:cover;display:block;
  transition:transform .25s var(--ease)}
.shot:hover img{transform:scale(1.04)}
.shot .cap{position:absolute;left:0;right:0;bottom:0;padding:18px 10px 7px;font-size:10px;
  color:#fff;background:linear-gradient(transparent,rgba(0,0,0,.72));font-variant-numeric:tabular-nums}
.empty{color:var(--on-surface-variant);font-size:13px;padding:22px 0;text-align:center}
.count{font-size:12px;color:var(--on-surface-variant);font-variant-numeric:tabular-nums}
</style></head><body><div class="wrap">

<div class="appbar">
  <div class="logo">青</div>
  <div>
    <h1>青秋 · 工具面板</h1>
    <div class="sub">本地悬浮面板 · 截图管理 · 脚本下载</div>
  </div>
  <div class="spacer"></div>
  <a id="dlbtn" href="#"
     style="display:inline-flex;align-items:center;text-decoration:none;font-size:13px;font-weight:600;color:#fff;background:var(--primary);padding:9px 18px;border-radius:999px;white-space:nowrap">下载脚本</a>
  <span class="chip" id="chipVer">—</span>
</div>

<div class="card">
  <h2><span class="ic">◈</span>面板状态</h2>
  <div class="rows">
    <div class="row"><span class="k">版本</span><span class="v" id="stVer">—</span></div>
    <div class="row"><span class="k">状态</span><span class="v" id="stStat">—</span></div>
    <div class="row"><span class="k">截图</span><span class="v" id="stShots">0 张</span></div>
  </div>
  <div class="hint">面板为纯本地工具：灰色背景、可拖动居中菜单、前置摄像头、截图。音频由设备端 MediaPlayer 后台播放。</div>
</div>

<div class="card">
  <h2><span class="ic">♪</span>音乐 / 图片</h2>
  <div class="row-btns" style="margin-top:0">
    <input type="file" id="mf" style="flex:1;min-width:200px">
    <button class="btn sec" id="mupload">上传</button>
  </div>
  <div class="rows" style="margin-top:14px">
    <div class="row"><span class="k">当前音乐</span><span class="v" id="cmusic">无</span></div>
    <div class="row"><span class="k">当前图片</span><span class="v" id="cimage">无</span></div>
  </div>
  <div class="row-btns">
    <select id="mfiles" style="min-width:220px;max-width:100%"></select>
    <button class="btn ter" id="setmusic">设为音乐</button>
    <button class="btn ter" id="setimage">设为图片</button>
  </div>
  <div class="hint">支持 m4a / mp3 / wav（音乐）与 png / jpg（图片）。图片会自动转成 RGBA 供设备端直接显示。</div>
</div>

<div class="card">
  <h2><span class="ic">▣</span>截图历史<span class="tail" id="scount">0 张</span></h2>
  <div class="row-btns" style="margin-top:0;margin-bottom:12px">
    <button class="btn sec" id="refreshShot">刷新</button>
    <button class="btn ter" id="shotclear">一键清理截图</button>
  </div>
  <div class="shotgrid" id="grid"></div>
  <div class="empty" id="noimg">暂无截图</div>
</div>

</div>
<script>
const SC='""" + SC + """';
function q(extra){ return '?sharecode='+encodeURIComponent(SC)+(extra?('&'+extra):''); }
function $(id){ return document.getElementById(id); }
async function refresh(){
  try{
    const r=await fetch('/api/cmd'+q('a=state'),{cache:'no-store'});
    const d=await r.json();
    const dev=d.device||{};
    $('stVer').textContent=dev.version||'—';
    $('chipVer').textContent='v '+(dev.version||'—');
    $('stStat').textContent='正常';
    const shots=d.shots||[];
    $('scount').textContent=shots.length+' 张';
    $('stShots').textContent=shots.length+' 张';
    const stamp=shots.length?(shots[shots.length-1].name+'|'+shots.length):'';
    if(stamp!==window.__shotStamp){
      window.__shotStamp=stamp;
      $('noimg').style.display=shots.length?'none':'block';
      const g=$('grid'); g.innerHTML='';
      shots.slice().reverse().forEach(s=>{
        const a=document.createElement('a');
        a.className='shot';
        a.href='/api/cmd'+q('a=img&name='+encodeURIComponent(s.name));
        a.target='_blank';
        const img=document.createElement('img');
        img.src='/api/cmd'+q('a=img&name='+encodeURIComponent(s.name))+'&t='+encodeURIComponent(s.name);
        img.loading='lazy';
        const cap=document.createElement('div'); cap.className='cap';
        const dt=new Date((s.time||0)*1000);
        cap.textContent=(dt.getMonth()+1)+'/'+dt.getDate()+' '+String(dt.getHours()).padStart(2,'0')+':'+String(dt.getMinutes()).padStart(2,'0');
        a.appendChild(img); a.appendChild(cap); g.appendChild(a);
      });
    }
    $('cmusic').textContent=(d.cfg||{}).music||'无';
    $('cimage').textContent=(d.cfg||{}).image||'无';
    const sel=$('mfiles');
    const names=(d.files||[]).map(f=>f.name).join('|');
    if(names!==window.__fileStamp){
      window.__fileStamp=names;
      sel.innerHTML='';
      (d.files||[]).forEach(f=>{ const o=document.createElement('option'); o.value=f.name; o.textContent=f.name+' ('+Math.round(f.size/1024)+'KB)'; sel.appendChild(o); });
    }
  }catch(e){}
}
async function setCfg(obj){
  let body='a=cfg';
  for(const k in obj) body+='&'+k+'='+encodeURIComponent(obj[k]);
  await fetch('/api/cmd'+q(),{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body});
}
$('refreshShot').onclick=()=>refresh();
$('shotclear').onclick=async()=>{
  if(!confirm('确定清空全部截图历史？此操作不可恢复。')) return;
  const r=await fetch('/api/cmd'+q('a=shotclear'),{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'a=shotclear'});
  const j=await r.json().catch(()=>({ok:false}));
  $('scount').textContent=j.ok?('已清空 '+j.n+' 张'):'清空失败';
  window.__shotStamp='';
  refresh();
};
async function uploadFile(file){
  const btn=$('mupload'); btn.disabled=true; btn.textContent='上传中…';
  try{
    const st=await (await fetch('/api/cmd'+q('a=mfilebegin'))).json();
    const sid=st.id, buf=await file.arrayBuffer(), CH=48000;
    for(let off=0,i=0;off<buf.byteLength;off+=CH,i++){
      const part=buf.slice(off,Math.min(off+CH,buf.byteLength));
      let bin=''; const u8=new Uint8Array(part);
      for(let j=0;j<u8.length;j+=8192) bin+=String.fromCharCode.apply(null,u8.subarray(j,j+8192));
      await fetch('/api/cmd'+q('a=mfilepart&id='+encodeURIComponent(sid)+'&i='+i),
        {method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'c='+encodeURIComponent(btoa(bin))});
      btn.textContent='上传中 '+(i+1)+' 块';
    }
    const fin=await (await fetch('/api/cmd'+q('a=mfileend&id='+encodeURIComponent(sid)),
      {method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'name='+encodeURIComponent(file.name)})).json();
    if(fin.ok){
      const useName=/\.(png|jpe?g|bmp|webp)$/i.test(file.name) ? fin.name : file.name;
      await setCfg(/\.(png|jpe?g|bmp|webp)$/i.test(file.name) ? {image:useName} : {music:useName,music_title:useName});
      refresh();
    }
  }catch(e){}
  btn.disabled=false; btn.textContent='上传';
}
$('mupload').onclick=()=>{const f=$('mf').files[0];if(f)uploadFile(f);};
$('setmusic').onclick=async()=>{const n=$('mfiles').value;if(n){await setCfg({music:n,music_title:n});refresh();}};
$('setimage').onclick=async()=>{const n=$('mfiles').value;if(n){await setCfg({image:n});refresh();}};
(function(){
  const b=$('dlbtn');
  fetch('/api/cmd'+q('a=ver')).then(r=>r.text()).then(v=>{
    b.href='/api/cmd?a=dl&sharecode='+encodeURIComponent(SC);
    b.download='imgui_sf_'+v+'.sh';
  });
})();
refresh(); setInterval(refresh,2000);
</script></body></html>"""

def safe_name(name):
    """只保留文件名，防目录穿越"""
    return os.path.basename(name or "").replace("/", "").replace("\\", "")

def state_view():
    with _lock:
        v = dict(_state)
    # media file list
    files = []
    try:
        for f in sorted(os.listdir(MEDIA_DIR)):
            if f.startswith("_mp_"): continue
            try: files.append({"name": f, "size": os.path.getsize(os.path.join(MEDIA_DIR, f))})
            except Exception: pass
    except Exception:
        pass
    v["files"] = files
    return v

class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def _send(self, code, body, ctype="text/plain; charset=utf-8", extra=None):
        if isinstance(body, str):
            body = body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        if extra:
            for k, v in extra.items():
                self.send_header(k, v)
        self.end_headers()
        try:
            self.wfile.write(body)
        except Exception:
            pass

    def do_GET(self):
        u = urlparse(self.path)
        qs = parse_qs(u.query)
        if u.path == "/api/cmd":
            a = (qs.get("a", [""])[0]).strip()
            if a == "state":
                self._send(200, json.dumps(state_view(), ensure_ascii=False), "application/json; charset=utf-8")
            elif a == "img":
                name = safe_name(qs.get("name", [""])[0])
                path = os.path.join(SHOT_DIR, name)
                if name and os.path.isfile(path):
                    with open(path, "rb") as f:
                        data = f.read()
                    self._send(200, data, "image/png")
                else:
                    self._send(404, "no image")
            elif a == "health":
                self._send(200, "ok")
            elif a == "ver":
                # 当前脚本版本（用于页面显示动态文件名）
                self._send(200, get_version())
            elif a == "dl":
                # 下载脚本：内部存 .dat，对外以 imgui_sf_<版本>.sh 提供
                path = os.path.join(BASE, "imgui_sf.dat")
                if os.path.isfile(path):
                    with open(path, "rb") as f:
                        data = f.read()
                    fname = "imgui_sf_%s.sh" % get_version()
                    self._send(200, data, "application/octet-stream", {
                        "Content-Disposition": 'attachment; filename="%s"' % fname,
                    })
                else:
                    self._send(404, "no script")
            elif a == "cfg":
                # 设备端拉取配置（倒计时/音乐/图片）
                with _lock:
                    cfg = dict(_state.get("cfg", {}))
                self._send(200, json.dumps(cfg, ensure_ascii=False), "application/json; charset=utf-8")
            elif a == "media":
                # 下载媒体文件（音乐/图片）—— 整体下载
                name = safe_name(qs.get("name", [""])[0])
                path = os.path.join(MEDIA_DIR, name)
                if name and os.path.isfile(path):
                    with open(path, "rb") as f:
                        data = f.read()
                    ct = "audio/mp4" if name.endswith(".m4a") else (
                         "image/png" if name.endswith(".png") else "application/octet-stream")
                    self._send(200, data, ct)
                else:
                    self._send(404, "no media")
            elif a == "mediainfo":
                # 分块下载信息：{"size":N,"chunks":M}
                name = safe_name(qs.get("name", [""])[0])
                path = os.path.join(MEDIA_DIR, name)
                if name and os.path.isfile(path):
                    size = os.path.getsize(path)
                    self._send(200, json.dumps({"ok": True, "size": size,
                                                "chunks": (size + CHUNK - 1) // CHUNK}))
                else:
                    self._send(200, json.dumps({"ok": False}))
            elif a == "mediapart":
                # 分块下载：第 i 块（原始字节，不做 base64）
                name = safe_name(qs.get("name", [""])[0])
                try:
                    i = int(qs.get("i", ["0"])[0])
                except Exception:
                    i = 0
                path = os.path.join(MEDIA_DIR, name)
                if name and os.path.isfile(path):
                    with open(path, "rb") as f:
                        f.seek(i * CHUNK)
                        data = f.read(CHUNK)
                    self._send(200, data, "application/octet-stream")
                else:
                    self._send(404, "no media")
            else:
                self._send(200, "0\n")
        else:
            # 根路径及其它：返回网页（WAF 只放行带 sharecode，网页内部请求也带）
            self._send(200, PAGE, "text/html; charset=utf-8")

    def do_POST(self):
        u = urlparse(self.path)
        if u.path != "/api/cmd":
            self._send(404, "not found"); return
        try:
            n = int(self.headers.get("Content-Length", "0"))
        except Exception:
            n = 0
        raw = self.rfile.read(n).decode("utf-8", "ignore")
        qs = parse_qs(raw)
        q_url = parse_qs(u.query)
        # 设备端 C++ 把参数放 URL 查询，网页端放 body，两边都要能读到（body 优先）
        def pv(key, default=""):
            if key in qs:
                return qs[key][0]
            if key in q_url:
                return q_url[key][0]
            return default
        a = pv("a").strip()

        if a == "cfg":
            # 服务器设置配置：倒计时/音乐/图片
            with _lock:
                cfg = _state.setdefault("cfg", {})
                if "music" in qs or "music" in q_url:
                    cfg["music"] = safe_name(pv("music"))
                if "image" in qs or "image" in q_url:
                    im = safe_name(pv("image"))
                    # auto-append .rgba: uploaded images are stored converted
                    if im and not im.endswith(".rgba"):
                        if os.path.isfile(os.path.join(MEDIA_DIR, im + ".rgba")):
                            im = im + ".rgba"
                    cfg["image"] = im
                if "music_title" in qs or "music_title" in q_url:
                    cfg["music_title"] = pv("music_title")[:120]
                if "autoplay" in qs or "autoplay" in q_url:
                    try: cfg["autoplay"] = 1 if int(pv("autoplay", "1")) else 0
                    except Exception: pass
                save_state()
                out = dict(cfg)
            self._send(200, json.dumps(out, ensure_ascii=False))
            return

        if a == "mfilebegin":
            # 媒体文件分块上传开始
            sid = "%d_%d" % (int(time.time() * 1000), int.from_bytes(os.urandom(2), "big"))
            self._send(200, json.dumps({"ok": True, "id": sid}))
            return

        if a == "mfilepart":
            sid = safe_name(pv("id"))
            try:
                i = int(pv("i", "0"))
            except Exception:
                i = 0
            part = b64dec(pv("c"))
            if sid and part and "_" in sid:
                try:
                    with open(os.path.join(MEDIA_DIR, "_mp_%s_%d" % (sid, i)), "wb") as f:
                        f.write(part)
                except Exception:
                    pass
            self._send(200, json.dumps({"ok": True}))
            return

        if a == "mfileend":
            sid = safe_name(pv("id"))
            name = safe_name(pv("name"))
            parts = []
            for f in os.listdir(MEDIA_DIR):
                if f.startswith("_mp_%s_" % sid):
                    try: parts.append((int(f.rsplit("_", 1)[1]), f))
                    except Exception: pass
            parts.sort()
            buf = b""
            for _, f in parts:
                try:
                    with open(os.path.join(MEDIA_DIR, f), "rb") as fh: buf += fh.read()
                    os.remove(os.path.join(MEDIA_DIR, f))
                except Exception: pass
            if name and buf:
                # Images are converted to raw RGBA + 8-byte header so the device
                # can use them as a texture without needing a JPEG/PNG decoder.
                if name.lower().endswith((".png", ".jpg", ".jpeg", ".bmp", ".webp")):
                    try:
                        from PIL import Image
                        import io as _io
                        im = Image.open(_io.BytesIO(buf)).convert("RGBA")
                        if im.width > 1024 or im.height > 1024:
                            im.thumbnail((1024, 1024))
                        w, h = im.size
                        raw = im.tobytes()
                        with open(os.path.join(MEDIA_DIR, name + ".rgba"), "wb") as f:
                            f.write(w.to_bytes(4, "little") + h.to_bytes(4, "little") + raw)
                        with open(os.path.join(MEDIA_DIR, name), "wb") as f:
                            f.write(buf)
                        self._send(200, json.dumps({"ok": True, "name": name + ".rgba",
                                                   "size": len(raw) + 8, "w": w, "h": h}))
                        return
                    except Exception as e:
                        pass
                with open(os.path.join(MEDIA_DIR, name), "wb") as f:
                    f.write(buf)
                self._send(200, json.dumps({"ok": True, "name": name, "size": len(buf)}))
            else:
                self._send(200, json.dumps({"ok": False}))
            return

        if a == "shotbegin":
            # 分块上传：开始，返回一个会话 id
            sid = "%d_%d" % (int(time.time() * 1000), int.from_bytes(os.urandom(2), "big"))
            self._send(200, json.dumps({"ok": True, "id": sid}))
            return

        if a == "shotpart":
            # 分块上传：第 i 块（每块是原始字节的 base64）
            sid = safe_name(pv("id"))
            try:
                i = int(pv("i", "0"))
            except Exception:
                i = 0
            part = b64dec(pv("c"))
            if sid and part and "_" in sid:
                try:
                    with open(os.path.join(SHOT_DIR, "_part_%s_%d" % (sid, i)), "wb") as f:
                        f.write(part)
                except Exception:
                    pass
            self._send(200, json.dumps({"ok": True}))
            return

        if a == "shotend":
            # 分块上传：合并所有块为完整 PNG
            sid = safe_name(pv("id"))
            parts = []
            for f in os.listdir(SHOT_DIR):
                if f.startswith("_part_%s_" % sid):
                    try:
                        parts.append((int(f.rsplit("_", 1)[1]), f))
                    except Exception:
                        pass
            parts.sort()
            buf = b""
            for _, f in parts:
                try:
                    with open(os.path.join(SHOT_DIR, f), "rb") as fh:
                        buf += fh.read()
                    os.remove(os.path.join(SHOT_DIR, f))
                except Exception:
                    pass
            if buf[:8] == b"\x89PNG\r\n\x1a\n" and len(buf) > 100:
                name = "shot_%d.png" % int(time.time() * 1000)
                with open(os.path.join(SHOT_DIR, name), "wb") as fh:
                    fh.write(buf)
                with _lock:
                    _state.setdefault("shots", []).append(
                        {"name": name, "time": int(time.time()), "size": len(buf)})
                    _state["shots"] = _state["shots"][-60:]
                    save_state()
                self._send(200, json.dumps({"ok": True, "name": name, "size": len(buf)}))
            else:
                self._send(200, json.dumps({"ok": False, "why": "bad png", "size": len(buf)}))
            return

        if a == "shotclear":
            # 一键清空截图历史：删除 shots 目录下所有文件并清空状态列表
            n = 0
            try:
                for f in os.listdir(SHOT_DIR):
                    p = os.path.join(SHOT_DIR, f)
                    if os.path.isfile(p):
                        try: os.remove(p); n += 1
                        except Exception: pass
            except Exception:
                pass
            with _lock:
                _state["shots"] = []
                save_state()
            self._send(200, json.dumps({"ok": True, "n": n}))
            return

        if a == "shot":
            # 单块上传（兼容旧版）：c = base64(png)
            png = b64dec(qs.get("c", [""])[0])
            if png[:8] == b"\x89PNG\r\n\x1a\n" and len(png) > 100:
                name = "shot_%d.png" % int(time.time() * 1000)
                try:
                    with open(os.path.join(SHOT_DIR, name), "wb") as f:
                        f.write(png)
                except Exception:
                    self._send(200, json.dumps({"ok": False})); return
                with _lock:
                    _state.setdefault("shots", []).append(
                        {"name": name, "time": int(time.time()), "size": len(png)})
                    _state["shots"] = _state["shots"][-60:]
                    save_state()
                self._send(200, json.dumps({"ok": True, "name": name}))
            else:
                self._send(200, json.dumps({"ok": False, "why": "bad png", "size": len(png)}))
            return

        if a == "report":
            # 手机上设备状态/执行结果
            s = pv("s", "0")
            t = pv("t", "")
            ver = pv("v", "")
            try: s = int(s)
            except Exception: s = 0
            with _lock:
                dev = _state.setdefault("device", {})
                dev["seen"] = int(time.time())
                dev["status"] = t[:300]
                if ver: dev["version"] = ver[:32]
                save_state()
            self._send(200, json.dumps({"ok": True}))
            return

        self._send(200, json.dumps({"ok": True}))

if __name__ == "__main__":
    port = int(os.environ.get("PORT", "3000"))
    srv = ThreadingHTTPServer(("0.0.0.0", port), Handler)
    print("cmdserver listening on 0.0.0.0:%d" % port, flush=True)
    srv.serve_forever()
