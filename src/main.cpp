// main.cpp — punto de entrada de JPBrowser
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "engine.hpp"
#include "server.hpp"
#include "util.hpp"
#include "window.hpp"

using namespace jp;

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
// El exe es subsystem WINDOWS (sin consola al doble clic, como una app real).
// Los modos CLI (--salud, --dump, --puerto...) necesitan consola: se adjunta
// a la de la terminal padre o se crea una.
static void ensure_console(){
  if(!AttachConsole(ATTACH_PARENT_PROCESS)) AllocConsole();
  FILE* f;
  f = freopen("CONOUT$", "w", stdout); (void)f;
  f = freopen("CONOUT$", "w", stderr); (void)f;
  f = freopen("CONIN$", "r", stdin);  (void)f;
}
#endif

static void usage(){
  printf(
    "JPBrowser — navegador escrito desde cero (sin Chromium)\n"
    "\n"
    "Uso:\n"
    "  jpbrowser [URL]                     (Windows) abre ventana nativa\n"
    "  jpbrowser [--puerto N] [URL]        arranca el navegador con servidor web\n"
    "  jpbrowser --dump archivo.png URL    renderiza una página a PNG (sin servidor)\n"
    "  jpbrowser --salud                   comprueba que el motor arranca\n"
    "\n"
    "Ejemplos:\n"
    "  jpbrowser --puerto 8080 https://github.com\n"
    "  jpbrowser --dump page.png about:test\n"
  );
}

int main(int argc, char** argv){
#ifdef _WIN32
  for(int i = 1; i < argc; i++){
    if(argv[i][0] == '-'){ ensure_console(); break; }  // flag CLI → consola
  }
#endif
  int port = 8080;
  bool port_given = false;
  std::string dump_path;
  std::string url;
  bool health = false;

  for(int i=1;i<argc;i++){
    std::string a = argv[i];
    if(a=="--help"||a=="-h"){ usage(); return 0; }
    if(a=="--puerto"||a=="--port"){
      if(i+1<argc) port = atoi(argv[++i]);
      port_given = true;
    } else if(a=="--dump"){
      if(i+1<argc) dump_path = argv[++i];
    } else if(a=="--salud"||a=="--health"){
      health = true;
    } else if(!a.empty() && a[0]=='-'){
      fprintf(stderr, "opción desconocida: %s\n", a.c_str());
      usage();
      return 1;
    } else {
      url = a;
    }
  }

#ifdef _WIN32
  // Heap intencional (sin free): al cerrar la ventana el worker puede estar
  // en mitad de un fetch; liberar aquí sería use-after-free. ExitProcess lo
  // reclama al terminar el proceso.
  BrowserEngine& engine = *new BrowserEngine();
#else
  BrowserEngine engine;
#endif

  if(health){
    engine.render_if_dirty();
    printf("OK  %s\n", engine.debug_info().c_str());
    return 0;
  }

  if(!dump_path.empty()){
    if(url.empty()) url = "about:test";
    engine.resize(1280, 900);
    engine.load(url);
    engine.render_if_dirty();
    auto png = engine.snapshot_png();
    FILE* f = fopen(dump_path.c_str(), "wb");
    if(!f){ fprintf(stderr, "no se pudo escribir %s\n", dump_path.c_str()); return 1; }
    fwrite(png.data(), 1, png.size(), f);
    fclose(f);
    printf("render OK → %s (%zu bytes)  %s\n", dump_path.c_str(), png.size(),
           engine.debug_info().c_str());
    return 0;
  }

#ifdef _WIN32
  // Windows sin --puerto: ventana nativa (no depende de ningún navegador)
  if(!port_given){
    return run_window(engine, url);
  }
#endif

  if(!url.empty()){
    // cargar antes de servir para que el primer frame ya tenga contenido
    engine.load(url);
  }

  run_server(engine, port);
  return 0;
}
