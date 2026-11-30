// engine.hpp — motor del navegador: pestañas, navegación, chrome UI, input, render
#pragma once
#include <string>
#include <vector>
#include <memory>
#include <mutex>
#include <atomic>
#include "canvas.hpp"
#include "layout.hpp"
#include "html.hpp"
#include "css.hpp"

namespace jp {

struct Tab {
  std::string url;
  std::string title;
  std::vector<std::string> history;
  int hist_idx = -1;
  std::unique_ptr<Document> doc;
  Stylesheet sheet;
  std::unique_ptr<LayoutResult> layout;
  float scroll_x = 0, scroll_y = 0;
  bool loading = false;
  bool web = false;        // la pinta Blink (WebView2), no el motor propio
  bool suspended = false;  // descartada por inactividad (memoria liberada)
  std::string error;
};

// ajustes persistentes (settings.txt en %APPDATA%\JPBrowser)
struct Settings {
  bool adblock = true;     // bloqueador de anuncios/trackers
  bool dnt = true;         // enviar DNT + Sec-GPC
  int suspend_secs = 300;  // minutos inactivo antes de descartar (0 = nunca)
};

// eventos de input del cliente
struct InputEvent {
  enum Type { MouseMove, MouseDown, MouseUp, Wheel, KeyDown, KeyUp, Text, Resize, Focus, Blur,
              SetHover, PageMeta };
  Type type = MouseMove;
  float x=0, y=0;
  float dx=0, dy=0;       // wheel
  int button=0;
  std::string key;        // "Enter","Backspace","ArrowLeft","a","F5"...
  std::string text;       // caracteres insertados / href en SetHover
  std::string href;       // SetHover: enlace bajo el cursor
  std::string url;        // PageMeta: URL real de la página
  std::string title;      // PageMeta: título real de la página
  bool ctrl=false, shift=false, alt=false, meta=false;
  int w=0, h=0;           // resize
};

class BrowserEngine {
public:
  static constexpr const char* kVersion = "0.8.0";

  BrowserEngine();

  void resize(int w, int h);
  void load(const std::string& url);          // navega en la pestaña activa
  void load_async(const std::string& url);    // ida con estado loading

  void handle(const InputEvent& ev);

  // renderiza frame completo (chrome + contenido) si está sucio
  // devuelve true si hubo cambios
  bool render_if_dirty();

  // acceso para el servidor
  std::vector<uint8_t> snapshot_png();        // PNG del frame actual
  bool copy_frame(std::vector<uint8_t>& out, int& w, int& h); // RGBA8 crudo (ventana nativa)
  // Igual pero sin bloquear jamás: false si el motor está ocupado o si la
  // versión `ver_io` ya es la actual (no copia en ese caso). Para hilos de UI.
  bool copy_frame_nowait(std::vector<uint8_t>& out, int& w, int& h,
                         uint64_t& ver_io, std::string* cursor_out = nullptr);
  // Título de la pestaña activa sin bloquear (false = motor ocupado).
  bool page_title_nowait(std::string& out);
  std::string cursor() const;                 // "default"|"pointer"|"text"|"grab"
  uint64_t frame_version() const;
  int width() const { return vw; }
  int height() const { return vh; }
  void wait_dirty(uint64_t since, int timeout_ms); // para long-poll
  void notify_frame();

  // --- marcadores ---
  struct Bookmark { std::string title; std::string url; };
  std::vector<Bookmark> bookmarks;
  void load_bookmarks();
  void add_bookmark(const std::string& title, const std::string& url);
  void remove_bookmark(size_t idx);
  void save_bookmarks() const;

  // --- modo Chromium (WebView2 en Windows) ---
  // El shell sigue siendo nuestro (pestañas, barra, historial, about:start);
  // las webs http(s) las pinta Blink, el motor de Edge/Chrome, dentro de una
  // vista hija. Así YouTube/GitHub se ven igual que en Chrome sin perder la UI.
  void set_chromium_mode(bool on){ chromium_mode.store(on); }
  bool chromium_set() const { return chromium_mode.load(); }
  // URL que el shell debe abrir en la vista Chromium (vacía si no hay).
  bool take_pending_nav(std::string& out);
  bool take_chromium_hide();
  // La vista Chromium informa título/URL reales (redirecciones, SPA).
  void set_page_meta(const std::string& url, const std::string& title);
  void set_hover_href(const std::string& h){ std::lock_guard lk(mu); hover_href = h; }
  bool find_mode = false;
  std::string find_query;
  bool find_dir = false;      // true = buscar hacia atrás (Shift+Enter)
  bool find_changed = false;
  bool take_find_changed(){ bool v = find_changed; find_changed = false; return v; }

  // --- ajustes ---
  Settings settings_snapshot() const;
  void load_settings();
  void save_settings() const;
  // ¿la pestaña activa la pinta Blink? (las internas usan el motor propio)
  bool active_is_web() const;
  // El shell consume esto para borrar los datos de navegación de WebView2.
  bool take_clear_data(){ return clear_data_pending.exchange(false); }
  int chrome_height() const { return (int)(tab_bar_h + toolbar_h + 28 + (find_mode ? 32 : 0)); }

  std::string debug_info() const;

private:
  mutable std::mutex mu;
  int vw = 1280, vh = 800;
  Canvas frame;
  uint64_t version = 0;
  bool dirty = true;
  std::string cursor_state = "default";

  std::atomic<bool> chromium_mode{false};
  std::mutex nav_mu;
  std::string pending_nav;
  std::atomic<bool> chromium_hide_pending{false};
  std::atomic<bool> clear_data_pending{false};
  Settings settings;
  // espejo sin lock para el hilo de UI (ver settings_snapshot)
  std::atomic<int> cfg_bits{3};      // bit0 adblock, bit1 dnt
  std::atomic<int> cfg_suspend{300};
  void publish_settings();
  bool omnibox_all_sel = false;

  std::vector<std::unique_ptr<Tab>> tabs;
  int active_tab = 0;

  // chrome
  float tab_bar_h = 36;
  float toolbar_h = 40;
  float status_h = 0; // dinámico
  bool omnibox_focused = false;
  std::string omnibox_text;
  size_t caret_pos = 0;
  std::string hover_href;   // para status bar
  bool hover_content_link = false;

  // rects de UI para hit-testing (en coords de pantalla)
  struct UIRect { int x,y,w,h; int id; };
  std::vector<UIRect> ui_rects;

  Tab* tab();
  const Tab* tab() const;
  // Igual que load(), pero asume que mu ya está tomado (apply_input).
  // Evita el deadlock de std::mutex cuando se navega desde un evento.
  void load_locked(const std::string& url);
  void draw_chrome_status();
  void draw_chrome();
  void draw_content();
  void layout_tab(Tab& t);
  void navigate(Tab& t, const std::string& url, bool push_history);
  void apply_page_meta(const std::string& url, const std::string& title);
  std::string settings_html() const;
  void apply_settings_params(const std::string& query);
  void apply_input(const InputEvent& ev);
  std::string current_omnibox_value() const;
  bool omnibox_hit(float x, float y) const;
  void update_cursor(float x, float y);
  void fetch_stylesheets(Tab& t);
  void fetch_images(Tab& t);
  std::string resolve(const std::string& base, const std::string& ref) const;
};

// utilidad compartida: convierte según charset a UTF-8
std::string to_utf8(const std::string& data, const std::string& charset);

} // namespace jp
