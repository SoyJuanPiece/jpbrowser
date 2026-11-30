// chromium_view.cpp — integración de WebView2 (Blink/Chromium de Windows).
//
// Se usa la API COM oficial del SDK, cargando WebView2Loader.dll con
// LoadLibrary para no depender del .lib de MSVC (el proyecto compila con
// MinGW-w64). Todas las llamadas van en el hilo de UI: WebView2 es
// thread-affine, así que el shell consume las navegaciones pendientes desde
// su bucle de mensajes (ver window_win32.cpp).
#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <string>
#include <mutex>
#include <cctype>
#include <cstring>
#include <cstdio>
#include "chromium_view.hpp"
#include "WebView2.h"

namespace jp {
namespace {

std::mutex g_mu;
std::string g_title, g_url, g_hover;
bool g_title_new = false, g_url_new = false, g_nav_done = false, g_hover_new = false;
bool g_ready = false;
bool g_fullscreen = false;

ICoreWebView2Controller* g_controller = nullptr;
ICoreWebView2* g_webview = nullptr;
ICoreWebView2Environment* g_env = nullptr;
HMODULE g_loader = nullptr;

std::string wide_to_utf8(const wchar_t* s){
  if(!s) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
  if(n <= 1) return {};
  std::string out((size_t)n - 1, '\0');
  WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), n, nullptr, nullptr);
  return out;
}

std::wstring utf8_to_wide(const std::string& s){
  if(s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
  std::wstring out((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), n);
  if(!out.empty() && out.back() == L'\0') out.pop_back();
  return out;
}

// ---- bloqueo de anuncios y trackers (privacidad + eficiencia) ----
// Bloquea peticiones de dominios de publicidad/seguimiento de terceros.
// No toca el dominio del sitio, así que no rompe la navegación normal.
bool host_matches(const std::string& host, const char* dom){
  size_t dl = std::char_traits<char>::length(dom);
  if(host.size() < dl) return false;
  if(host.compare(host.size()-dl, dl, dom) != 0) return false;
  if(host.size() == dl) return true;
  return host[host.size()-dl-1] == '.';
}

bool is_blocked(const std::string& url){
  static const bool enabled = []{
    char b[8] = {0};
    DWORD n = GetEnvironmentVariableA("JPBROWSER_ADBLOCK", b, 8);
    return !(n > 0 && b[0] == '0');
  }();
  if(!enabled) return false;
  static const char* const kBlock[] = {
    "doubleclick.net","googlesyndication.com","google-analytics.com",
    "googletagmanager.com","googleadservices.com","adservice.google.com",
    "scorecardresearch.com","connect.facebook.net","an.facebook.com",
    "adnxs.com","taboola.com","outbrain.com","criteo.com","criteo.net",
    "amazon-adsystem.com","quantserve.com","moatads.com","adsrvr.org",
    "rubiconproject.com","pubmatic.com","openx.net","casalemedia.com",
    "2mdn.net","appnexus.com","bat.bing.com","ads.yahoo.com",
    "media.net","sharethrough.com","teads.tv","smartadserver.com",
    "adform.net","yieldmo.com","zedo.com","advertising.com"
  };
  size_t sch = url.find("://");
  if(sch == std::string::npos) return false;
  size_t start = sch + 3;
  size_t end = url.find('/', start);
  std::string host = url.substr(start, end == std::string::npos ? std::string::npos : end - start);
  size_t colon = host.find(':');
  if(colon != std::string::npos) host.resize(colon);
  for(char& c : host) c = (char)std::tolower((unsigned char)c);
  if(host.empty()) return false;
  for(const char* d : kBlock) if(host_matches(host, d)) return true;
  return false;
}

// Registra cada bloqueo en %LOCALAPPDATA%\JPBrowser\adblock.log para poder
// verificar en CI que el bloqueador realmente dispara. Barato y apagable.
void log_blocked(const std::string& url){
  static const std::string path = []{
    char buf[MAX_PATH] = {0};
    if(GetEnvironmentVariableA("LOCALAPPDATA", buf, MAX_PATH) == 0) return std::string();
    std::string dir = std::string(buf) + "\\JPBrowser";
    CreateDirectoryA(dir.c_str(), nullptr);
    return dir + "\\adblock.log";
  }();
  if(path.empty()) return;
  FILE* f = std::fopen(path.c_str(), "a");
  if(!f) return;
  std::fputs(url.c_str(), f);
  std::fputc('\n', f);
  std::fclose(f);
}

// ---- handlers COM mínimos (sin WRL, que es solo de MSVC) ----
// El contador y el delete viven en CADA clase: liberar desde una base de
// tamaño distinto corrompía el heap de Windows (c0000374 al navegar).
#define JP_COM_REFS(IFACE)                                                              \
  ULONG refs = 1;                                                                       \
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** ppv) override {                \
    if(!ppv) return E_POINTER;                                                          \
    *ppv = static_cast<IFACE*>(this);                                                   \
    refs++;                                                                             \
    return S_OK;                                                                        \
  }                                                                                     \
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }                           \
  ULONG STDMETHODCALLTYPE Release() override {                                          \
    ULONG r = --refs;                                                                   \
    if(!r) { delete this; return 0; }                                                   \
    return r;                                                                           \
  }

struct EnvHandler : ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler {
  JP_COM_REFS(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler)
  HRESULT STDMETHODCALLTYPE Invoke(HRESULT, ICoreWebView2Environment* env) override;
};

// La creación del controller necesita el HWND padre y el rectángulo.
HWND g_parent = nullptr;
RECT g_bounds{0, 0, 0, 0};

struct ControllerHandler : ICoreWebView2CreateCoreWebView2ControllerCompletedHandler {
  JP_COM_REFS(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler)
  HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr, ICoreWebView2Controller* c) override;
};

struct TitleHandler : ICoreWebView2DocumentTitleChangedEventHandler {
  JP_COM_REFS(ICoreWebView2DocumentTitleChangedEventHandler)
  HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, IUnknown*) override {
    LPWSTR t = nullptr;
    if(sender && SUCCEEDED(sender->get_DocumentTitle(&t)) && t){
      std::lock_guard lk(g_mu);
      g_title = wide_to_utf8(t);
      g_title_new = true;
      CoTaskMemFree(t);
    }
    return S_OK;
  }
};

struct SourceHandler : ICoreWebView2SourceChangedEventHandler {
  JP_COM_REFS(ICoreWebView2SourceChangedEventHandler)
  HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, ICoreWebView2SourceChangedEventArgs*) override {
    LPWSTR u = nullptr;
    if(sender && SUCCEEDED(sender->get_Source(&u)) && u){
      std::lock_guard lk(g_mu);
      g_url = wide_to_utf8(u);
      g_url_new = true;
      CoTaskMemFree(u);
    }
    return S_OK;
  }
};

struct NavHandler : ICoreWebView2NavigationCompletedEventHandler {
  JP_COM_REFS(ICoreWebView2NavigationCompletedEventHandler)
  HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs*) override {
    std::lock_guard lk(g_mu);
    g_nav_done = true;
    return S_OK;
  }
};

struct ResourceHandler : ICoreWebView2WebResourceRequestedEventHandler {
  JP_COM_REFS(ICoreWebView2WebResourceRequestedEventHandler)
  HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) override {
    ICoreWebView2WebResourceRequest* req = nullptr;
    if(args && SUCCEEDED(args->get_Request(&req)) && req){
      LPWSTR uri = nullptr;
      if(SUCCEEDED(req->get_Uri(&uri)) && uri){
        std::string u = wide_to_utf8(uri);
        CoTaskMemFree(uri);
        if(is_blocked(u) && g_env){
          log_blocked(u);
          ICoreWebView2WebResourceResponse* resp = nullptr;
          if(SUCCEEDED(g_env->CreateWebResourceResponse(nullptr, 403, L"Blocked",
                L"Content-Type: text/plain", &resp)) && resp){
            args->put_Response(resp);
            resp->Release();
          }
        }
      }
      req->Release();
    }
    return S_OK;
  }
};

struct WebMsgHandler : ICoreWebView2WebMessageReceivedEventHandler {
  JP_COM_REFS(ICoreWebView2WebMessageReceivedEventHandler)
  HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) override {
    LPWSTR json = nullptr;
    if(args && SUCCEEDED(args->get_WebMessageAsJson(&json)) && json){
      std::string s = wide_to_utf8(json);
      CoTaskMemFree(json);
      std::string href;
      size_t p = s.find("\"href\"");
      if(p != std::string::npos){
        size_t q = s.find(':', p);
        if(q != std::string::npos){
          size_t a = s.find('"', q + 1);
          if(a != std::string::npos){
            size_t b = s.find('"', a + 1);
            if(b != std::string::npos) href = s.substr(a + 1, b - a - 1);
          }
        }
      }
      std::lock_guard lk(g_mu);
      g_hover = href;
      g_hover_new = true;
    }
    return S_OK;
  }
};

struct ScriptHandler : ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler {
  JP_COM_REFS(ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler)
  HRESULT STDMETHODCALLTYPE Invoke(HRESULT, LPCWSTR) override { return S_OK; }
};

struct FullscreenHandler : ICoreWebView2ContainsFullScreenElementChangedEventHandler {
  JP_COM_REFS(ICoreWebView2ContainsFullScreenElementChangedEventHandler)
  HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, IUnknown*) override {
    BOOL fs = FALSE;
    if(sender) sender->get_ContainsFullScreenElement(&fs);
    g_fullscreen = (fs == TRUE);
    if(g_controller){
      if(g_fullscreen){
        RECT cr; GetClientRect(g_parent, &cr);
        g_controller->put_Bounds(cr);
      } else {
        g_controller->put_Bounds(g_bounds);
      }
      g_controller->put_IsVisible(TRUE);
    }
    return S_OK;
  }
};

HRESULT EnvHandler::Invoke(HRESULT hr, ICoreWebView2Environment* env){
  if(FAILED(hr) || !env) return S_OK;
  if(!g_env){ g_env = env; g_env->AddRef(); }
  auto* h = new ControllerHandler();
  env->CreateCoreWebView2Controller(g_parent, h);
  h->Release();
  return S_OK;
}

HRESULT ControllerHandler::Invoke(HRESULT hr, ICoreWebView2Controller* c){
  if(FAILED(hr) || !c) return S_OK;
  g_controller = c;
  g_controller->AddRef();
  g_controller->put_Bounds(g_bounds);
  if(FAILED(g_controller->get_CoreWebView2(&g_webview)) || !g_webview) return S_OK;
  g_webview->AddRef();

  auto* th = new TitleHandler();
  EventRegistrationToken tok{};
  g_webview->add_DocumentTitleChanged(th, &tok);
  th->Release();

  auto* sh = new SourceHandler();
  g_webview->add_SourceChanged(sh, &tok);
  sh->Release();

  auto* nh = new NavHandler();
  g_webview->add_NavigationCompleted(nh, &tok);
  nh->Release();

  auto* fh = new FullscreenHandler();
  g_webview->add_ContainsFullScreenElementChanged(fh, &tok);
  fh->Release();

  // bloqueador de anuncios/trackers
  g_webview->AddWebResourceRequestedFilter(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
  auto* rh = new ResourceHandler();
  g_webview->add_WebResourceRequested(rh, &tok);
  rh->Release();

  ICoreWebView2Settings* st = nullptr;
  if(SUCCEEDED(g_webview->get_Settings(&st)) && st){
    st->put_AreDefaultContextMenusEnabled(TRUE);
    st->put_IsStatusBarEnabled(FALSE);
    st->put_AreDevToolsEnabled(TRUE);
    ICoreWebView2Settings3* st3 = nullptr;
    if(SUCCEEDED(g_webview->QueryInterface(IID_ICoreWebView2Settings3, (void**)&st3)) && st3){
      st3->put_AreBrowserAcceleratorKeysEnabled(TRUE);
      st3->Release();
    }
    st->Release();
  }

  // Enviar a nuestro shell el enlace bajo el cursor (barra de estado).
  auto* wh = new WebMsgHandler();
  EventRegistrationToken wtok{};
  g_webview->add_WebMessageReceived(wh, &wtok);
  wh->Release();

  const wchar_t* script =
    L"document.addEventListener('mouseover',function(e){"
    L"var a=e.target&&e.target.closest?e.target.closest('a'):null;"
    L"var h=a?(a.getAttribute('href')||''):'';"
    L"if(window.chrome&&window.chrome.webview)window.chrome.webview.postMessage({type:'hover',href:h});"
    L"});"
    L"document.addEventListener('mouseout',function(e){"
    L"if(window.chrome&&window.chrome.webview)window.chrome.webview.postMessage({type:'hover',href:''});"
    L"});";
  auto* sch = new ScriptHandler();
  g_webview->AddScriptToExecuteOnDocumentCreated(script, sch);
  sch->Release();

  g_controller->put_IsVisible(FALSE); // se muestra al primer http(s)
  g_ready = true;
  return S_OK;
}

// Deja correr los callbacks asíncronos de WebView2 hasta que `done` sea true.
template <class F>
bool pump_until(F done, DWORD timeout_ms){
  DWORD t0 = GetTickCount();
  for(;;){
    if(done()) return true;
    MSG m;
    while(PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE)){
      TranslateMessage(&m);
      DispatchMessageA(&m);
    }
    if(GetTickCount() - t0 > timeout_ms) return false;
    Sleep(5);
  }
}

using PFN_CreateEnv = HRESULT (STDMETHODCALLTYPE*)(PCWSTR, PCWSTR, ICoreWebView2EnvironmentOptions*,
                                                  ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);

PFN_CreateEnv load_create_env(){
  if(g_loader) return (PFN_CreateEnv)GetProcAddress(g_loader, "CreateCoreWebView2EnvironmentWithOptions");
  wchar_t exe[MAX_PATH];
  DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
  std::wstring dir(exe, n);
  size_t slash = dir.find_last_of(L"\\/");
  if(slash != std::wstring::npos) dir.resize(slash + 1);
  else dir.clear();
  g_loader = LoadLibraryW((dir + L"WebView2Loader.dll").c_str());
  if(!g_loader) g_loader = LoadLibraryW(L"WebView2Loader.dll");
  if(!g_loader) return nullptr;
  return (PFN_CreateEnv)GetProcAddress(g_loader, "CreateCoreWebView2EnvironmentWithOptions");
}

} // namespace

bool chromium_attach(HWND parent, int x, int y, int w, int h){
  auto create = load_create_env();
  if(!create) return false;

  g_parent = parent;
  g_bounds = RECT{x, y, x + w, y + h};

  // WebView2 exige Apartamento de un solo hilo en el hilo que crea la vista.
  HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  bool must_uninit = SUCCEEDED(co);

  // Carpeta de datos propia: el .exe puede estar en Program Files (sin
  // permiso de escritura) y WebView2 necesita un perfil escribible.
  wchar_t appdata[MAX_PATH] = {0};
  std::wstring user_data;
  if(GetEnvironmentVariableW(L"LOCALAPPDATA", appdata, MAX_PATH) > 0){
    user_data = appdata;
    user_data += L"\\JPBrowser\\WebView2";
    CreateDirectoryW((appdata + std::wstring(L"\\JPBrowser")).c_str(), nullptr);
    CreateDirectoryW(user_data.c_str(), nullptr);
  }

  auto* eh = new EnvHandler();
  HRESULT hr = create(nullptr, user_data.empty() ? nullptr : user_data.c_str(), nullptr, eh);
  eh->Release();
  if(FAILED(hr)){ if(must_uninit) CoUninitialize(); return false; }

  bool ok = pump_until([]{ return g_ready; }, 3000);
  if(!ok || !g_ready){ if(must_uninit) CoUninitialize(); return false; }
  return true;
}

void chromium_resize(int x, int y, int w, int h){
  if(!g_controller || w <= 0 || h <= 0) return;
  g_bounds = RECT{x, y, x + w, y + h};
  g_controller->put_Bounds(g_bounds);
}

void chromium_navigate(const std::string& url){
  if(!g_webview || url.empty()) return;
  std::wstring w = utf8_to_wide(url);
  g_webview->Navigate(w.c_str());
}

void chromium_show(bool on){
  if(!g_controller) return;
  g_controller->put_IsVisible(on ? TRUE : FALSE);
  if(on) g_controller->put_Bounds(g_bounds);
}

void chromium_find(const std::string& query){
  if(!g_webview || query.empty()) return;
  std::string esc;
  for(char c : query){
    if(c == '\\') esc += "\\\\";
    else if(c == '\'') esc += "\\\'";
    else if(c == '\n') esc += "\\n";
    else esc += c;
  }
  std::string script = "try{ window.find('" + esc + "', false, false, true, false, false, false); }catch(e){}";
  std::wstring w(script.begin(), script.end());
  g_webview->ExecuteScript(w.c_str(), nullptr);
}

bool chromium_is_fullscreen(){ return g_fullscreen; }

void chromium_focus(){
  if(!g_controller) return;
  g_controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
}

bool chromium_take_title(std::string& out){
  std::lock_guard lk(g_mu);
  if(!g_title_new) return false;
  out = g_title;
  g_title_new = false;
  return true;
}

bool chromium_take_url(std::string& out){
  std::lock_guard lk(g_mu);
  if(!g_url_new) return false;
  out = g_url;
  g_url_new = false;
  return true;
}

bool chromium_take_nav_done(){
  std::lock_guard lk(g_mu);
  bool v = g_nav_done;
  g_nav_done = false;
  return v;
}


bool chromium_take_hover(std::string& out){
  std::lock_guard lk(g_mu);
  if(!g_hover_new) return false;
  out = g_hover;
  g_hover_new = false;
  return true;
}

} // namespace jp

#endif
