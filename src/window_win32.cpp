// window_win32.cpp — shell nativo de Windows: ventana Win32 + GDI.
// Dibuja el framebuffer del motor directamente (RGBA→BGRA, StretchDIBits)
// y traduce input del sistema operativo a InputEvent. Sin dependencias de
// navegadores ni librerías externas.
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
#include <cstring>
#include "engine.hpp"
#include "window.hpp"

namespace jp {

namespace {

BrowserEngine* g_eng = nullptr;
HWND g_hwnd = nullptr;
std::vector<uint8_t> g_bgra;      // buffer de conversión para GDI
HCURSOR g_cur = nullptr;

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

// VK → nombre tipo e.key del navegador (solo las que el motor consume)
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

void send_key(bool down, WPARAM vk){
  if(!g_eng) return;
  std::string k = key_name(vk);
  if(k.empty()) return;
  bool ctrl, shift, alt;
  cur_mods(ctrl, shift, alt);
  InputEvent ev;
  ev.type = down ? InputEvent::KeyDown : InputEvent::KeyUp;
  ev.key = k;
  ev.ctrl = ctrl; ev.shift = shift; ev.alt = alt; ev.meta = false;
  g_eng->handle(ev);
}

void apply_engine_cursor(){
  if(!g_eng || !g_hwnd) return;
  std::string c = g_eng->cursor();
  HCURSOR nc = LoadCursor(NULL, IDC_ARROW);
  if(c == "pointer") nc = LoadCursor(NULL, IDC_HAND);
  else if(c == "text") nc = LoadCursor(NULL, IDC_IBEAM);
  if(nc != g_cur){
    g_cur = nc;
    SetClassLongPtr(g_hwnd, GCLP_HCURSOR, (LONG_PTR)nc);
    SetCursor(nc);
  }
}

void paint(HWND hwnd){
  PAINTSTRUCT ps;
  HDC dc = BeginPaint(hwnd, &ps);
  RECT rc;
  GetClientRect(hwnd, &rc);

  int w = 0, h = 0;
  static std::vector<uint8_t> rgba;
  if(g_eng && g_eng->copy_frame(rgba, w, h) && w > 0 && h > 0){
    const size_t n = (size_t)w * (size_t)h;
    g_bgra.resize(n * 4);
    for(size_t i = 0; i < n; i++){
      g_bgra[i * 4 + 0] = rgba[i * 4 + 2];  // B
      g_bgra[i * 4 + 1] = rgba[i * 4 + 1];  // G
      g_bgra[i * 4 + 2] = rgba[i * 4 + 0];  // R
      g_bgra[i * 4 + 3] = 0;
    }
    BITMAPINFO bi{};
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = w;
    bi.bmiHeader.biHeight      = -(LONG)h;   // top-down
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    SetStretchBltMode(dc, COLORONCOLOR);
    StretchDIBits(dc,
                  0, 0, rc.right, rc.bottom,          // destino (cliente)
                  0, 0, w, h,                          // origen (frame)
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
      return 1;  // el frame pinta todo: evita parpadeo

    case WM_SIZE: {
      if(g_eng){
        InputEvent ev;
        ev.type = InputEvent::Resize;
        ev.w = (int)LOWORD(lp);
        ev.h = (int)HIWORD(lp);
        g_eng->handle(ev);
      }
      return 0;
    }

    case WM_PAINT:
      paint(hwnd);
      return 0;

    case WM_MOUSEMOVE: {
      if(g_eng){
        InputEvent ev;
        ev.type = InputEvent::MouseMove;
        ev.x = (float)(short)LOWORD(lp);
        ev.y = (float)(short)HIWORD(lp);
        g_eng->handle(ev);
      }
      apply_engine_cursor();
      return 0;
    }

    case WM_LBUTTONDOWN: case WM_LBUTTONUP:
    case WM_MBUTTONDOWN: case WM_MBUTTONUP:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: {
      if(g_eng){
        InputEvent ev;
        ev.type = (msg == WM_LBUTTONDOWN || msg == WM_MBUTTONDOWN || msg == WM_RBUTTONDOWN)
                    ? InputEvent::MouseDown : InputEvent::MouseUp;
        ev.x = (float)(short)LOWORD(lp);
        ev.y = (float)(short)HIWORD(lp);
        ev.button = (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP) ? 0 :
                    (msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP) ? 1 : 2;
        g_eng->handle(ev);
      }
      return 0;
    }

    case WM_MOUSEWHEEL: {
      if(g_eng){
        POINT pt;
        pt.x = (short)LOWORD(lp);
        pt.y = (short)HIWORD(lp);
        ScreenToClient(hwnd, &pt);
        InputEvent ev;
        ev.type = InputEvent::Wheel;
        ev.x = (float)pt.x;
        ev.y = (float)pt.y;
        // WHEEL_DELTA>0 al girar hacia arriba → dy>0 sube (scroll natural)
        ev.dy = (float)(short)GET_WHEEL_DELTA_WPARAM(wp);
        g_eng->handle(ev);
      }
      return 0;
    }

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
      send_key(true, wp);
      if(msg == WM_SYSKEYDOWN) return DefWindowProc(hwnd, msg, wp, lp); // Alt+F4 etc.
      return 0;

    case WM_KEYUP:
    case WM_SYSKEYUP:
      send_key(false, wp);
      if(msg == WM_SYSKEYUP) return DefWindowProc(hwnd, msg, wp, lp);
      return 0;

    case WM_CHAR: {
      wchar_t wc = (wchar_t)wp;
      if(g_eng && wc >= 32 && wc != 127){   // solo imprimibles (texto del omnibox)
        InputEvent ev;
        ev.type = InputEvent::Text;
        ev.text = utf16_to_utf8(&wc, 1);
        g_eng->handle(ev);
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

  WNDCLASSW wc{};
  wc.lpfnWndProc   = wnd_proc;
  wc.hInstance     = GetModuleHandleW(NULL);
  wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
  wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
  wc.lpszClassName = L"JPBrowserWindow";
  if(!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS){
    return 1;
  }

  RECT wr{0, 0, kStartW, kStartH};
  DWORD style = WS_OVERLAPPEDWINDOW;
  AdjustWindowRect(&wr, style, FALSE);
  g_hwnd = CreateWindowExW(0, L"JPBrowserWindow", L"JPBrowser",
                           style,
                           CW_USEDEFAULT, CW_USEDEFAULT,
                           wr.right - wr.left, wr.bottom - wr.top,
                           NULL, NULL, GetModuleHandleW(NULL), NULL);
  if(!g_hwnd) return 1;

  engine.resize(kStartW, kStartH);
  engine.load(start_url.empty() ? "about:start" : start_url);
  engine.render_if_dirty();

  ShowWindow(g_hwnd, SW_SHOW);
  UpdateWindow(g_hwnd);

  uint64_t painted = 0;
  bool running = true;
  while(running){
    MSG msg;
    while(PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)){
      if(msg.message == WM_QUIT){ running = false; break; }
      TranslateMessage(&msg);
      DispatchMessage(&msg);
    }
    if(!running) break;

    engine.render_if_dirty();
    uint64_t v = engine.frame_version();
    if(v != painted){
      painted = v;
      InvalidateRect(g_hwnd, NULL, FALSE);
    }
    // 8 ms de espera: repinta rápido sin quemar CPU
    MsgWaitForMultipleObjects(0, NULL, FALSE, 8, QS_ALLINPUT);
  }
  g_eng = nullptr;
  g_hwnd = nullptr;
  return 0;
}

} // namespace jp

#else // no Windows: unidad vacía (la ventana nativa solo existe en Win32)
namespace jp { int window_win32_unused = 0; }
#endif
