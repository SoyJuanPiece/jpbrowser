// engine.cpp — implementación del motor: navegación, chrome dibujado a mano, input
#include "engine.hpp"
#include "http.hpp"
#include "url.hpp"
#include "util.hpp"
#include "paint.hpp"
#include "image.hpp"
#ifdef _WIN32
#include <windows.h>
#endif
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <condition_variable>
#include <chrono>
#include <atomic>
#include <thread>
#include <unordered_map>
#include <functional>

namespace jp {

// JPB_TIMING=1 → tiempos por fase de carga en stderr (diagnóstico de lentitud)
static bool timing_on(){ static const bool on = getenv("JPB_TIMING") != nullptr; return on; }
static double ms_since(std::chrono::steady_clock::time_point t){
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

// ======================== charset ========================
std::string to_utf8(const std::string& data, const std::string& charset){
  std::string cs = to_lower(charset);
  if(cs.empty() || cs=="utf-8" || cs=="utf8" || cs=="us-ascii" || cs=="ascii")
    return data;
  if(cs=="iso-8859-1" || cs=="latin1" || cs=="latin-1" || cs=="windows-1252" || cs=="cp1252"){
    std::string out; out.reserve(data.size()*2);
    for(unsigned char c : data){
      if(c < 0x80) out.push_back((char)c);
      else if(c < 0xA0){
        // windows-1252 especiales
        static const char* map[32] = {
          "\xE2\x80\x9A","\xC6\x92","\xE2\x80\x9E","\xE2\x80\xA6","\xE2\x80\xA0","\xE2\x80\xA1",
          "\xCB\x86","\xE2\x80\xB0","\xC5\xA0","\xE2\x80\xB9","\xC5\x92","\xC5\x8D","\xE2\x80\x9D",
          "\xE2\x80\x9E","\xE2\x80\xA2","\xE2\x80\x93","\xE2\x80\x94","\xCB\x9C","\xE2\x84\xA2",
          "\xC5\xA1","\xE2\x80\xBA","\xC5\x93","\xC5\xB0","\xC5\xB8","\xC5\x91","\xC5\x95",
          "\xE2\x80\x98","\xE2\x80\x99","\xE2\x80\x9C","\xE2\x80\x9D","\xE2\x80\xA2","\xE2\x80\x93" };
        out += map[c-0x80];
      } else {
        out.push_back((char)c); // latin-1 directo
      }
    }
    return out;
  }
  // otros: intentar tal cual
  return data;
}

// ======================== ajustes persistentes ========================
// Un archivo de texto plano (clave=valor). El motor propio no tiene
// formularios, así que la página de Ajustes usa enlaces about:settings?...
// que aplican el cambio al navegar; aquí solo se lee y se escribe.
static std::string settings_path(){
  std::string dir, path;
#ifdef _WIN32
  char buf[MAX_PATH];
  if(GetEnvironmentVariableA("APPDATA", buf, MAX_PATH) == 0) return {};
  dir = std::string(buf) + "\\JPBrowser";
  CreateDirectoryA(dir.c_str(), nullptr);
  path = dir + "\\settings.txt";
#else
  const char* home = std::getenv("HOME");
  if(!home) return {};
  dir = std::string(home) + "/.config/jpbrowser";
  std::filesystem::create_directories(dir);
  path = dir + "/settings.txt";
#endif
  return path;
}

void BrowserEngine::load_settings(){
  std::string path = settings_path();
  if(path.empty()) return;
  std::ifstream f(path);
  if(!f) return;
  std::string line;
  while(std::getline(f, line)){
    auto eq = line.find('=');
    if(eq == std::string::npos) continue;
    std::string k = line.substr(0, eq), v = line.substr(eq + 1);
    while(!v.empty() && (v.back()=='\r'||v.back()==' ')) v.pop_back();
    if(k == "adblock") settings.adblock = (v != "0");
    else if(k == "dnt") settings.dnt = (v != "0");
    else if(k == "suspend_secs"){
      try { settings.suspend_secs = std::max(0, std::stoi(v)); } catch(...) {}
    }
  }
  publish_settings();
}

void BrowserEngine::save_settings() const {
  std::string path = settings_path();
  if(path.empty()) return;
  std::ofstream f(path, std::ios::trunc);
  if(!f) return;
  f << "adblock=" << (settings.adblock ? 1 : 0) << "\n";
  f << "dnt=" << (settings.dnt ? 1 : 0) << "\n";
  f << "suspend_secs=" << settings.suspend_secs << "\n";
}

Settings BrowserEngine::settings_snapshot() const {
  // sin lock: el hilo de UI lo consulta en cada vuelta del bucle y un fetch
  // largo (que retiene mu) no debe congelar la ventana.
  Settings s;
  int bits = cfg_bits.load();
  s.adblock = (bits & 1) != 0;
  s.dnt = (bits & 2) != 0;
  s.suspend_secs = cfg_suspend.load();
  return s;
}

void BrowserEngine::publish_settings(){
  cfg_bits.store((settings.adblock ? 1 : 0) | (settings.dnt ? 2 : 0));
  cfg_suspend.store(settings.suspend_secs);
}

// ======================== construcción ========================
BrowserEngine::BrowserEngine(){
  frame.resize(vw, vh);
  frame.clear(Color{32,33,36,255});
  auto t = std::make_unique<Tab>();
  tabs.push_back(std::move(t));
  load_bookmarks();
  load_settings();
  // página de inicio
  load("about:start");
}

void BrowserEngine::load_bookmarks(){
  bookmarks.clear();
  std::string path;
#ifdef _WIN32
  char buf[MAX_PATH];
  if(GetEnvironmentVariableA("APPDATA", buf, MAX_PATH) > 0)
    path = std::string(buf) + "\\JPBrowser\\bookmarks.txt";
#else
  const char* home = std::getenv("HOME");
  if(home) path = std::string(home) + "/.config/jpbrowser/bookmarks.txt";
#endif
  if(path.empty()) return;
  std::ifstream f(path);
  if(!f) return;
  std::string line;
  while(std::getline(f, line)){
    if(line.empty()) continue;
    size_t tabpos = line.find('\t');
    Bookmark b;
    if(tabpos == std::string::npos){ b.title = line; b.url = line; }
    else { b.title = line.substr(0, tabpos); b.url = line.substr(tabpos+1); }
    if(!b.url.empty()) bookmarks.push_back(b);
  }
}

void BrowserEngine::save_bookmarks() const {
  std::string dir, path;
#ifdef _WIN32
  char buf[MAX_PATH];
  if(GetEnvironmentVariableA("APPDATA", buf, MAX_PATH) == 0) return;
  dir = std::string(buf) + "\\JPBrowser";
  path = dir + "\\bookmarks.txt";
  CreateDirectoryA(dir.c_str(), nullptr);
#else
  const char* home = std::getenv("HOME");
  if(!home) return;
  dir = std::string(home) + "/.config/jpbrowser";
  path = dir + "/bookmarks.txt";
  std::filesystem::create_directories(dir);
#endif
  std::ofstream f(path, std::ios::trunc);
  if(!f) return;
  for(const auto& b : bookmarks){
    std::string title = b.title, url = b.url;
    for(char& c : title) if(c=='\t'||c=='\n'||c=='\r') c=' ';
    for(char& c : url) if(c=='\t'||c=='\n'||c=='\r') c=' ';
    f << title << '\t' << url << '\n';
  }
}

void BrowserEngine::add_bookmark(const std::string& title, const std::string& url){
  if(url.empty()) return;
  for(const auto& b : bookmarks) if(b.url == url) return;
  Bookmark b; b.title = title.empty() ? url : title; b.url = url;
  bookmarks.push_back(b);
  save_bookmarks();
  dirty = true;
  notify_frame();
}

void BrowserEngine::remove_bookmark(size_t idx){
  if(idx >= bookmarks.size()) return;
  bookmarks.erase(bookmarks.begin() + idx);
  save_bookmarks();
  dirty = true;
  notify_frame();
}

Tab* BrowserEngine::tab(){
  if(active_tab < 0 || active_tab >= (int)tabs.size()) active_tab = 0;
  return tabs[active_tab].get();
}
const Tab* BrowserEngine::tab() const {
  if(active_tab < 0 || active_tab >= (int)tabs.size()) return tabs.empty()?nullptr:tabs[0].get();
  return tabs[active_tab].get();
}

std::string BrowserEngine::resolve(const std::string& base, const std::string& ref) const {
  return Url::resolve(base, ref);
}

// ======================== página de inicio (HTML interno) ========================
static const char* START_PAGE = R"HTML(<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<title>JPBrowser — Inicio</title>
<style>
* { box-sizing: border-box; }
body {
  margin: 0; padding: 0;
  background-color: #14161b;
  color: #e6e9ef;
  font-family: "DejaVu Sans", Arial, sans-serif;
}
.hero { text-align: center; padding-top: 76px; padding-bottom: 10px; }
.logo { font-size: 52px; font-weight: bold; letter-spacing: 1px; color: #e6e9ef; }
.logo .b { color: #8ab4f8; }
.tag { color: #9aa0a6; font-size: 15px; margin-top: 10px; }
.search { max-width: 560px; margin: 30px auto 0; padding: 0 24px; }
.search-box {
  background-color: #1c2028; border: 1px solid #2c333f; border-radius: 10px;
  padding: 14px 20px; color: #9aa0a6; font-size: 15px; text-align: center;
}
.sect { max-width: 780px; margin: 34px auto 0; padding: 0 24px; font-size: 14px; color: #9aa0a6; font-weight: normal; }
.cards {
  max-width: 780px; margin: 14px auto 46px; padding: 0 24px;
  display: flex; flex-wrap: wrap; gap: 12px; justify-content: center;
}
.card {
  background-color: #1c2028; border: 1px solid #2c333f; border-radius: 10px;
  padding: 16px 8px 14px; width: 92px; text-align: center;
}
.ico {
  width: 36px; height: 36px; line-height: 36px; border-radius: 50%;
  background-color: #2b3546; color: #8ab4f8; font-weight: bold; font-size: 15px;
  margin: 0 auto 8px;
}
.card a { color: #8ab4f8; text-decoration: none; font-size: 13px; }
.note { text-align: center; color: #767c85; font-size: 12px; padding-bottom: 40px; }
</style>
</head>
<body>
<div class="hero">
  <div class="logo">JP<span class="b">Browser</span></div>
  <div class="tag">motor web escrito desde cero · C++20 · sin Chromium</div>
</div>
<div class="search"><div class="search-box">Escribe una dirección o búsqueda en la barra superior…</div></div>
<h2 class="sect">Sitios de prueba</h2>
<div class="cards">
  <div class="card"><div class="ico">G</div><a href="https://github.com">GitHub</a></div>
  <div class="card"><div class="ico">E</div><a href="https://example.com">Example</a></div>
  <div class="card"><div class="ico">H</div><a href="https://news.ycombinator.com">Hacker</a></div>
  <div class="card"><div class="ico">M</div><a href="https://developer.mozilla.org">MDN</a></div>
  <div class="card"><div class="ico">P</div><a href="about:test">Prueba</a></div>
  <div class="card"><div class="ico">B</div><a href="about:blank">Blanco</a></div>
  <div class="card"><div class="ico">A</div><a href="about:settings">Ajustes</a></div>
</div>
<div class="note">motor propio: HTML · CSS · layout · fuentes · imágenes · red — todo desde cero</div>
</body>
</html>)HTML";

static const char* TEST_PAGE = R"HTML(<!DOCTYPE html>
<html>
<head><meta charset="utf-8"><title>Página de prueba</title>
<style>
body { font-family: sans-serif; margin: 24px; color: #202124; background: #fff; }
h1 { color: #1a73e8; border-bottom: 2px solid #e8eaed; padding-bottom: 8px; }
h2 { color: #5f6368; }
p { line-height: 1.6; font-size: 15px; }
.box { background: #e8f0fe; border: 1px solid #d2e3fc; border-radius: 8px; padding: 14px 18px; margin: 14px 0; }
.row { display: flex; gap: 12px; margin: 16px 0; }
.item { background: #fce8e6; border: 1px solid #f6cbc6; border-radius: 8px; padding: 12px; flex: 1; }
code, pre { font-family: monospace; background: #f1f3f4; border-radius: 4px; }
code { padding: 2px 6px; }
pre { padding: 12px; overflow: auto; border: 1px solid #e0e0e0; }
ul { line-height: 1.8; }
.red { color: #d93025; font-weight: bold; }
.big { font-size: 28px; color: #188038; }
</style>
</head>
<body>
<h1>Prueba del motor JPBrowser</h1>
<p>Esta página fue <b>parseada, compuesta y rasterizada</b> por nuestro propio motor:
tokenizer HTML, parser CSS, cascada de estilos, layout de bloques e inline, y render con fuentes TrueType.</p>
<div class="box"><b>Cascada y especificidad</b>: esta caja usa <code>background</code>, <code>border</code> y <code>border-radius</code>.</div>
<h2>Layout flex</h2>
<div class="row">
  <div class="item">Item 1<br><span class="red">flex: 1</span></div>
  <div class="item">Item 2<br><span class="red">flex: 1</span></div>
  <div class="item">Item 3<br><span class="red">flex: 1</span></div>
</div>
<h2>Listas y énfasis</h2>
<ul>
  <li>Texto con <i>cursiva</i>, <b>negrita</b>, <u>subrayado</u> y <span class="red">color</span></li>
  <li>Código: <code>int main() { return 0; }</code></li>
  <li>Tamaño grande: <span class="big">32px verde</span></li>
</ul>
<h2>Bloque de código</h2>
<pre>function fib(n) {
  if (n &lt; 2) return n;
  return fib(n-1) + fib(n-2);
}</pre>
<p>Enlace de prueba: <a href="https://github.com">github.com</a> y <a href="about:start">volver al inicio</a>.</p>
<h2>Colores y texto</h2>
<p><span style="color:#1a73e8">Azul</span> ·
<span style="color:#d93025">Rojo</span> ·
<span style="color:#188038">Verde</span> ·
<span style="color:#f9ab00">Ámbar</span> ·
<span style="font-size:20px">20px</span> ·
<span style="font-size:12px">12px</span></p>
</body></html>)HTML";

// ======================== navegación ========================
static std::string read_file_str(const std::string& path){
  std::ifstream f(path, std::ios::binary);
  if(!f) return "";
  return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// "hola mundo" → "hola%20mundo"; sin esto la búsqueda rompía la URL.
static std::string url_encode(const std::string& in){
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  out.reserve(in.size() * 3);
  for(unsigned char c : in){
    if((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
       c == '-' || c == '_' || c == '.' || c == '~') out.push_back((char)c);
    else { out.push_back('%'); out.push_back(hex[c >> 4]); out.push_back(hex[c & 15]); }
  }
  return out;
}

// ======================== página de ajustes ========================
void BrowserEngine::apply_settings_params(const std::string& query){
  size_t i = 0;
  while(i <= query.size()){
    size_t amp = query.find('&', i);
    std::string kv = query.substr(i, amp == std::string::npos ? std::string::npos : amp - i);
    auto eq = kv.find('=');
    std::string k = kv.substr(0, eq);
    std::string v = eq == std::string::npos ? std::string() : kv.substr(eq + 1);
    if(k == "adblock") settings.adblock = (v != "0");
    else if(k == "dnt") settings.dnt = (v != "0");
    else if(k == "suspend"){
      try { settings.suspend_secs = std::max(0, std::stoi(v)); } catch(...) {}
    } else if(k == "clear" && v == "1"){
      clear_data_pending.store(true);
    }
    if(amp == std::string::npos) break;
    i = amp + 1;
  }
  publish_settings();
  save_settings();
}

std::string BrowserEngine::settings_html() const {
  // El motor propio pinta mal los enlaces inline-block con fondo (perdían el
  // texto y se salían de la tarjeta), así que la página usa enlaces en línea
  // normales con el estado actual en negrita.
  auto lk = [](const std::string& label, const std::string& href){
    return std::string("<a href=\"") + href + "\">" + label + "</a>";
  };
  auto row = [](const std::string& name, const std::string& desc, const std::string& opts){
    return std::string("<div class=\"row\"><div class=\"rn\">") + name +
           "</div><div class=\"rd\">" + desc + "</div>" +
           (opts.empty() ? std::string() : "<div class=\"ro\">" + opts + "</div>") +
           "</div>";
  };
  const int sus = settings.suspend_secs;
  std::string priv;
  priv += row("Bloqueador de anuncios",
              "Corta anuncios y rastreadores de terceros antes de que se descarguen.",
              std::string("Ahora: <b>") + (settings.adblock ? "activado" : "desactivado") +
              "</b> · " + (settings.adblock ? lk("Desactivar", "about:settings?adblock=0")
                                            : lk("Activar", "about:settings?adblock=1")));
  priv += row("No rastrear",
              "Envía las cabeceras DNT y Sec-GPC a todos los sitios que visitás.",
              std::string("Ahora: <b>") + (settings.dnt ? "activado" : "desactivado") +
              "</b> · " + (settings.dnt ? lk("Desactivar", "about:settings?dnt=0")
                                        : lk("Activar", "about:settings?dnt=1")));
  priv += row("Datos de navegación",
              "Borra caché, cookies e historial de la vista Chromium.",
              lk("Borrar ahora", "about:settings?clear=1"));

  std::string perf;
  perf += row("Suspender páginas inactivas",
              "Al minimizar la ventana se libera la memoria de la página; al volver se recarga sola.",
              "Ahora: <b>" +
              std::string(sus == 0 ? "nunca" :
                          sus == 60 ? "1 minuto" :
                          sus == 300 ? "5 minutos" :
                          sus == 600 ? "10 minutos" : to_str((long)sus) + " segundos") +
              "</b> · " + lk("1 min", "about:settings?suspend=60") + " · " +
              lk("5 min", "about:settings?suspend=300") + " · " +
              lk("10 min", "about:settings?suspend=600") + " · " +
              lk("Nunca", "about:settings?suspend=0"));

  std::string ext;
  ext += row("Extensiones desempaquetadas",
              "Copiá la carpeta de la extensión (con su manifest.json) en "
              "<code>%APPDATA%\\JPBrowser\\extensions</code> y reiniciá JPBrowser. "
              "Se cargan todas las que encuentre.",
              "Esta carpeta se crea sola al arrancar.");

  std::string html = R"HTML(<!DOCTYPE html>
<html><head><meta charset="utf-8"><title>Ajustes</title>
<style>
* { box-sizing: border-box; }
body { margin: 0; padding: 0; background-color: #14161b; color: #e6e9ef;
       font-family: "DejaVu Sans", Arial, sans-serif; }
.head { padding: 34px 0 6px; text-align: center; }
.title { font-size: 30px; font-weight: bold; }
.sub { color: #9aa0a6; font-size: 13px; margin-top: 6px; }
.sec { max-width: 760px; margin: 26px auto 0; padding: 0 24px; font-size: 13px;
       color: #8ab4f8; font-weight: bold; }
.card { max-width: 760px; margin: 8px auto 0; padding: 6px 24px 2px; }
.row { background-color: #1c2028; border: 1px solid #2c333f;
       border-radius: 10px; padding: 14px 16px; margin: 8px 0; }
.rn { font-size: 14px; color: #e6e9ef; }
.rd { font-size: 12px; color: #9aa0a6; margin-top: 4px; line-height: 1.5; }
.ro { margin-top: 8px; font-size: 12px; color: #9aa0a6; }
.ro a { color: #8ab4f8; font-size: 12px; }
.ro b { color: #e6e9ef; }
code { background-color: #2b3546; border-radius: 4px; padding: 1px 5px;
       font-family: monospace; font-size: 11px; }
.foot { text-align: center; color: #767c85; font-size: 12px; padding: 28px 24px 40px; }
</style></head><body>
<div class="head"><div class="title">Ajustes</div>
<div class="sub">JPBrowser v)HTML";
  html += kVersion;
  html += R"HTML(</div></div>
<div class="sec">PRIVACIDAD</div><div class="card">)HTML";
  html += priv;
  html += R"HTML(</div>
<div class="sec">RENDIMIENTO</div><div class="card">)HTML";
  html += perf;
  html += R"HTML(</div>
<div class="sec">EXTENSIONES</div><div class="card">)HTML";
  html += ext;
  html += R"HTML(</div>
<div class="foot">Los ajustes se guardan en settings.txt y se aplican al instante.</div>
</body></html>)HTML";
  return html;
}

void BrowserEngine::navigate(Tab& t, const std::string& raw_url, bool push_history){
  std::string url = raw_url;

  // Al navegar, el historial hacia adelante se descarta. Un solo sitio para
  // hacerlo: antes cada rama lo repetía (y about:blank se olvidaba).
  auto push_hist = [&](){
    if(!push_history) return;
    if(t.hist_idx >= 0 && t.hist_idx < (int)t.history.size()-1)
      t.history.resize(t.hist_idx+1);
    t.history.push_back(t.url);
    t.hist_idx = (int)t.history.size()-1;
  };
  // Página interna: la pinta el motor propio, así que la vista Blink tiene
  // que desaparecer (si no, queda encima, roba el teclado y el cursor de
  // texto: era el bug del botón "+").
  auto internal = [&](const std::string& u, const std::string& title, const std::string& html){
    if(chromium_mode.load()) chromium_hide_pending.store(true);
    t.url = u;
    t.title = title;
    t.error.clear();
    t.loading = false;
    t.web = false;
    t.scroll_x = 0; t.scroll_y = 0;
    t.doc = parse_html(html, t.url);
    t.sheet = Stylesheet{};   // no arrastrar CSS de la página anterior
    fetch_stylesheets(t);
    layout_tab(t);
    push_hist();
    dirty = true;
    notify_frame();
  };

  // about: internas
  if(starts_with(url, "about:start")){
    internal("about:start", "Inicio", START_PAGE);
    return;
  }
  if(starts_with(url, "about:test")){
    internal("about:test", "Prueba", TEST_PAGE);
    return;
  }
  if(starts_with(url, "about:blank") || url=="about:"){
    internal("about:blank", "Página en blanco",
             "<html><head><title>Página en blanco</title></head><body></body></html>");
    return;
  }
  if(starts_with(url, "about:settings")){
    auto q = url.find('?');
    if(q != std::string::npos) apply_settings_params(url.substr(q + 1));
    internal("about:settings", "Ajustes", settings_html());
    return;
  }
  if(starts_with(url, "about:webview2")){
    t.url = "about:webview2";
    t.title = "Falta el motor Chromium";
    const char* WV2_PAGE = R"HTML(<!DOCTYPE html>
<html><head><meta charset="utf-8"><title>Falta el motor Chromium</title>
<style>
body { font-family: sans-serif; background: #1f1f1f; color: #f1f1f1; margin: 0; }
.wrap { max-width: 720px; margin: 80px auto; padding: 32px; background: #2b2b2b; border-radius: 12px; }
h1 { color: #ff6b6b; }
p { line-height: 1.6; }
a { color: #4ea1ff; font-weight: bold; }
.steps { background: #1a1a1a; padding: 16px 20px; border-radius: 8px; margin: 16px 0; }
</style></head><body><div class="wrap">
<h1>Este navegador necesita el motor Chromium</h1>
<p>JPBrowser usa el Chromium que trae Windows (WebView2) para mostrar webs
modernas. No se encontró ese motor en este equipo, por eso las páginas no
cargan.</p>
<div class="steps">
<b>Solución (1 minuto):</b><br>
1. Descargá el instalador del runtime:<br>
<a href="https://go.microsoft.com/fwlink/p/?LinkId=2124703">Descargar WebView2 Runtime</a><br>
2. Ejecutalo (siguiente, siguiente, finalizar).<br>
3. Abrí JPBrowser de nuevo: YouTube, GitHub y el resto funcionarán.
</div>
<p>Si ya lo instalaste, reiniciá JPBrowser. En Windows 10/11 suele venir
preinstalado con Edge.</p>
</div></body></html>)HTML";
    internal("about:webview2", "Falta el motor Chromium", WV2_PAGE);
    return;
  }

  // file://
  if(starts_with(url, "file://")){
    std::string path = url.substr(7);
    std::string html = read_file_str(path);
    if(html.empty()){
      t.error = "No se pudo leer: " + path;
      t.url = url;
      dirty = true;
      return;
    }
    t.url = url;
    t.error.clear();
    t.loading = false;
    t.web = false;
    t.scroll_x = 0; t.scroll_y = 0;
    t.doc = parse_html(html, t.url);
    t.title = t.doc->title;
    // sin esto quedaban reglas CSS de la página anterior (p. ej. el color
    // del body del inicio se filtraba a cualquier file:// siguiente)
    t.sheet = Stylesheet{};
    if(chromium_mode.load()) chromium_hide_pending.store(true);
    fetch_stylesheets(t);
    layout_tab(t);
    push_hist();
    dirty = true;
    return;
  }

  // red
  if(!starts_with(url, "http://") && !starts_with(url, "https://")){
    url = "https://" + url;
  }

  // Sin motor Chromium disponible (Windows sin WebView2): no intentamos
  // renderizar webs modernas con el motor propio (quedaría en blanco).
  // Mostramos la página de instalación en su lugar.
  if(!chromium_mode.load() && (starts_with(url, "http://") || starts_with(url, "https://"))){
    url = "about:webview2";
  }

  // Modo Chromium: solo las webs http(s) las pinta Blink; about:/file: las
  // sigue pintando nuestro motor (pestaña nueva, inicio, etc.).
  if(chromium_mode.load() && (starts_with(url, "http://") || starts_with(url, "https://"))){
    {
      std::lock_guard lk(nav_mu);
      pending_nav = url;
    }
    // la vista Blink se queda (o vuelve) visible: cancelar ocultados viejos
    chromium_hide_pending.store(false);
    t.loading = true;
    t.error.clear();
    t.web = true;
    t.suspended = false;
    t.url = url;
    t.scroll_x = 0; t.scroll_y = 0;
    push_hist();
    dirty = true;
    notify_frame();
    return;
  }

  t.loading = true;
  t.error.clear();
  t.url = url;
  dirty = true;
  notify_frame();

  try {
    const bool timing = timing_on();
    auto t_fetch0 = std::chrono::steady_clock::now();
    HttpRequestOptions opts;
    opts.timeout_ms = 15000;
    opts.referer = t.url;
    HttpResponse resp = http_fetch(url, opts);
    double ms_fetch = timing ? ms_since(t_fetch0) : 0;
    std::string final_url = resp.final_url.empty() ? url : resp.final_url;
    t.url = final_url;

    if(resp.status >= 400 || !resp.ok()){
      if(resp.status == 0){
        // sin respuesta: que lo trate el catch (deja página de error + título)
        throw std::runtime_error("Error de red al conectar con " + Url::parse(url)->host);
      } else {
        // página de error propia
        std::string err_html =
          "<html><head><title>Error " + to_str((long)resp.status) + "</title>"
          "<style>body{font-family:sans-serif;background:#fff;color:#202124;margin:40px;}"
          "h1{color:#d93025;} code{background:#f1f3f4;padding:2px 6px;}</style></head><body>"
          "<h1>Error " + to_str((long)resp.status) + " — " + html_escape(resp.reason) + "</h1>"
          "<p>No se pudo cargar <code>" + html_escape(final_url) + "</code></p>"
          "<p><a href=\"about:start\">Volver al inicio</a></p></body></html>";
        t.doc = parse_html(err_html, final_url);
        t.title = t.doc->title;
        t.sheet = Stylesheet{};
        layout_tab(t);
        t.loading = false;
        if(push_history){ t.history.push_back(t.url); t.hist_idx=(int)t.history.size()-1; }
        dirty = true;
        return;
      }
    }

    std::string body(resp.body.begin(), resp.body.end());
    body = to_utf8(body, resp.charset);
    auto t_parse0 = std::chrono::steady_clock::now();
    t.doc = parse_html(body, final_url);
    double ms_parse = timing ? ms_since(t_parse0) : 0;
    t.title = t.doc->title;
    t.sheet = Stylesheet{};
    auto t_css0 = std::chrono::steady_clock::now();
    fetch_stylesheets(t);
    double ms_css = timing ? ms_since(t_css0) : 0;
    auto t_img0 = std::chrono::steady_clock::now();
    fetch_images(t);
    double ms_img = timing ? ms_since(t_img0) : 0;
    auto t_lay0 = std::chrono::steady_clock::now();
    layout_tab(t);
    if(timing)
      fprintf(stderr, "[timing] fetch=%.0f parse=%.0f css=%.0f img=%.0f layout=%.0f ms (%zu bytes)\n",
              ms_fetch, ms_parse, ms_css, ms_img, ms_since(t_lay0), body.size());
    t.loading = false;
    if(push_history){
      t.history.push_back(t.url);
      t.hist_idx = (int)t.history.size()-1;
    }
  } catch(const std::exception& e){
    t.error = e.what();
    t.loading = false;
    // página de error
    std::string err_html =
      "<html><head><title>No se pudo cargar</title>"
      "<style>body{font-family:sans-serif;background:#fff;color:#202124;margin:40px;}"
      "h1{color:#d93025;}</style></head><body>"
      "<h1>No se pudo cargar la página</h1>"
      "<p><b>" + html_escape(t.url) + "</b></p>"
      "<p>" + html_escape(e.what()) + "</p>"
      "<p><a href=\"about:start\">Volver al inicio</a></p></body></html>";
    t.doc = parse_html(err_html, t.url);
    t.title = t.doc->title;
    t.sheet = Stylesheet{};
    layout_tab(t);
    dirty = true;
  }
}

bool BrowserEngine::take_chromium_hide(){
  return chromium_hide_pending.exchange(false);
}

bool BrowserEngine::take_pending_nav(std::string& out){
  std::lock_guard lk(nav_mu);
  if(pending_nav.empty()) return false;
  out = std::move(pending_nav);
  pending_nav.clear();
  return true;
}

void BrowserEngine::set_page_meta(const std::string& url, const std::string& title){
  std::lock_guard lk(mu);
  apply_page_meta(url, title);
}

bool BrowserEngine::active_is_web() const {
  const Tab* t = tab();
  return t && t->web;
}

void BrowserEngine::apply_page_meta(const std::string& url, const std::string& title){
  Tab* t = tab();
  if(!t) return;
  bool changed = t->loading;
  t->loading = false;
  // Si la pestaña activa no es una web (about:/file:), los metadatos que
  // llegan tarde desde Blink son de una página anterior: no los aplicamos
  // o el título/URL de YouTube se pegaba a la pestaña de inicio.
  bool web_tab = starts_with(t->url, "http://") || starts_with(t->url, "https://");
  if(!web_tab && !url.empty()){
    if(changed){ dirty = true; notify_frame(); }
    return;
  }
  if(!url.empty() && url != t->url){
    // Navegación dentro de la página Blink (clic en un enlace, pushState o
    // redirección). La registramos en el historial del shell para que
    // Atrás/Adelante sigan el recorrido real, no solo el de la barra.
    auto norm = [](std::string u){
      size_t p = u.find("://");
      if(p != std::string::npos) u = u.substr(p + 3);
      while(!u.empty() && u.back() == '/') u.pop_back();
      return u;
    };
    if(!t->history.empty() && norm(t->history.back()) == norm(url)){
      t->history.back() = url;  // redirección http→https: reemplaza, no apila
    } else {
      if(t->hist_idx >= 0 && t->hist_idx < (int)t->history.size()-1)
        t->history.resize(t->hist_idx+1);
      t->history.push_back(url);
      t->hist_idx = (int)t->history.size()-1;
    }
    t->url = url;
    changed = true;
  }
  if(!title.empty() && title != t->title){ t->title = title; changed = true; }
  if(changed){ dirty = true; notify_frame(); }
}

void BrowserEngine::resize(int w, int h){
  std::lock_guard lk(mu);
  if(w < 400) w = 400;
  if(h < 300) h = 300;
  vw = w; vh = h;
  frame.resize(vw, vh);
  Tab* t = tab();
  if(t) layout_tab(*t);
  dirty = true;
}

void BrowserEngine::load(const std::string& url){
  std::lock_guard lk(mu);
  load_locked(url);
}

void BrowserEngine::load_locked(const std::string& url){
  Tab* t = tab();
  if(!t) return;
  navigate(*t, url, true);
}

void BrowserEngine::load_async(const std::string& url){
  load(url);
}

// ======================== hojas de estilo e imágenes ========================
void BrowserEngine::fetch_stylesheets(Tab& t){
  if(!t.doc) return;
  std::string base = t.url;

  // <base href>
  t.doc->for_each([&](Element* e){
    if(e->tag=="base"){
      std::string href = e->attr("href");
      if(!href.empty()) base = Url::resolve(t.url, href);
    }
  });

  // <style> inline
  for(auto* st : t.doc->query_all("style")){
    std::string css;
    for(auto& c : st->children)
      if(c->type==Node::TextNode) css += c->data;
    Stylesheet s = parse_css(css, base);
    for(auto& r : s.rules) t.sheet.rules.push_back(std::move(r));
    for(auto& mb : s.media_blocks) t.sheet.media_blocks.push_back(std::move(mb));
  }

  // <link rel=stylesheet>
  for(auto* ln : t.doc->query_all("link")){
    std::string rel = to_lower(ln->attr("rel"));
    if(rel.find("stylesheet")==std::string::npos) continue;
    std::string href = ln->attr("href");
    if(href.empty()) continue;
    std::string abs = Url::resolve(base, href);
    // ignorar alternate stylesheet
    try {
      HttpRequestOptions opts;
      opts.timeout_ms = 10000;
      opts.referer = t.url;
      HttpResponse resp = http_fetch(abs, opts);
      if(resp.ok()){
        std::string css(resp.body.begin(), resp.body.end());
        css = to_utf8(css, resp.charset);
        Stylesheet s = parse_css(css, abs);
        for(auto& r : s.rules) t.sheet.rules.push_back(std::move(r));
        for(auto& mb : s.media_blocks) t.sheet.media_blocks.push_back(std::move(mb));
      }
    } catch(...) { /* CSS no crítico */ }
  }
}

// caché de imágenes compartido
static std::mutex g_img_cache_mu;
static std::unordered_map<std::string, std::shared_ptr<Image>> g_img_cache;

std::shared_ptr<Image> jp_cached_image(const std::string& src, const std::string& base);

void BrowserEngine::fetch_images(Tab& t){
  if(!t.doc) return;
  std::string base = t.url;
  struct Job { std::string abs; };
  std::vector<Job> jobs;

  t.doc->for_each([&](Element* e){
    if(e->tag!="img") return;
    std::string src = e->attr("src");
    if(src.empty()) return;
    if(starts_with(src, "data:image")){
      auto comma = src.find(',');
      if(comma != std::string::npos){
        std::string meta = src.substr(0, comma);
        std::string payload = src.substr(comma+1);
        std::vector<uint8_t> bytes;
        if(meta.find(";base64") != std::string::npos) bytes = base64_decode(payload);
        else bytes.assign(payload.begin(), payload.end());
        auto img = decode_image(bytes);
        if(img){
          std::lock_guard lk(g_img_cache_mu);
          g_img_cache[src] = img;
          e->set_attr("data-jp-w", to_str((long)img->w));
          e->set_attr("data-jp-h", to_str((long)img->h));
        }
      }
      return;
    }
    std::string abs = Url::resolve(base, src);
    {
      std::lock_guard lk(g_img_cache_mu);
      if(g_img_cache.count(abs)){
        e->set_attr("data-jp-w", to_str((long)g_img_cache[abs]->w));
        e->set_attr("data-jp-h", to_str((long)g_img_cache[abs]->h));
        return;
      }
    }
    jobs.push_back({abs});
  });

  // Cada imagen abre su propia conexión (DNS+TCP+TLS ≈ 150-200 ms), así que
  // en serie un sitio con 15 imágenes tardaba segundos. Se bajan en paralelo.
  if(jobs.size() > 40) jobs.resize(40);
  const size_t kParallel = 6;
  std::atomic<size_t> next{0};
  std::mutex got_mu;
  std::vector<std::pair<std::string, std::shared_ptr<Image>>> got;
  auto worker = [&]{
    for(;;){
      size_t i = next.fetch_add(1);
      if(i >= jobs.size()) return;
      try {
        HttpRequestOptions opts;
        opts.timeout_ms = 8000;
        opts.referer = t.url;
        HttpResponse resp = http_fetch(jobs[i].abs, opts);
        if(resp.ok()){
          auto img = decode_image(resp.body);
          if(img){
            std::lock_guard lk(got_mu);
            got.emplace_back(jobs[i].abs, std::move(img));
          }
        }
      } catch(...) {}
    }
  };
  std::vector<std::thread> pool;
  for(size_t k=0; k<kParallel && k<jobs.size(); k++) pool.emplace_back(worker);
  for(auto& th : pool) th.join();
  {
    std::lock_guard lk(g_img_cache_mu);
    for(auto& kv : got) g_img_cache[kv.first] = kv.second;
  }
  if(timing_on())
    fprintf(stderr, "[timing] imgs=%zu decodificadas=%zu\n", jobs.size(), got.size());

  // marcar tamaños intrínsecos
  t.doc->for_each([&](Element* e){
    if(e->tag!="img") return;
    std::string src = e->attr("src");
    if(src.empty()) return;
    std::string abs = starts_with(src,"data:") ? src : Url::resolve(base, src);
    std::lock_guard lk(g_img_cache_mu);
    auto it = g_img_cache.find(abs);
    if(it != g_img_cache.end()){
      e->set_attr("data-jp-w", to_str((long)it->second->w));
      e->set_attr("data-jp-h", to_str((long)it->second->h));
    }
  });
}

// ======================== layout ========================
void BrowserEngine::layout_tab(Tab& t){
  if(!t.doc){ t.layout.reset(); return; }
  float cw = (float)vw;
  float ch = (float)(vh - chrome_height());
  auto lr = std::make_unique<LayoutResult>(layout_document(t.doc.get(), t.sheet, cw, ch));
  if(lr->root){
    std::function<void(LayoutBox*)> walk = [&](LayoutBox* b){
      if(b->is_image && b->el){
        std::string src = b->el->attr("src");
        if(!src.empty()){
          long w = 0, h = 0;
          parse_int(b->el->attr("data-jp-w"), w);
          parse_int(b->el->attr("data-jp-h"), h);
          b->intrinsic_w = (float)w;
          b->intrinsic_h = (float)h;
          b->image = jp_cached_image(src, t.url);
        }
      }
      for(auto& c : b->children) walk(c.get());
    };
    walk(lr->root.get());
  }
  t.layout = std::move(lr);
  t.scroll_y = std::max(0.f, t.scroll_y);
}

std::shared_ptr<Image> jp_cached_image(const std::string& src, const std::string& base){
  std::string abs = starts_with(src,"data:") ? src : Url::resolve(base, src);
  std::lock_guard lk(g_img_cache_mu);
  auto it = g_img_cache.find(abs);
  return it==g_img_cache.end() ? nullptr : it->second;
}

// ======================== chrome UI ========================
namespace {
  // paleta
  constexpr Color BG_WINDOW   {24, 26, 30, 255};
  constexpr Color BG_TABBAR   {32, 34, 38, 255};
  constexpr Color BG_TAB_ACT  {45, 48, 54, 255};
  constexpr Color BG_TAB_INACT {32, 34, 38, 255};
  constexpr Color BG_TOOLBAR  {45, 48, 54, 255};
  constexpr Color BG_OMNIBOX  {32, 34, 38, 255};
  constexpr Color FG_PRIMARY  {232, 234, 237, 255};
  constexpr Color FG_SECOND   {154, 160, 166, 255};
  constexpr Color ACCENT      {138, 180, 248, 255};
  constexpr Color BTN_HOVER   {58, 62, 70, 255};
  constexpr Color BORDER      {60, 64, 67, 255};
  constexpr Color STATUS_BG   {45, 48, 54, 255};
}

static void draw_text_str(Canvas& c, Font* f, float size, float x, float baseline,
                          const std::string& text, Color color, float letter_spacing=0){
  if(!f || text.empty()) return;
  float pen = x;
  size_t i = 0;
  while(i < text.size()){
    uint32_t cp; int k = utf8_decode(text.data()+i, text.size()-i, cp);
    if(!k){ i++; continue; }
    i += k;
    uint32_t gid = f->glyph_for_codepoint(cp);
    GlyphBitmap gb = f->rasterize(gid, size);
    if(gb.w>0 && gb.h>0 && !gb.cover.empty()){
      c.draw_coverage((int)(pen + gb.left + 0.5f), (int)(baseline + gb.top + 0.5f),
                      gb.w, gb.h, gb.cover.data(), color);
    }
    pen += gb.advance + letter_spacing;
  }
}
static float text_width_str(Font* f, float size, const std::string& text, float ls=0){
  return measure_text_width(f, size, text, ls);
}

static std::string truncate_mid(const std::string& s, size_t max_len){
  if(s.size() <= max_len) return s;
  size_t keep = max_len/2 - 1;
  return s.substr(0, keep) + "…" + s.substr(s.size()-keep);
}

void BrowserEngine::draw_chrome(){
  auto& db = FontDb::get();
  std::shared_ptr<Font> sans = db.default_sans();
  Font* f = sans.get();

  ui_rects.clear();
  int W = vw;

  // ---- barra de pestañas ----
  frame.fill_rect(0, 0, W, (int)tab_bar_h, BG_TABBAR);
  float tx = 8;
  for(size_t i=0;i<tabs.size();i++){
    bool active = ((int)i == active_tab);
    int tw = 200;
    int th = (int)tab_bar_h - 4;
    int ty = (int)tab_bar_h - th;
    Color bg = active ? BG_TAB_ACT : BG_TAB_INACT;
    // hover si no activa
    frame.fill_round_rect((int)tx, ty, tw, th, 8, bg);
    // título
    std::string title = tabs[i]->title.empty() ? (tabs[i]->url.empty() ? "Nueva pestaña" : tabs[i]->url) : tabs[i]->title;
    title = truncate_mid(title, 22);
    float baseline = ty + th/2 + 5;
    draw_text_str(frame, f, 12.5f, tx + 12, baseline, title,
                  active ? FG_PRIMARY : FG_SECOND);
    // botón cerrar (×) al final
    std::string x_glyph = "×";
    draw_text_str(frame, f, 14, tx + tw - 22, baseline, x_glyph, FG_SECOND);
    ui_rects.push_back({(int)tx, ty, tw, th, 1000 + (int)i});      // switch tab
    ui_rects.push_back({(int)tx + tw - 26, ty, 24, th, 2000 + (int)i}); // close
    tx += tw + 4;
  }
  // botón +
  draw_text_str(frame, f, 18, tx + 8, tab_bar_h/2 + 6, "+", FG_SECOND);
  ui_rects.push_back({(int)tx, 0, 32, (int)tab_bar_h, 3000}); // new tab

  // ---- toolbar ----
  int tb_y = (int)tab_bar_h;
  frame.fill_rect(0, tb_y, W, (int)toolbar_h, BG_TOOLBAR);

  // botones: atrás, adelante, recargar
  // chevron de 2px (más legible que el triángulo relleno anterior)
  auto draw_chevron = [&](int cx, int cy, bool left, Color col){
    for(int i=0;i<6;i++){
      int x = left ? cx + 2 - i : cx - 4 + i;
      frame.fill_rect(x, cy - 6 + i, 2, 2, col);
      frame.fill_rect(x, cy + 5 - i, 2, 2, col);
    }
  };
  auto draw_reload = [&](int cx, int cy, Color col){
    // arco de 2px con hueco arriba-derecha y punta de flecha
    for(int a=-40; a<230; a++){
      double rad = a * 3.14159265 / 180.0;
      int x = cx + (int)std::lround(cos(rad) * 7.0);
      int y = cy + (int)std::lround(sin(rad) * 7.0);
      frame.fill_rect(x, y, 2, 2, col);
    }
    frame.fill_rect(cx + 4, cy - 10, 6, 2, col);
    frame.fill_rect(cx + 8, cy - 8, 2, 5, col);
  };
  auto draw_back = [&](int cx, int cy, Color col){ draw_chevron(cx, cy, true, col); };
  auto draw_fwd  = [&](int cx, int cy, Color col){ draw_chevron(cx, cy, false, col); };

  bool can_back = tab() && tab()->hist_idx > 0;
  bool can_fwd = tab() && tab()->hist_idx >= 0 && tab()->hist_idx < (int)tab()->history.size()-1;

  draw_back(22, tb_y + (int)toolbar_h/2, can_back ? FG_PRIMARY : FG_SECOND);
  draw_fwd(56, tb_y + (int)toolbar_h/2, can_fwd ? FG_PRIMARY : FG_SECOND);
  draw_reload(92, tb_y + (int)toolbar_h/2, FG_SECOND);
  // home (casita)
  {
    int hx = 122, hy = tb_y + (int)toolbar_h/2;
    // techo
    for(int i=0;i<7;i++){
      frame.fill_rect(hx - 6 + i, hy - 8 + i, 2, 2, FG_SECOND);
      frame.fill_rect(hx + 5 - i, hy - 8 + i, 2, 2, FG_SECOND);
    }
    // cuerpo
    frame.fill_rect(hx - 6, hy - 1, 12, 8, FG_SECOND);
    // puerta
    frame.fill_rect(hx - 2, hy + 1, 4, 6, BG_OMNIBOX);
  }
  ui_rects.push_back({8, tb_y, 28, (int)toolbar_h, 4000});  // back
  ui_rects.push_back({42, tb_y, 28, (int)toolbar_h, 4001}); // fwd
  ui_rects.push_back({78, tb_y, 28, (int)toolbar_h, 4002}); // reload
  ui_rects.push_back({108, tb_y, 28, (int)toolbar_h, 4003}); // home

  // omnibox (deja sitio al engranaje de Ajustes a la derecha)
  int ob_x = 140, ob_w = W - ob_x - 52;
  int ob_y = tb_y + 6, ob_h = (int)toolbar_h - 12;
  Color ob_bg = omnibox_focused ? Color{40,43,50,255} : BG_OMNIBOX;
  frame.fill_round_rect(ob_x, ob_y, ob_w, ob_h, ob_h/2, ob_bg);
  // borde sutil cuando enfocado
  if(omnibox_focused){
    // dibujar borde redondeado: contorno con fill_round_rect más grande detrás
    frame.fill_round_rect(ob_x-1, ob_y-1, ob_w+2, ob_h+2, ob_h/2+1, ACCENT);
    frame.fill_round_rect(ob_x, ob_y, ob_w, ob_h, ob_h/2, ob_bg);
  }
  ui_rects.push_back({ob_x, ob_y, ob_w, ob_h, 5000});

  // engranaje de ajustes
  {
    int gx = W - 40, gy = tb_y + (int)toolbar_h/2;
    for(int a = 0; a < 360; a += 45){
      double rad = a * 3.14159265 / 180.0;
      frame.fill_rect(gx + (int)std::lround(cos(rad) * 8.0),
                      gy + (int)std::lround(sin(rad) * 8.0), 3, 3, FG_SECOND);
    }
    for(int a = 0; a < 360; a += 10){
      double rad = a * 3.14159265 / 180.0;
      frame.fill_rect(gx + (int)std::lround(cos(rad) * 4.5),
                      gy + (int)std::lround(sin(rad) * 4.5), 2, 2, FG_SECOND);
    }
    ui_rects.push_back({W - 50, tb_y, 40, (int)toolbar_h, 7002});
  }

  // texto del omnibox
  std::string ob_text = omnibox_focused ? omnibox_text
                       : (tab() ? (tab()->loading ? "Cargando… " + tab()->url : tab()->url) : "");
  // candado si https
  std::string shown = ob_text;
  float tx0 = ob_x + 14;
  if(!omnibox_focused && starts_with(shown, "https://")){
    // candado pequeño
    int lx = ob_x + 12, ly = ob_y + ob_h/2;
    frame.fill_rect(lx, ly-3, 8, 7, FG_SECOND);
    frame.fill_rect(lx+2, ly-6, 4, 4, FG_SECOND);
    frame.fill_rect(lx+3, ly-2, 2, 3, ob_bg);
    tx0 = ob_x + 28;
    shown = shown.substr(8);
  }
  std::string display = truncate_mid(shown, 120);
  float base = ob_y + ob_h/2 + 4.5f;
  // Ctrl+A: selección visible, no un caret escondido
  if(omnibox_focused && omnibox_all_sel){
    float sw = text_width_str(f, 13, display);
    frame.fill_round_rect((int)tx0 - 3, ob_y + 6, (int)sw + 6, ob_h - 12, 3,
                          Color{63, 108, 175, 255});
  }
  draw_text_str(frame, f, 13, tx0, base, display,
                omnibox_focused ? FG_PRIMARY : FG_SECOND);
  // caret (oculto si hay selección total)
  if(omnibox_focused && !omnibox_all_sel){
    std::string before = omnibox_text.substr(0, caret_pos);
    float cw = text_width_str(f, 13, before);
    int caret_x = (int)(tx0 + cw) + 1;
    frame.fill_rect(caret_x, ob_y + 7, 1, ob_h - 14, ACCENT);
  }

  // separador toolbar/marcadores
  frame.fill_rect(0, tb_y + (int)toolbar_h - 1, W, 1, BORDER);

  // barra de marcadores
  int bm_y = tb_y + (int)toolbar_h;
  frame.fill_rect(0, bm_y, W, 28, BG_TOOLBAR);
  frame.fill_rect(0, bm_y + 27, W, 1, BORDER);
  auto bm_font = FontDb::get().resolve({"sans-serif"}, "sans-serif", 400, false);
  int bx = 8;
  for(size_t i=0;i<bookmarks.size();i++){
    std::string label = bookmarks[i].title;
    if(label.size() > 18) label = label.substr(0,16) + "\xE2\x80\xA6";
    float tw = text_width_str(bm_font.get(), 12, label) + 16;
    if(bx + (int)tw > W - 8) break;
    frame.fill_round_rect(bx, bm_y + 4, (int)tw, 20, 4, BG_OMNIBOX);
    draw_text_str(frame, bm_font.get(), 12, bx + 8, bm_y + 4 + 13, label, FG_PRIMARY);
    ui_rects.push_back({bx, bm_y, (int)tw, 28, 6000 + (int)i});
    bx += (int)tw + 6;
  }
  // botón añadir marcador
  frame.fill_round_rect(bx, bm_y + 4, 24, 20, 4, BG_OMNIBOX);
  draw_text_str(frame, bm_font.get(), 14, bx + 7, bm_y + 4 + 14, "+", FG_SECOND);
  ui_rects.push_back({bx, bm_y, 24, 28, 7000});

  // barra de búsqueda (find in page)
  if(find_mode){
    int fy = bm_y + 28;
    frame.fill_rect(0, fy, W, 32, BG_TOOLBAR);
    frame.fill_rect(0, fy + 31, W, 1, BORDER);
    auto ff = FontDb::get().resolve({"sans-serif"}, "sans-serif", 400, false);
    frame.fill_round_rect(8, fy + 6, W - 100, 20, 4, BG_OMNIBOX);
    draw_text_str(frame, ff.get(), 12, 16, fy + 6 + 13, find_query.empty() ? "Buscar en la página…" : find_query, find_query.empty() ? FG_SECOND : FG_PRIMARY);
    // caret al final del texto (antes no se veía dónde escribías)
    if(!find_query.empty()){
      float wq = text_width_str(ff.get(), 12, find_query);
      frame.fill_rect((int)(16 + wq) + 1, fy + 9, 1, 14, ACCENT);
    }
    // botón cerrar
    frame.fill_round_rect(W - 80, fy + 6, 60, 20, 4, BG_OMNIBOX);
    draw_text_str(frame, ff.get(), 12, W - 72, fy + 6 + 13, "Cerrar", FG_SECOND);
    draw_text_str(frame, ff.get(), 11, W - 300, fy + 6 + 13,
                  find_dir ? "Shift+Enter: anterior" : "Enter: siguiente", FG_SECOND);
    ui_rects.push_back({W - 80, fy, 60, 32, 7001});
  }
}

void BrowserEngine::draw_content(){
  Tab* t = tab();
  int content_y = chrome_height();
  int content_h = vh - content_y - (int)status_h;

  // fondo del área de contenido
  frame.set_clip(0, content_y, vw, content_h);

  if(!t || !t->layout || !t->layout->root){
    frame.fill_rect(0, content_y, vw, content_h, Color{255,255,255,255});
    auto& db = FontDb::get();
    if(t && !t->error.empty()){
      draw_text_str(frame, db.default_sans().get(), 15, 24, content_y + 40,
                    "Error: " + t->error, Color{217,48,37,255});
    }
    frame.reset_clip();
    return;
  }

  PaintOptions po;
  po.scroll_x = t->scroll_x;
  po.scroll_y = t->scroll_y;
  po.viewport_w = (float)vw;
  po.viewport_h = (float)content_h;
  po.clip_x = 0;
  po.clip_y = (float)content_y;
  paint_document(frame, *t->layout, po);

  // barra de scroll si el contenido es más alto
  float doc_h = t->layout->document_height;
  if(doc_h > content_h + 4){
    int sb_w = 12;
    int sb_x = vw - sb_w;
    frame.fill_rect(sb_x, content_y, sb_w, content_h, Color{240,240,240,255});
    float track = (float)content_h;
    float thumb_h = std::max(30.f, track * (content_h/doc_h));
    float max_scroll = doc_h - content_h;
    float thumb_y = content_y + (track - thumb_h) * (t->scroll_y / max_scroll);
    frame.fill_round_rect(sb_x + 2, (int)thumb_y, sb_w - 4, (int)thumb_h, 4,
                          Color{180,182,186,255});
  }
  frame.reset_clip();
}

void BrowserEngine::draw_chrome_status(){
  Tab* t = tab();
  std::string status = hover_href;
  int y = vh - (int)status_h;
  if(!status.empty()){
    frame.fill_rect(0, y, vw, (int)status_h, STATUS_BG);
    auto& db = FontDb::get();
    draw_text_str(frame, db.default_sans().get(), 12, 10, y + 15,
                  truncate_mid(status, 140), ACCENT);
  }
  (void)t;
}

bool BrowserEngine::render_if_dirty(){
  std::lock_guard lk(mu);
  if(!dirty) return false;
  dirty = false;

  // estado de loading
  Tab* t = tab();
  status_h = (t && !hover_href.empty()) ? 22 : 0;

  draw_chrome();
  draw_content();
  draw_chrome_status();
  version++;
  return true;
}

// ======================== input ========================
bool BrowserEngine::omnibox_hit(float x, float y) const {
  int ob_x = 140;
  int tb_y = (int)tab_bar_h;
  int ob_y = tb_y + 6, ob_h = (int)toolbar_h - 12;
  int ob_w = vw - ob_x - 52;
  return x>=ob_x && x<ob_x+ob_w && y>=ob_y && y<ob_y+ob_h;
}

std::string BrowserEngine::current_omnibox_value() const {
  return omnibox_focused ? omnibox_text : (tab() ? tab()->url : "");
}

void BrowserEngine::update_cursor(float x, float y){
  // UI rects
  for(auto& r : ui_rects){
    if(x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h){
      if(r.id==5000){ cursor_state = "text"; return; }
      cursor_state = "pointer"; return;
    }
  }
  // contenido: links
  int content_y = chrome_height();
  if(y >= content_y && tab() && tab()->layout){
    float doc_x = x + tab()->scroll_x;
    float doc_y = y - content_y + tab()->scroll_y;
    std::string href = hit_test_link(*tab()->layout, doc_x, doc_y);
    cursor_state = href.empty() ? "default" : "pointer";
    return;
  }
  cursor_state = "default";
}

void BrowserEngine::apply_input(const InputEvent& ev){
  int content_y = chrome_height();

  switch(ev.type){
    case InputEvent::Resize: {
      if(ev.w >= 400 && ev.h >= 300){
        vw = ev.w; vh = ev.h;
        frame.resize(vw, vh);
        Tab* t = tab();
        if(t) layout_tab(*t);
        dirty = true;
      }
      break;
    }
    case InputEvent::SetHover: {
      if(hover_href != ev.href){
        hover_href = ev.href;
        dirty = true;
      }
      break;
    }
    case InputEvent::PageMeta: {
      // llega del hilo de UI encolado: no hay que volver a tomar mu
      apply_page_meta(ev.url, ev.title);
      break;
    }
    case InputEvent::MouseMove: {
      // hover de links en contenido
      Tab* t = tab();
      std::string new_hover;
      if(t && t->layout && ev.y >= content_y){
        float doc_x = ev.x + t->scroll_x;
        float doc_y = ev.y - content_y + t->scroll_y;
        new_hover = hit_test_link(*t->layout, doc_x, doc_y);
      }
      if(new_hover != hover_href){
        hover_href = new_hover;
        dirty = true;
      }
      update_cursor(ev.x, ev.y);
      break;
    }
    case InputEvent::MouseDown: {
      // UI rects primero
      for(auto it = ui_rects.rbegin(); it != ui_rects.rend(); ++it){
        auto& r = *it;
        if(ev.x>=r.x && ev.x<r.x+r.w && ev.y>=r.y && ev.y<r.y+r.h){
          if(r.id==3000){ // nueva pestaña
            auto t = std::make_unique<Tab>();
            tabs.push_back(std::move(t));
            active_tab = (int)tabs.size()-1;
            // la barra NO queda en modo edición: el "+" parecía poner un
            // cursor de texto porque la vista Blink seguía enfocada encima
            omnibox_focused = false;
            omnibox_all_sel = false;
            hover_href.clear();
            navigate(*tabs.back(), "about:start", true);
            dirty = true;
            return;
          }
          if(r.id >= 2000 && r.id < 3000){ // cerrar pestaña
            int idx = r.id - 2000;
            if(tabs.size() > 1){
              tabs.erase(tabs.begin()+idx);
              if(active_tab >= (int)tabs.size()) active_tab = (int)tabs.size()-1;
              else if(active_tab > idx) active_tab--;
              if(Tab* nt = tab()) if(chromium_mode.load()){
                if(starts_with(nt->url,"http://")||starts_with(nt->url,"https://")){ std::lock_guard lk(nav_mu); pending_nav = nt->url; }
                else chromium_hide_pending.store(true);
              }
              dirty = true;
            }
            return;
          }
          if(r.id >= 1000 && r.id < 2000){ // switch tab
            active_tab = r.id - 1000;
            omnibox_focused = false;
            hover_href.clear();
            if(Tab* nt = tab()) if(chromium_mode.load()){
              if(starts_with(nt->url,"http://")||starts_with(nt->url,"https://")){ std::lock_guard lk(nav_mu); pending_nav = nt->url; }
              else chromium_hide_pending.store(true);
            }
            dirty = true;
            return;
          }
          if(r.id==4000){ // back
            Tab* t = tab();
            if(t && t->hist_idx > 0){
              t->hist_idx--;
              navigate(*t, t->history[t->hist_idx], false);
              dirty = true;
            }
            return;
          }
          if(r.id==4001){ // forward
            Tab* t = tab();
            if(t && t->hist_idx >= 0 && t->hist_idx < (int)t->history.size()-1){
              t->hist_idx++;
              navigate(*t, t->history[t->hist_idx], false);
              dirty = true;
            }
            return;
          }
          if(r.id==4002){ // reload
            Tab* t = tab();
            if(t && !t->url.empty()){
              std::string u = t->url;
              // quitar del history para no duplicar
              navigate(*t, u, false);
              dirty = true;
            }
            return;
          }
          if(r.id==4003){ // home
            Tab* t = tab();
            if(t) navigate(*t, "about:start", true);
            dirty = true;
            return;
          }
          if(r.id >= 6000 && r.id < 7000){ // marcador
            size_t idx = (size_t)(r.id - 6000);
            if(idx < bookmarks.size()){
              Tab* t = tab();
              if(t) navigate(*t, bookmarks[idx].url, true);
              dirty = true;
            }
            return;
          }
          if(r.id == 7000){ // añadir marcador
            Tab* t = tab();
            if(t && !t->url.empty() && t->url != "about:start" && t->url != "about:blank")
              add_bookmark(t->title.empty() ? t->url : t->title, t->url);
            dirty = true;
            return;
          }
          if(r.id == 7001){ // cerrar find
            find_mode = false;
            if(Tab* ft = tab()) layout_tab(*ft);
            dirty = true;
            return;
          }
          if(r.id == 7002){ // ajustes
            Tab* t = tab();
            if(t) navigate(*t, "about:settings", true);
            omnibox_focused = false;
            omnibox_all_sel = false;
            hover_href.clear();
            dirty = true;
            return;
          }
          if(r.id==5000){ // omnibox
            omnibox_focused = true;
            omnibox_all_sel = false;
            omnibox_text = tab() ? tab()->url : "";
            if(omnibox_text == "about:start" || omnibox_text=="about:blank") omnibox_text = "";
            caret_pos = omnibox_text.size();
            dirty = true;
            return;
          }
        }
      }
      // contenido
      if(ev.y >= content_y){
        Tab* t = tab();
        if(t && t->layout){
          float doc_x = ev.x + t->scroll_x;
          float doc_y = ev.y - content_y + t->scroll_y;
          std::string href = hit_test_link(*t->layout, doc_x, doc_y);
          if(!href.empty()){
            std::string abs = resolve(t->url, href);
            omnibox_focused = false;
            // ya tenemos mu: llamar a load() volvería a bloquear el mutex
            navigate(*t, abs, true);
            return;
          }
        }
      } else {
        // click fuera del omnibox → desenfocar
        if(omnibox_focused){
          omnibox_focused = false;
          dirty = true;
        }
      }
      break;
    }
    case InputEvent::Wheel: {
      Tab* t = tab();
      if(t && t->layout){
        float doc_h = t->layout->document_height;
        float content_h = (float)(vh - content_y - (int)status_h);
        float max_scroll = std::max(0.f, doc_h - content_h);
        t->scroll_y = std::clamp(t->scroll_y - ev.dy, 0.f, max_scroll);
        dirty = true;
      }
      break;
    }
    case InputEvent::Text: {
      if(find_mode){
        find_query += ev.text;
        find_changed = true;
        dirty = true;
        break;
      }
      if(!omnibox_focused) break;
      // con selección total (Ctrl+A) escribir reemplaza, como en Chrome
      if(omnibox_all_sel){
        omnibox_text.clear();
        caret_pos = 0;
        omnibox_all_sel = false;
      }
      // insertar texto en caret
      std::string t = ev.text;
      omnibox_text.insert(caret_pos, t);
      caret_pos += t.size();
      dirty = true;
      break;
    }
    case InputEvent::KeyDown: {
      const std::string& k = ev.key;
      // atajos globales
      if(ev.ctrl && (k=="l"||k=="L")){
        omnibox_focused = true;
        omnibox_all_sel = true;
        Tab* t = tab();
        omnibox_text = t ? t->url : "";
        // en páginas internas la barra arranca vacía (no "about:start")
        if(omnibox_text == "about:start" || omnibox_text == "about:blank" ||
           starts_with(omnibox_text, "about:settings")) omnibox_text.clear();
        caret_pos = omnibox_text.size();
        dirty = true;
        return;
      }
      if(ev.ctrl && (k=="t"||k=="T")){
        auto t = std::make_unique<Tab>();
        tabs.push_back(std::move(t));
        active_tab = (int)tabs.size()-1;
        navigate(*tabs.back(), "about:start", true);
        dirty = true;
        return;
      }
      if(ev.ctrl && (k=="w"||k=="W")){
        if(tabs.size()>1){
          tabs.erase(tabs.begin()+active_tab);
          if(active_tab >= (int)tabs.size()) active_tab = (int)tabs.size()-1;
          if(Tab* nt = tab()) if(chromium_mode.load()){
            if(starts_with(nt->url,"http://")||starts_with(nt->url,"https://")){ std::lock_guard lk(nav_mu); pending_nav = nt->url; }
            else chromium_hide_pending.store(true);
          }
          dirty = true;
        }
        return;
      }
      if(ev.ctrl && (k=="r"||k=="R")){
        Tab* t = tab();
        if(t && !t->url.empty()) navigate(*t, t->url, false);
        dirty = true;
        return;
      }
      if(ev.ctrl && (k=="d"||k=="D")){
        Tab* t = tab();
        if(t && !t->url.empty() && t->url != "about:start" && t->url != "about:blank")
          add_bookmark(t->title.empty() ? t->url : t->title, t->url);
        dirty = true;
        return;
      }
      if(ev.ctrl && (k=="f"||k=="F")){
        find_mode = !find_mode;
        if(find_mode){ find_query.clear(); find_dir = false; find_changed = true; }
        // la barra de búsqueda cambia el alto del área de contenido
        if(Tab* ft = tab()) layout_tab(*ft);
        dirty = true;
        return;
      }
      if(find_mode && k=="Backspace"){
        if(!find_query.empty()){
          // borrar último codepoint
          size_t del = find_query.size()-1;
          while(del>0 && ((unsigned char)find_query[del] & 0xC0)==0x80) del--;
          find_query.erase(del);
          find_changed = true;
        }
        dirty = true;
        return;
      }
      if(find_mode && k=="Escape"){
        find_mode = false;
        if(Tab* ft = tab()) layout_tab(*ft);
        dirty = true;
        return;
      }
      if(find_mode && k=="Enter"){
        // Enter → siguiente, Shift+Enter → anterior (como en Chromium)
        find_dir = ev.shift;
        find_changed = true;
        dirty = true;
        return;
      }
      if(k=="F5"){
        Tab* t = tab();
        if(t && !t->url.empty()) navigate(*t, t->url, false);
        dirty = true;
        return;
      }
      if(ev.alt && k=="ArrowLeft"){
        Tab* t = tab();
        if(t && t->hist_idx>0){ t->hist_idx--; navigate(*t, t->history[t->hist_idx], false); dirty=true; }
        return;
      }
      if(ev.alt && k=="ArrowRight"){
        Tab* t = tab();
        if(t && t->hist_idx>=0 && t->hist_idx<(int)t->history.size()-1){
          t->hist_idx++; navigate(*t, t->history[t->hist_idx], false); dirty=true;
        }
        return;
      }
      // cambiar pestañas con Ctrl+Tab / Ctrl+Shift+Tab
      if(ev.ctrl && k=="Tab"){
        int n = (int)tabs.size();
        active_tab = ev.shift ? (active_tab - 1 + n) % n : (active_tab + 1) % n;
        omnibox_focused = false;
        if(Tab* nt = tab()) if(chromium_mode.load()){
          if(starts_with(nt->url,"http://")||starts_with(nt->url,"https://")){ std::lock_guard lk(nav_mu); pending_nav = nt->url; }
          else chromium_hide_pending.store(true);
        }
        dirty = true;
        return;
      }

      if(omnibox_focused){
        if(k=="Enter"){
          std::string v = omnibox_text;
          omnibox_focused = false;
          omnibox_all_sel = false;
          if(!v.empty()){
            // ¿es búsqueda o URL?
            // con punto y alguna letra (excluye "3.14"), o esquemas conocidos
            bool dotted_host = v.find(' ')==std::string::npos && v.find('.')!=std::string::npos;
            if(dotted_host){
              bool has_alpha = false;
              for(char c : v) if(std::isalpha((unsigned char)c)){ has_alpha = true; break; }
              dotted_host = has_alpha;
            }
            bool looks_url = dotted_host || starts_with(v,"http") ||
              v=="localhost" || starts_with(v,"localhost:") ||
              starts_with(v,"about:") || starts_with(v,"file:");
            // un dominio solo puede tener letras, dígitos, guiones y puntos;
            // si no, es una búsqueda (antes "hola mundo" iba a la nada)
            auto plausible_host = [](const std::string& s){
              if(s.empty()) return false;
              for(unsigned char c : s)
                if(!(std::isalnum(c) || c=='-' || c=='_' || c=='~')) return false;
              return true;
            };
            if(looks_url) load_locked(v);
            else if(plausible_host(v)) load_locked("https://" + v + ".com");
            else load_locked("https://duckduckgo.com/html/?q=" + url_encode(v)); // búsqueda
          }
          dirty = true;
          return;
        }
        if(k=="Escape"){
          omnibox_focused = false;
          omnibox_all_sel = false;
          dirty = true;
          return;
        }
        if(k=="Backspace"){
          if(omnibox_all_sel){
            omnibox_text.clear();
            caret_pos = 0;
            omnibox_all_sel = false;
            dirty = true;
            return;
          }
          if(caret_pos>0){
            // borrar codepoint completo
            size_t del = caret_pos-1;
            while(del>0 && ((unsigned char)omnibox_text[del] & 0xC0)==0x80) del--;
            omnibox_text.erase(del, caret_pos-del);
            caret_pos = del;
            dirty = true;
          }
          return;
        }
        if(k=="Delete"){
          if(caret_pos < omnibox_text.size()){
            size_t e = caret_pos+1;
            while(e<omnibox_text.size() && ((unsigned char)omnibox_text[e] & 0xC0)==0x80) e++;
            omnibox_text.erase(caret_pos, e-caret_pos);
            dirty = true;
          }
          return;
        }
        if(k=="ArrowLeft"){ omnibox_all_sel=false; if(caret_pos>0){ caret_pos--; while(caret_pos>0 && ((unsigned char)omnibox_text[caret_pos]&0xC0)==0x80) caret_pos--; dirty=true; } return; }
        if(k=="ArrowRight"){
          omnibox_all_sel = false;
          if(caret_pos<omnibox_text.size()){ caret_pos++; while(caret_pos<omnibox_text.size() && ((unsigned char)omnibox_text[caret_pos]&0xC0)==0x80) caret_pos++; dirty=true; }
          return;
        }
        if(k=="Home"){ caret_pos=0; omnibox_all_sel=false; dirty=true; return; }
        if(k=="End"){ caret_pos=omnibox_text.size(); omnibox_all_sel=false; dirty=true; return; }
        if(ev.ctrl && (k=="a"||k=="A")){
          omnibox_all_sel = true;
          caret_pos = omnibox_text.size();
          dirty = true;
          return;
        }
        // los caracteres imprimibles llegan como evento Text (contrato del shell);
        // insertarlos también aquí duplicaba cada tecla ("hola" → "hhoollaa")
      } else {
        // scroll con teclado
        Tab* t = tab();
        if(t && t->layout){
          float doc_h = t->layout->document_height;
          float ch = (float)(vh - content_y);
          float max_scroll = std::max(0.f, doc_h - ch);
          float step = 0;
          if(k=="ArrowDown") step = 60;
          if(k=="ArrowUp") step = -60;
          if(k=="PageDown"||k==" ") step = ch*0.85f;
          if(k=="PageUp") step = -ch*0.85f;
          if(k=="Home") { t->scroll_y = 0; dirty=true; return; }
          if(k=="End") { t->scroll_y = max_scroll; dirty=true; return; }
          if(step != 0){
            t->scroll_y = std::clamp(t->scroll_y + step, 0.f, max_scroll);
            dirty = true;
          }
        }
      }
      break;
    }
    default: break;
  }
}

void BrowserEngine::handle(const InputEvent& ev){
  std::lock_guard lk(mu);
  apply_input(ev);
  // tras un clic pueden cambiar los rects de la UI: recalcular el cursor ya
  // mismo (antes el I-beam del botón "+" se quedaba pegado hasta mover)
  if(ev.type == InputEvent::MouseDown || ev.type == InputEvent::MouseUp)
    update_cursor(ev.x, ev.y);
}

bool BrowserEngine::copy_frame(std::vector<uint8_t>& out, int& w, int& h){
  std::lock_guard lk(mu);
  if(frame.px.empty()) return false;
  out = frame.px;
  w = frame.w; h = frame.h;
  return true;
}

bool BrowserEngine::copy_frame_nowait(std::vector<uint8_t>& out, int& w, int& h,
                                      uint64_t& ver_io, std::string* cursor_out){
  std::unique_lock<std::mutex> lk(mu, std::try_to_lock);
  if(!lk.owns_lock()) return false;          // motor ocupado (fetch/render): no esperar
  if(frame.px.empty()) return false;
  if(version == ver_io) return false;         // sin cambios: ni copiar
  ver_io = version;
  out = frame.px;
  w = frame.w; h = frame.h;
  if(cursor_out) *cursor_out = cursor_state;
  return true;
}

bool BrowserEngine::page_title_nowait(std::string& out){
  std::unique_lock<std::mutex> lk(mu, std::try_to_lock);
  if(!lk.owns_lock()) return false;
  Tab* t = tab();
  out = "JPBrowser";
  if(t){
    std::string title = t->title.empty() ? (t->url.empty() ? "Nueva pestaña" : t->url)
                                          : t->title;
    out = title + " - JPBrowser";
  }
  return true;
}

// ======================== API para servidor ========================
std::vector<uint8_t> BrowserEngine::snapshot_png(){
  std::lock_guard lk(mu);
  return frame.encode_png();
}

std::string BrowserEngine::cursor() const {
  std::lock_guard lk(mu);
  return cursor_state;
}

uint64_t BrowserEngine::frame_version() const {
  std::lock_guard lk(mu);
  return version;
}

void BrowserEngine::notify_frame(){
  // asume mu ya tomado o llamada externa sin lock — usa version++
  version++;
}

void BrowserEngine::wait_dirty(uint64_t since, int timeout_ms){
  // polling simple con condvar en el servidor; aquí solo cedemos
  // el servidor hará el wait — implementado en server.cpp con sleep
  (void)since; (void)timeout_ms;
}

std::string BrowserEngine::debug_info() const {
  std::lock_guard lk(mu);
  std::string s = std::string("JPBrowser v") + kVersion + " | tabs=" + to_str((long)tabs.size());
  if(tab()) s += " | url=" + tab()->url;
  s += " | frame=" + to_str((long)vw) + "x" + to_str((long)vh);
  s += " | ver=" + to_str((long)version);
  return s;
}

} // namespace jp
