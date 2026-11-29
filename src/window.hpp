// window.hpp — shell nativo de ventana (Windows Win32/GDI). En otras
// plataformas no se usa: el modo servidor web hace de interfaz.
#pragma once
#include <string>

namespace jp {

class BrowserEngine;

// Abre una ventana con el navegador dibujado directamente en el framebuffer
// (sin depender de ningún navegador externo). Bloquea hasta cerrar la ventana.
// Devuelve 0 si todo fue bien.
int run_window(BrowserEngine& engine, const std::string& start_url);

} // namespace jp
