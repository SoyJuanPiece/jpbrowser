// chromium_view.hpp — vista Chromium (WebView2) embebida en el shell propio.
//
// Modelo Opera/Brave: el motor que pinta la web es Blink (el que trae Windows
// con Edge), y lo nuestro es el shell: pestañas, barra de direcciones, historial.
// El motor propio sigue existiendo para about:, file:// y para --dump.
#pragma once

#ifdef _WIN32

#include <windows.h>
#include <string>

namespace jp {

// Carga WebView2Loader.dll (junto al .exe) y crea la vista hija.
// false = runtime/SDK no disponible → el llamador usa el motor propio.
bool chromium_attach(HWND parent, int x, int y, int w, int h);
void chromium_resize(int x, int y, int w, int h);
void chromium_navigate(const std::string& url);
void chromium_show(bool on);
void chromium_find(const std::string& query);
bool chromium_is_fullscreen();
void chromium_focus();

// La vista reporta cambios reales (redirecciones, títulos generados por JS).
bool chromium_take_title(std::string& out);
bool chromium_take_url(std::string& out);
bool chromium_take_nav_done();
bool chromium_take_hover(std::string& out);

} // namespace jp

#endif
