// server.cpp — servidor HTTP mínimo + shell del navegador (canvas + eventos)
#include "server.hpp"
#include "util.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <string>
#include <vector>
#include <thread>
#include <atomic>
#include <chrono>

#include "netcompat.hpp"   // sockets POSIX/Winsock
#include <signal.h>

namespace jp {

// ======================== shell HTML ========================
static const char* SHELL = R"HTML(<!DOCTYPE html>
<html lang="es">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>JPBrowser</title>
<style>
  * { margin:0; padding:0; box-sizing:border-box; }
  html, body { width:100%; height:100%; overflow:hidden; background:#181a1e;
    font-family: system-ui, sans-serif; }
  #wrap { position:relative; width:100%; height:100%; }
  #screen { position:absolute; top:0; left:0; width:100%; height:100%;
    image-rendering: auto; cursor: default; }
  #overlay { position:absolute; top:0; left:0; width:100%; height:100%;
    outline:none; }
  #boot { position:absolute; inset:0; display:flex; align-items:center;
    justify-content:center; color:#8ab4f8; font-size:15px; letter-spacing:.5px;
    background:#181a1e; z-index:5; transition:opacity .3s; }
  #boot.hide { opacity:0; pointer-events:none; }
  #err { position:absolute; inset:0; display:none; align-items:center;
    justify-content:center; color:#f28b82; font-size:14px; z-index:6;
    background:rgba(24,26,30,.94); text-align:center; padding:20px; }
</style>
</head>
<body>
<div id="wrap">
  <img id="screen" alt="" draggable="false">
  <div id="overlay" tabindex="0"></div>
  <div id="boot">Inicializando JPBrowser…</div>
  <div id="err"></div>
</div>
<script>
(function(){
  const screen = document.getElementById('screen');
  const overlay = document.getElementById('overlay');
  const boot = document.getElementById('boot');
  const err = document.getElementById('err');

  let seq = 0;            // versión del último frame recibido
  let busy = false;
  let pending = false;
  let alive = true;
  let W = 1280, H = 800;  // tamaño lógico del frame (se sincroniza)

  function showError(msg){
    err.style.display = 'flex';
    err.textContent = msg;
  }

  // ---- envío de eventos ----
  function send(obj){
    return fetch('/input', {
      method:'POST',
      headers:{'Content-Type':'application/json'},
      body: JSON.stringify(obj)
    }).catch(()=>{});
  }

  function scaleXY(clientX, clientY){
    const r = screen.getBoundingClientRect();
    const x = (clientX - r.left) * (W / r.width);
    const y = (clientY - r.top) * (H / r.height);
    return [x, y];
  }

  overlay.addEventListener('mousemove', e=>{
    const [x,y] = scaleXY(e.clientX, e.clientY);
    send({type:'mousemove', x, y});
  });
  overlay.addEventListener('mousedown', e=>{
    overlay.focus();
    const [x,y] = scaleXY(e.clientX, e.clientY);
    send({type:'mousedown', x, y, button:e.button});
    e.preventDefault();
  });
  overlay.addEventListener('mouseup', e=>{
    const [x,y] = scaleXY(e.clientX, e.clientY);
    send({type:'mouseup', x, y, button:e.button});
  });
  overlay.addEventListener('wheel', e=>{
    const [x,y] = scaleXY(e.clientX, e.clientY);
    // deltaY es negativo al girar arriba; el motor usa dy>0 para subir
    send({type:'wheel', x, y, dy: -e.deltaY, dx: -e.deltaX});
    e.preventDefault();
  }, {passive:false});
  overlay.addEventListener('contextmenu', e=>e.preventDefault());

  overlay.addEventListener('keydown', e=>{
    send({type:'keydown', key:e.key, code:e.code,
          ctrl:e.ctrlKey, shift:e.shiftKey, alt:e.altKey, meta:e.metaKey});
    // prevenir comportamientos del shell que chocan con el navegador
    const block = ['Tab','Backspace','F5','F6','F11','F12'];
    if(e.key==='F12') return; // devtools
    if(['Tab','Backspace','F5','F6','Home','End','PageUp','PageDown',
        'ArrowUp','ArrowDown','ArrowLeft','ArrowRight',' ','.'].includes(e.key) ||
       e.ctrlKey || e.altKey){
      if(e.key!=='F12') e.preventDefault();
    }
    // caracteres imprimibles → evento text (cuando no es ctrl/meta)
    if(e.key.length===1 && !e.ctrlKey && !e.metaKey && !e.altKey){
      send({type:'text', text:e.key});
    }
    if(e.key==='Enter' || e.key==='Backspace' || e.key==='Delete'){
      // también van como keydown arriba
    }
  });
  overlay.addEventListener('keyup', e=>{
    send({type:'keyup', key:e.key, code:e.code,
          ctrl:e.ctrlKey, shift:e.shiftKey, alt:e.altKey, meta:e.metaKey});
  });

  // resize
  let resizeTimer = null;
  function sendResize(){
    W = Math.max(400, window.innerWidth);
    H = Math.max(300, window.innerHeight);
    send({type:'resize', w:W, h:H});
  }
  window.addEventListener('resize', ()=>{
    clearTimeout(resizeTimer);
    resizeTimer = setTimeout(sendResize, 120);
  });

  // ---- bucle de frames (long-poll) ----
  async function pump(){
    while(alive){
      try{
        const r = await fetch('/frame?since=' + seq, {cache:'no-store'});
        if(r.status===204){ continue; } // sin cambios aún
        if(!r.ok){ await new Promise(z=>setTimeout(z,500)); continue; }
        const v = parseInt(r.headers.get('X-Frame-Version')||'0',10);
        const cw = parseInt(r.headers.get('X-Frame-W')||'0',10);
        const ch = parseInt(r.headers.get('X-Frame-H')||'0',10);
        const cur = r.headers.get('X-Cursor')||'default';
        const blob = await r.blob();
        const url = URL.createObjectURL(blob);
        const prev = screen.src;
        screen.src = url;
        if(prev && prev.startsWith('blob:')) URL.revokeObjectURL(prev);
        if(cw>0){ W=cw; H=ch; }
        screen.style.cursor = cur;
        seq = v;
        boot.classList.add('hide');
      }catch(ex){
        await new Promise(z=>setTimeout(z,700));
      }
    }
  }

  // foco inicial
  overlay.focus();
  sendResize();
  pump();
})();
</script>
</body>
</html>)HTML";

// ======================== parsing de entrada ========================
static std::string json_get_string(const std::string& body, const std::string& key, const std::string& def=""){
  std::string pat = "\"" + key + "\"";
  size_t p = body.find(pat);
  if(p==std::string::npos) return def;
  p = body.find(':', p+pat.size());
  if(p==std::string::npos) return def;
  p++;
  while(p<body.size() && (body[p]==' '||body[p]=='\t')) p++;
  if(p>=body.size()) return def;
  if(body[p]=='"'){
    p++;
    std::string out;
    while(p<body.size() && body[p]!='"'){
      if(body[p]=='\\' && p+1<body.size()){
        char n = body[p+1];
        if(n=='n') out+='\n';
        else if(n=='t') out+='\t';
        else if(n=='r') out+='\r';
        else if(n=='u' && p+5<body.size()){
          // básico: skip
          out += '?'; p += 4;
        } else out += n;
        p += 2;
      } else out += body[p++];
    }
    return out;
  }
  // número o bool
  size_t start = p;
  while(p<body.size() && body[p]!=',' && body[p]!='}' && body[p]!=' ') p++;
  return body.substr(start, p-start);
}
static double json_get_number(const std::string& body, const std::string& key, double def=0){
  std::string s = json_get_string(body, key, "");
  if(s.empty()) return def;
  char* end=nullptr;
  double v = strtod(s.c_str(), &end);
  return (end && end!=s.c_str()) ? v : def;
}
static bool json_get_bool(const std::string& body, const std::string& key, bool def=false){
  std::string s = json_get_string(body, key, "");
  if(s.empty()) return def;
  return s=="true";
}

static InputEvent parse_event(const std::string& body){
  InputEvent ev;
  std::string type = json_get_string(body, "type");
  ev.x = (float)json_get_number(body, "x");
  ev.y = (float)json_get_number(body, "y");
  ev.dx = (float)json_get_number(body, "dx");
  ev.dy = (float)json_get_number(body, "dy");
  ev.button = (int)json_get_number(body, "button");
  ev.key = json_get_string(body, "key");
  ev.text = json_get_string(body, "text");
  ev.ctrl = json_get_bool(body, "ctrl");
  ev.shift = json_get_bool(body, "shift");
  ev.alt = json_get_bool(body, "alt");
  ev.meta = json_get_bool(body, "meta");
  ev.w = (int)json_get_number(body, "w");
  ev.h = (int)json_get_number(body, "h");
  if(type=="mousemove") ev.type=InputEvent::MouseMove;
  else if(type=="mousedown") ev.type=InputEvent::MouseDown;
  else if(type=="mouseup") ev.type=InputEvent::MouseUp;
  else if(type=="wheel") ev.type=InputEvent::Wheel;
  else if(type=="keydown") ev.type=InputEvent::KeyDown;
  else if(type=="keyup") ev.type=InputEvent::KeyUp;
  else if(type=="text") ev.type=InputEvent::Text;
  else if(type=="resize") ev.type=InputEvent::Resize;
  else ev.type=InputEvent::MouseMove;
  return ev;
}

// ======================== HTTP ========================
static bool send_all(int fd, const void* data, size_t n){
  const char* p = (const char*)data;
  size_t off = 0;
  while(off < n){
    ssize_t r = ::send(fd, p+off, (int)std::min(n-off, (size_t)1<<30), JP_NOSIGNAL);
    if(r <= 0) return false;
    off += (size_t)r;
  }
  return true;
}

static bool send_response(int fd, int status, const char* reason,
                          const std::string& content_type,
                          const std::vector<uint8_t>& body,
                          const std::string& extra_headers = ""){
  char hdr[1024];
  int n = snprintf(hdr, sizeof hdr,
    "HTTP/1.1 %d %s\r\n"
    "Content-Type: %s\r\n"
    "Content-Length: %zu\r\n"
    "Cache-Control: no-store\r\n"
    "Access-Control-Allow-Origin: *\r\n"
    "%s"
    "Connection: close\r\n\r\n",
    status, reason, content_type.c_str(), body.size(), extra_headers.c_str());
  if(!send_all(fd, hdr, (size_t)n)) return false;
  if(!body.empty()) return send_all(fd, body.data(), body.size());
  return true;
}

static bool send_response_str(int fd, int status, const char* reason,
                              const std::string& content_type,
                              const std::string& body,
                              const std::string& extra_headers = ""){
  std::vector<uint8_t> b(body.begin(), body.end());
  return send_response(fd, status, reason, content_type, b, extra_headers);
}

static bool read_request(int fd, std::string& method, std::string& path, std::string& body){
  std::string buf;
  buf.reserve(8192);
  // leer hasta \r\n\r\n
  size_t header_end = std::string::npos;
  char tmp[4096];
  while((header_end = buf.find("\r\n\r\n")) == std::string::npos){
    ssize_t r = ::recv(fd, tmp, sizeof tmp, 0);
    if(r <= 0) return false;
    buf.append(tmp, (size_t)r);
    if(buf.size() > 1<<20) return false;
  }
  // método y path
  size_t sp1 = buf.find(' ');
  size_t sp2 = buf.find(' ', sp1+1);
  if(sp1==std::string::npos || sp2==std::string::npos) return false;
  method = buf.substr(0, sp1);
  path = buf.substr(sp1+1, sp2-sp1-1);

  // Content-Length
  size_t cl_pos = buf.find("Content-Length:");
  if(cl_pos==std::string::npos) cl_pos = buf.find("content-length:");
  size_t body_start = header_end + 4;
  if(cl_pos != std::string::npos && cl_pos < header_end){
    size_t eol = buf.find("\r\n", cl_pos);
    std::string cl = trim(buf.substr(cl_pos + 15, eol - cl_pos - 15));
    long len = atol(cl.c_str());
    while((long)(buf.size() - body_start) < len){
      ssize_t r = ::recv(fd, tmp, sizeof tmp, 0);
      if(r <= 0) break;
      buf.append(tmp, (size_t)r);
    }
    body = buf.substr(body_start, (size_t)std::max(0L, len));
  } else {
    body.clear();
  }
  return true;
}

void run_server(BrowserEngine& engine, int port){
  jpnet::init();
#ifdef SIGPIPE
  signal(SIGPIPE, SIG_IGN);   // Windows no tiene SIGPIPE
#endif

  int srv = (int)::socket(AF_INET, SOCK_STREAM, 0);
  if(srv < 0){ perror("socket"); return; }
  int one = 1;
  setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, (const char*)&one, sizeof one);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons((uint16_t)port);
  if(bind(srv, (sockaddr*)&addr, sizeof addr) < 0){ perror("bind"); jpnet::closesock(srv); return; }
  if(listen(srv, 64) < 0){ perror("listen"); jpnet::closesock(srv); return; }
  printf("JPBrowser — interfaz en http://localhost:%d\n", port);
  printf("Abriendo la interfaz en tu navegador…\n");
  printf("(Si no se abre, visita esa URL a mano. Cierra esta ventana para detener.)\n");
  fflush(stdout);

  // abrir el navegador del sistema con la interfaz (shell web)
  {
    std::string url = "http://localhost:" + to_str((long)port);
#ifdef _WIN32
    std::string cmd = "cmd /c start \"\" \"" + url + "\"";
#else
    std::string cmd = "xdg-open \"" + url + "\" >/dev/null 2>&1 &";
#endif
    (void)std::system(cmd.c_str());  // si falla, el mensaje de arriba basta
  }

  // render loop en background: mantiene el frame al día
  std::thread([&engine]{
    using namespace std::chrono;
    while(true){
      engine.render_if_dirty();
      std::this_thread::sleep_for(milliseconds(16));
    }
  }).detach();

  auto t_start = std::chrono::steady_clock::now();

  while(true){
    sockaddr_in cli{};
    socklen_t cl = sizeof cli;
    int fd = (int)accept(srv, (sockaddr*)&cli, &cl);
    if(fd < 0) continue;

    // timeout de lectura
    jpnet::rcv_timeout(fd, 8000);

    std::thread([fd, &engine, t_start]{
      std::string method, path, body;
      if(!read_request(fd, method, path, body)){
        jpnet::closesock(fd); return;
      }
      // quitar query
      std::string query;
      auto qpos = path.find('?');
      std::string pure_path = path;
      if(qpos != std::string::npos){
        query = path.substr(qpos+1);
        pure_path = path.substr(0, qpos);
      }

      if(method=="GET" && (pure_path=="/" || pure_path=="/index.html")){
        send_response_str(fd, 200, "OK", "text/html; charset=utf-8", SHELL);
      }
      else if(pure_path=="/frame"){
        // long-poll: esperar hasta que la versión supere `since`
        uint64_t since = 0;
        auto spos = query.find("since=");
        if(spos != std::string::npos)
          since = strtoull(query.c_str()+spos+6, nullptr, 10);

        uint64_t ver = engine.frame_version();
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(25000);
        while(ver <= since && std::chrono::steady_clock::now() < deadline){
          std::this_thread::sleep_for(std::chrono::milliseconds(30));
          ver = engine.frame_version();
          // si hay renders pendientes, forzar
          engine.render_if_dirty();
          ver = engine.frame_version();
        }
        if(ver <= since){
          send_response(fd, 204, "No Content", "text/plain", {});
        } else {
          auto png = engine.snapshot_png();
          std::string hdr =
            "X-Frame-Version: " + to_str((long)ver) + "\r\n" +
            "X-Frame-W: " + to_str((long)engine.width()) + "\r\n" +
            "X-Frame-H: " + to_str((long)engine.height()) + "\r\n" +
            "X-Cursor: " + engine.cursor() + "\r\n";
          send_response(fd, 200, "OK", "image/png", png, hdr);
        }
      }
      else if(method=="POST" && pure_path=="/input"){
        InputEvent ev = parse_event(body);
        engine.handle(ev);
        engine.render_if_dirty();
        send_response_str(fd, 200, "OK", "application/json", "{\"ok\":true}");
      }
      else if(pure_path=="/health"){
        send_response_str(fd, 200, "OK", "text/plain", engine.debug_info());
      }
      else {
        send_response_str(fd, 404, "Not Found", "text/plain", "Not found");
      }
      jpnet::closesock(fd);
    }).detach();
  }
}

} // namespace jp
