// window_win32.cpp — shell nativo de Windows: ventana Win32 + GDI.
//
// Arquitectura anti-congelamiento (3 hilos de lógica):
//   1. Hilo UI (wnd_proc + bucle): SOLO encola input y dibuja desde un caché
//      local. Nunca espera el mutex del motor → jamás "(No responde)".
//   2. Worker: drena la cola, llama engine.handle() (fetch, teclas, clics)
//      y render_if_dirty(). Un fetch largo solo congela al worker.
//   3. El hilo UI recoge el frame con copy_frame_nowait (try_lock) y repinta.
#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string>
#include <vector>
#include <deque>
#include <mutex>
#include <atomic>
#include <thread>
#include <chrono>
#include <cwchar>
#include <cstring>
#include "engine.hpp"
#include "window.hpp"
#include "chromium_view.hpp"

namespace jp {

namespace {

BrowserEngine* g_eng = nullptr;
HWND g_hwnd = nullptr;

// --- cola de input: UI → worker ---
std::mutex g_qm;
std::deque<InputEvent> g_queue;
std::atomic<bool> g_running{false};

// --- caché de frame para pintar (solo lo escribe el hilo UI) ---
std::vector<uint8_t> g_rgba;
std::vector<uint8_t> g_bgra;
int g_fw = 0, g_fh = 0;
bool g_have_frame = false;
HCURSOR g_cur = nullptr;
std::string g_cursor_name = "default";
std::string g_last_title;
bool g_probe = false;   // JPB_PROBE: título diagnóstico para CI
bool g_chromium = false; // motor Blink (WebView2) bajo el chrome propio
int g_chrome_h = 76;     // alto de pestañas + barra (se recalcula al arrancar)

// ajustes / suspensión (solo hilo de UI)
bool g_set_adblock = true, g_set_dnt = true;
int  g_suspend_secs = 0;          // 0 = nunca suspender
bool g_discarded = false;         // la vista está descartada
ULONGLONG g_iconic_since = 0;     // tick en que se minimizó

constexpr int kStartW = 1280;
constexpr int kStartH = 900;

std::string utf16_to_utf8(const wchar_t* s, int len){
  std::string out;
  for(int i = 0; i < len; i++){
    unsigned int c = (unsigned int)s[i];
    if(c >= 0xD800 && c <= 0xDBFF && i + 1 < len &&
       s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF){
      c = 0x10000u + ((c - 0xD800u) << 10) + ((unsigned int)s[i + 1] - 0xDC00u);
      i++;
    }
    if(c < 0x80) out += (char)c;
    else if(c < 0x800){
      out += (char)(0xC0 | (c >> 6));
      out += (char)(0x80 | (c & 0x3F));
    } else if(c < 0x10000){
      out += (char)(0xE0 | (c >> 12));
      out += (char)(0x80 | ((c >> 6) & 0x3F));
      out += (char)(0x80 | (c & 0x3F));
    } else {
      out += (char)(0xF0 | (c >> 18));
      out += (char)(0x80 | ((c >> 12) & 0x3F));
      out += (char)(0x80 | ((c >> 6) & 0x3F));
      out += (char)(0x80 | (c & 0x3F));
    }
  }
  return out;
}

void cur_mods(bool& ctrl, bool& shift, bool& alt){
  ctrl  = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
  shift = (GetKeyState(VK_SHIFT)    & 0x8000) != 0;
  alt   = (GetKeyState(VK_MENU)     & 0x8000) != 0;
}

std::string key_name(WPARAM vk){
  if(vk >= 'A' && vk <= 'Z') return std::string(1, (char)('a' + (vk - 'A')));
  if(vk >= '0' && vk <= '9') return std::string(1, (char)vk);
  switch(vk){
    case VK_RETURN:  return "Enter";
    case VK_ESCAPE:  return "Escape";
    case VK_BACK:    return "Backspace";
    case VK_DELETE:  return "Delete";
    case VK_TAB:     return "Tab";
    case VK_LEFT:    return "ArrowLeft";
    case VK_RIGHT:   return "ArrowRight";
    case VK_UP:      return "ArrowUp";
    case VK_DOWN:    return "ArrowDown";
    case VK_HOME:    return "Home";
    case VK_END:     return "End";
    case VK_PRIOR:   return "PageUp";
    case VK_NEXT:    return "PageDown";
    case VK_SPACE:   return " ";
    case VK_INSERT:  return "Insert";
    case VK_F1:  return "F1";
    case VK_F2:  return "F2";
    case VK_F3:  return "F3";
    case VK_F4:  return "F4";
    case VK_F5:  return "F5";
    case VK_F6:  return "F6";
    case VK_F7:  return "F7";
    case VK_F8:  return "F8";
    case VK_F9:  return "F9";
    case VK_F10: return "F10";
    case VK_F11: return "F11";
    case VK_F12: return "F12";
    default: return "";
  }
}

// encola un evento; los MouseMove pendientes se colapsan (último gana)
void enqueue(const InputEvent& ev){
  std::lock_guard<std::mutex> lk(g_qm);
  if(ev.type == InputEvent::MouseMove){
    for(auto it = g_queue.begin(); it != g_queue.end(); ){
      if(it->type == InputEvent::MouseMove) it = g_queue.erase(it);
      else ++it;
    }
  }
  g_queue.push_back(ev);
  if(g_queue.size() > 512) g_queue.pop_front();  // correa
}

// ---- worker: procesa input y renderiza fuera del hilo de UI ----
void worker_loop(){
  while(g_running.load()){
    InputEvent ev;
    bool have = false;
    {
      std::lock_guard<std::mutex> lk(g_qm);
      if(!g_queue.empty()){
        ev = g_queue.front();
        g_queue.pop_front();
        have = true;
      }
    }
    if(have){
      // no tragarse los errores en silencio: un fallo aquí dejaba la UI muda
      try { g_eng->handle(ev); }
      catch(const std::exception& e){ OutputDebugStringA((std::string("JPBrowser input: ") + e.what() + "\n").c_str()); }
      catch(...){ OutputDebugStringA("JPBrowser input: excepción desconocida\n"); }
      try { g_eng->render_if_dirty(); }
      catch(const std::exception& e){ OutputDebugStringA((std::string("JPBrowser render: ") + e.what() + "\n").c_str()); }
      catch(...){ OutputDebugStringA("JPBrowser render: excepción desconocida\n"); }
    } else {
      std::this_thread::sleep_for(std::chrono::milliseconds(3));
    }
  }
}

void apply_cursor_from_name(const std::string& c){
  HCURSOR nc = LoadCursor(NULL, IDC_ARROW);
  if(c == "pointer") nc = LoadCursor(NULL, IDC_HAND);
  else if(c == "text") nc = LoadCursor(NULL, IDC_IBEAM);
  if(nc != g_cur){
    g_cur = nc;
    if(g_hwnd){
      SetClassLongPtr(g_hwnd, GCLP_HCURSOR, (LONG_PTR)nc);
      SetCursor(nc);
    }
  }
}

void paint(HWND hwnd){
  PAINTSTRUCT ps;
  HDC dc = BeginPaint(hwnd, &ps);
  RECT rc;
  GetClientRect(hwnd, &rc);

  if(g_have_frame && g_fw > 0 && g_fh > 0 && !g_bgra.empty()){
    BITMAPINFO bi{};
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = g_fw;
    bi.bmiHeader.biHeight      = -(LONG)g_fh;   // top-down
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    SetStretchBltMode(dc, COLORONCOLOR);
    StretchDIBits(dc,
                  0, 0, rc.right, rc.bottom,
                  0, 0, g_fw, g_fh,
                  g_bgra.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
  } else {
    HBRUSH br = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(dc, &rc, br);
    DeleteObject(br);
  }
  EndPaint(hwnd, &ps);
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp){
  switch(msg){
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;

    case WM_ERASEBKGND:
      return 1;

    case WM_SIZE: {
      InputEvent ev;
      ev.type = InputEvent::Resize;
      ev.w = (int)LOWORD(lp);
      ev.h = (int)HIWORD(lp);
      enqueue(ev);                 // worker (no el hilo de mensajes) lo aplica
      if(g_chromium && !chromium_is_fullscreen()){
        int h = std::max(0, ev.h - g_chrome_h);
        chromium_resize(0, g_chrome_h, ev.w, h);
      }
      return 0;
    }


    case WM_PAINT:
      paint(hwnd);                 // solo dibuja el caché local: nunca bloquea
      return 0;

    case WM_MOUSEMOVE: {
      InputEvent ev;
      ev.type = InputEvent::MouseMove;
      ev.x = (float)(short)LOWORD(lp);
      ev.y = (float)(short)HIWORD(lp);
      enqueue(ev);
      return 0;
    }

    case WM_LBUTTONDOWN: case WM_LBUTTONUP:
    case WM_MBUTTONDOWN: case WM_MBUTTONUP:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: {
      InputEvent ev;
      ev.type = (msg == WM_LBUTTONDOWN || msg == WM_MBUTTONDOWN || msg == WM_RBUTTONDOWN)
                  ? InputEvent::MouseDown : InputEvent::MouseUp;
      ev.x = (float)(short)LOWORD(lp);
      ev.y = (float)(short)HIWORD(lp);
      ev.button = (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP) ? 0 :
                  (msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP) ? 1 : 2;
      enqueue(ev);
      // Un clic en el chrome (pestañas/barra) devuelve el teclado al shell;
      // si no, seguía escribiendo la página de Blink (no se podía teclear URL).
      if(g_chromium && ev.y < (float)g_chrome_h) SetFocus(hwnd);
      return 0;
    }

    case WM_MOUSEWHEEL: {
      POINT pt;
      pt.x = (short)LOWORD(lp);
      pt.y = (short)HIWORD(lp);
      ScreenToClient(hwnd, &pt);
      InputEvent ev;
      ev.type = InputEvent::Wheel;
      ev.x = (float)pt.x;
      ev.y = (float)pt.y;
      ev.dy = (float)(short)GET_WHEEL_DELTA_WPARAM(wp);  // >0 al subir: natural
      enqueue(ev);
      return 0;
    }

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
      std::string k = key_name(wp);
      if(!k.empty()){
        bool ctrl, shift, alt;
        cur_mods(ctrl, shift, alt);
        InputEvent ev;
        ev.type = InputEvent::KeyDown;
        ev.key = k;
        ev.ctrl = ctrl; ev.shift = shift; ev.alt = alt;
        enqueue(ev);
      }
      if(msg == WM_SYSKEYDOWN) return DefWindowProc(hwnd, msg, wp, lp);
      return 0;
    }

    case WM_KEYUP:
    case WM_SYSKEYUP: {
      std::string k = key_name(wp);
      if(!k.empty()){
        bool ctrl, shift, alt;
        cur_mods(ctrl, shift, alt);
        InputEvent ev;
        ev.type = InputEvent::KeyUp;
        ev.key = k;
        ev.ctrl = ctrl; ev.shift = shift; ev.alt = alt;
        enqueue(ev);
      }
      if(msg == WM_SYSKEYUP) return DefWindowProc(hwnd, msg, wp, lp);
      return 0;
    }

    case WM_CHAR: {
      wchar_t wc = (wchar_t)wp;
      if(wc >= 32 && wc != 127){
        InputEvent ev;
        ev.type = InputEvent::Text;
        ev.text = utf16_to_utf8(&wc, 1);
        enqueue(ev);
      }
      return 0;
    }

    case WM_SETCURSOR:
      if(g_cur){ SetCursor(g_cur); return TRUE; }
      break;
  }
  return DefWindowProc(hwnd, msg, wp, lp);
}

} // namespace

int run_window(BrowserEngine& engine, const std::string& start_url){
  g_eng = &engine;
  {
    wchar_t dummy[8];
    g_probe = GetEnvironmentVariableW(L"JPB_PROBE", dummy, 8) > 0;
  }

  // APIs ANSI (A): en este binario las versiones W escribían el título
  // truncado a1 wchar (verificado en CI: 'J'/'I'/'p'); notepad (control)
  // mostraba títulos completos, así que el workaround es API A + ACP.
  WNDCLASSA wc{};
  wc.lpfnWndProc   = wnd_proc;
  wc.hInstance     = GetModuleHandleA(NULL);
  wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
  wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
  wc.lpszClassName = "JPBrowserWindow";
  if(!RegisterClassA(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS){
    return 1;
  }

  RECT wr{0, 0, kStartW, kStartH};
  DWORD style = WS_OVERLAPPEDWINDOW;
  AdjustWindowRect(&wr, style, FALSE);
  g_hwnd = CreateWindowExA(0, "JPBrowserWindow", "JPBrowser",
                           style,
                           CW_USEDEFAULT, CW_USEDEFAULT,
                           wr.right - wr.left, wr.bottom - wr.top,
                           NULL, NULL, GetModuleHandleA(NULL), NULL);
  if(!g_hwnd) return 1;

  // primera carga síncrona (la ventana aún no existe): frame listo al mostrar
  engine.resize(kStartW, kStartH);
  engine.load(start_url.empty() ? "about:start" : start_url);
  engine.render_if_dirty();

  // La ventana se muestra ANTES de tocar WebView2: inicializarlo puede tardar
  // cientos de ms (o segundos en un runner de CI) y no debe retrasar el shell.
  ShowWindow(g_hwnd, SW_SHOW);
  UpdateWindow(g_hwnd);

  // --- motor Chromium (WebView2) ---
  // El chrome (pestañas + barra) lo pinta nuestro motor; la página la pinta
  // Blink en una vista hija. JPB_LEGACY=1 fuerza el motor propio.
  g_chrome_h = engine.chrome_height();
  {
    char legacy[8] = {0};
    bool want = GetEnvironmentVariableA("JPB_LEGACY", legacy, sizeof legacy) == 0;
    RECT cr{};
    GetClientRect(g_hwnd, &cr);
    int cw = cr.right, chh = cr.bottom - g_chrome_h;
    if(want && chromium_attach(g_hwnd, 0, g_chrome_h, cw, chh)){
      g_chromium = true;
      engine.set_chromium_mode(true);
      // aplicar los ajustes guardados antes de la primera página
      Settings s0 = engine.settings_snapshot();
      g_set_adblock = s0.adblock;
      g_set_dnt = s0.dnt;
      g_suspend_secs = s0.suspend_secs;
      chromium_set_adblock(g_set_adblock);
      chromium_set_dnt(g_set_dnt);
      OutputDebugStringA("JPBrowser: motor Chromium (WebView2) activo\n");
    } else {
      OutputDebugStringA("JPBrowser: WebView2 no disponible; motor propio\n");
    }
  }

  g_running = true;
  std::thread(worker_loop).detach();

  uint64_t ver = 0;
  bool running = true;
  while(running){
    MSG msg;
    while(PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)){
      if(msg.message == WM_QUIT){ running = false; break; }
      TranslateMessage(&msg);
      DispatchMessage(&msg);
    }
    if(!running) break;

    // título de la ventana = pestaña activa (sin bloquear)
    if(g_probe){
      static bool probed = false;
      if(!probed){
        probed = true;
        char pre[256]; pre[0] = 0;
        int glen = GetWindowTextA(g_hwnd, pre, 256);
        char msg[256];
        snprintf(msg, sizeof msg, "probe ANSI ok gt=%d prev='%s'", glen, pre);
        SetWindowTextA(g_hwnd, msg);          // test A: debe verse completo
        SetWindowTextW(g_hwnd, L"WTEST");     // test W (se espera truncado)
        SetWindowTextA(g_hwnd, msg);          // el que debe prevalecer
      }
    } else {
      std::string title;
      if(engine.page_title_nowait(title) && title != g_last_title){
        g_last_title = title;
        // UTF-8 → wide → ACP (título ANSI de la ventana)
        int wn = MultiByteToWideChar(CP_UTF8, 0, title.c_str(), -1, NULL, 0);
        std::wstring wt(wn, 0);
        MultiByteToWideChar(CP_UTF8, 0, title.c_str(), -1, &wt[0], wn);
        char acp[512];
        int an = WideCharToMultiByte(CP_ACP, 0, wt.c_str(), -1, acp, (int)sizeof acp, NULL, NULL);
        if(an > 0) SetWindowTextA(g_hwnd, acp);
      }
    }

    // --- navegación pendiente desde el shell → vista Chromium ---
    if(g_chromium){
      std::string nav;
      if(engine.take_pending_nav(nav)){
        chromium_show(true);
        chromium_navigate(nav);
        chromium_focus();
      }
      // Los metadatos van encolados al worker: tocarlos aquí tomaba el mutex
      // del motor y congelaba la ventana durante un fetch.
      std::string t, u;
      bool have_t = chromium_take_title(t);
      bool have_u = chromium_take_url(u);
      if(have_t || have_u){
        InputEvent ev;
        ev.type = InputEvent::PageMeta;
        ev.url = have_u ? u : std::string();
        ev.title = have_t ? t : std::string();
        enqueue(ev);
      }
      if(chromium_take_nav_done()){
        InputEvent ev;
        ev.type = InputEvent::PageMeta;
        enqueue(ev);
      }
      if(engine.take_chromium_hide()){
        chromium_show(false);
        SetFocus(g_hwnd);   // el teclado vuelve al shell (bug del botón "+")
      }
      std::string hv;
      if(chromium_take_hover(hv)){
        InputEvent ev;
        ev.type = InputEvent::SetHover;
        ev.href = hv;
        enqueue(ev);
      }
      // find in page
      if(engine.take_find_changed()) chromium_find(engine.find_query, engine.find_dir);

      // ajustes: privacidad en caliente y borrado de datos
      Settings s = engine.settings_snapshot();
      if(s.adblock != g_set_adblock || s.dnt != g_set_dnt){
        g_set_adblock = s.adblock;
        g_set_dnt = s.dnt;
        chromium_set_adblock(s.adblock);
        chromium_set_dnt(s.dnt);
      }
      g_suspend_secs = s.suspend_secs;
      if(engine.take_clear_data()) chromium_clear_data();

      // suspensión: minimizada N segundos → se libera la página
      bool iconic = IsIconic(g_hwnd) != FALSE;
      if(iconic){
        if(g_iconic_since == 0) g_iconic_since = GetTickCount64();
        else if(g_suspend_secs > 0 && !g_discarded &&
                GetTickCount64() - g_iconic_since >= (ULONGLONG)g_suspend_secs * 1000){
          if(chromium_discard()) g_discarded = true;
        }
      } else {
        g_iconic_since = 0;
        if(g_discarded){ chromium_wake(); g_discarded = false; }
      }
      // sincronizar alto del chrome (find bar) y redimensionar
      if(!chromium_is_fullscreen() && g_chrome_h != engine.chrome_height()){
        g_chrome_h = engine.chrome_height();
        RECT cr; GetClientRect(g_hwnd, &cr);
        int h = std::max(0, (int)cr.bottom - g_chrome_h);
        chromium_resize(0, g_chrome_h, (int)cr.right, h);
      }
    }

    // recoger frame NUEVO si el motor no está ocupado (nunca espera)
    if(engine.copy_frame_nowait(g_rgba, g_fw, g_fh, ver, &g_cursor_name)){
      const size_t n = (size_t)g_fw * (size_t)g_fh;
      g_bgra.resize(n * 4);
      for(size_t i = 0; i < n; i++){
        g_bgra[i * 4 + 0] = g_rgba[i * 4 + 2];
        g_bgra[i * 4 + 1] = g_rgba[i * 4 + 1];
        g_bgra[i * 4 + 2] = g_rgba[i * 4 + 0];
        g_bgra[i * 4 + 3] = 0;
      }
      g_have_frame = true;
      apply_cursor_from_name(g_cursor_name);
      InvalidateRect(g_hwnd, NULL, FALSE);
    }

    MsgWaitForMultipleObjects(0, NULL, FALSE, 8, QS_ALLINPUT);
  }

  // el worker puede estar en un fetch: se le deja terminar (engine en heap
  // no se libera) mientras ExitProcess lo mata al cerrar el proceso.
  g_running = false;
  return 0;
}

} // namespace jp

#else // no Windows: unidad vacía
namespace jp { int window_win32_unused = 0; }
#endif
