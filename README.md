# JPBrowser

Navegador con shell propio en C++20 y ventana nativa Win32. Para `about:`, `file:` y `--dump` usa un **motor propio** (parser HTML, CSS, layout, fuentes, red). Para webs `http(s)` reales embebe **WebView2** (el motor Blink/Chromium de Edge) bajo el mismo shell: pestañas, barra, marcadores y atajos siguen siendo nuestros.

```
~11 000 líneas de C++ · shell propio · WebView2 solo para http(s) · OpenSSL para TLS del motor propio
```

**Propuesta:** compatibilidad de Chromium (YouTube, GitHub… cargan como en Chrome) con menos ruido: **bloqueador de anuncios/trackers activado por defecto** y una UI propia ligera.

## Qué incluye

| Área | Estado |
|---|---|
| HTML | tokenizer + parser de árbol, atributos, entidades comunes, `<style>` inline |
| CSS | selectores simples, **descendiente/hijo/hermanos**, clases, IDs, atributos, pseudo-clases (`:hover`, `:link`, `:first-child`, `:nth-child`…), cascada por especificidad, `!important`, `@media` básico |
| Layout | bloques, inline con word-wrap, `margin: auto`, flexbox (row/column, `gap`, `flex`, `justify-content`, `align-items`), listas, `overflow` |
| Pintado | fondos, bordes, `border-radius` (px y %), texto con antialiasing, imágenes PNG/JPEG/GIF, scroll |
| Fuentes | lector TTF desde cero (sin FreeType), búsqueda de familias del sistema |
| Red | HTTP/1.1 y HTTPS (OpenSSL), redirects, gzip/deflate, detección de charset |
| Navegador | pestañas, historial atrás/adelante, omnibox (URL o búsqueda), recarga, barra de estado, enlaces clicables |
| Shell | ventana Win32 nativa (DPI-aware, sin consola), icono propio, título de página |
| Chromium | vista WebView2 embebida para `http(s)`: YouTube/GitHub como Chrome, menú contextual, pantalla completa, zoom e imprimir |
| Marcadores | barra persistente (`%APPDATA%\JPBrowser\bookmarks.txt`), `Ctrl+D`, clic para navegar |
| Buscar | `Ctrl+F` con barra de búsqueda en la página (`window.find`), `Enter`/`Shift+Enter` para siguiente/anterior |
| Privacidad | bloqueador de anuncios/trackers de terceros por defecto (red), `DNT` + `Sec-GPC`, borrado de datos |
| Ajustes | página interna `about:settings` (engranaje de la barra), persistida en `settings.txt` |
| Extensiones | extensiones desempaquetadas de Chrome/Edge desde `%APPDATA%\JPBrowser\extensions` |
| Extras | modo servidor web, render a PNG por CLI, instalador para Windows |

## Eficiencia

Con el bloqueador activo se recortan peticiones de terceros (publicidad y
seguimiento), lo que reduce CPU y tiempo de carga además de la privacidad.
Medición real en CI (Windows, YouTube en 1 pestaña):

```
~545 MB  ·  shell + 7 procesos WebView2
```

Es comparable a cualquier navegador basado en Chromium: el coste lo pone el
motor Blink, no el shell. La ventaja no es consumir poco, sino **consumir lo
mismo que Chrome cargando lo mismo, pero sin trackers y con nuestra UI**.

Para bajar ese piso, JPBrowser **suspende la vista Chromium** cuando la ventana
lleva un rato minimizada: la página se sustituye por `about:blank`, se oculta
la vista y se pide a WebView2 que suspenda su proceso; al restaurar se
recarga la misma URL. El tiempo se elige en Ajustes (1/5/10 minutos o nunca,
5 por defecto).

El bloqueador se activa y desactiva en `about:settings` (antes, `set
JPBROWSER_ADBLOCK=0`).

## Ajustes

`about:settings` (o el engranaje a la derecha de la barra) es una página del
motor propio: sin formularios, cada opción es un enlace `about:settings?...`
que aplica el cambio al instante y lo guarda en `settings.txt`
(`%APPDATA%\JPBrowser` o `~/.config/jpbrowser`).

| Sección | Opciones |
|---|---|
| Privacidad | bloqueador de anuncios on/off, `DNT`+`Sec-GPC` on/off, borrar caché/cookies/historial |
| Rendimiento | suspender páginas inactivas: 1 min, 5 min, 10 min o nunca |
| Extensiones | ruta de la carpeta y cómo cargar una extensión desempaquetada |

Los cambios de privacidad se aplican en caliente (sin reiniciar): el hilo de
UI compara los ajustes y actualiza los handlers de WebView2.

### Extensiones

Copiá la carpeta de la extensión (la que contiene `manifest.json`) dentro de
`%APPDATA%\JPBrowser\extensions` y reiniciá. Se cargan todas las que haya. Si
el runtime de WebView2 instalado es antiguo y no soporta extensiones, JPBrowser
arranca igual sin ellas (lo avisa en el log de depuración).

## Compilar

### Linux

```bash
sudo apt install build-essential libssl-dev   # o el equivalente de tu distro
make -j4
./jpbrowser --salud
```

### Windows (MSYS2 / MinGW-w64)

```bash
pacman -S --needed base-devel mingw-w64-ucrt-x86_64-toolchain \
  mingw-w64-ucrt-x86_64-openssl
make -j4
```

El binario sale estático (`-static`): un único `.exe` portable, sin runtime que instalar. El CI compila además el instalador con Inno Setup.

## Uso

```bash
jpbrowser [URL]                    # Linux: servidor web; Windows: ventana nativa
jpbrowser --puerto 8080 [URL]      # servidor web (la UI se abre en el navegador)
jpbrowser --dump page.png <URL>    # renderiza la página a PNG (sin ventana)
jpbrowser --salud                  # comprueba que el motor arranca
```

En Windows, sin argumentos abre directamente la ventana nativa; con `--puerto` arranca el servidor.

### Atajos

| Tecla | Acción |
|---|---|
| `Ctrl+L` | enfocar la barra de direcciones (selecciona todo) |
| `Ctrl+T` / `Ctrl+W` | nueva pestaña / cerrar pestaña |
| `Ctrl+R`, `F5` | recargar |
| `Alt+←` / `Alt+→` | atrás / adelante |
| `Ctrl+Tab` / `Ctrl+Shift+Tab` | siguiente / anterior pestaña |
| `Ctrl+A` | seleccionar toda la barra |
| `Ctrl+F` | buscar en la página |
| `Ctrl+D` | añadir marcador |
| `Esc` | salir del omnibox o cerrar la búsqueda |
| `↑` `↓` `PgUp` `PgDn` `Home` `End` | scroll |

En el omnibox: `github.com` navega, `github` va a `github.com` y una frase busca en DuckDuckGo.

## Pruebas

```bash
make test     # render de about:start y de github.com a build/*.png
```

El CI (`.github/workflows/build.yml`) compila en Linux y Windows y ejecuta, en Windows, un smoke test que abre la ventana nativa, escribe una URL con `PostMessage`, pulsa Enter y verifica que la página cambia (título + píxel). En los tags `v*` publica el `.exe` portable y el instalador como release.

## Estructura

```
src/
  main.cpp         entrada, flags CLI
  engine.cpp/hpp   pestañas, historial, navegación, chrome dibujado a mano, input
  window_win32.cpp ventana nativa (hilo de UI + worker de render)
  server.cpp       modo servidor (frame PNG + long-poll)
  html.cpp         tokenizer/parser HTML
  css.cpp          parser CSS, matching de selectores, cascada
  layout.cpp       árbol de cajas y layout block/inline/flex
  paint.cpp        pintado de cajas, texto, imágenes y scroll
  font.cpp         lector/rasterizador TTF
  http.cpp         HTTP/HTTPS, redirects, compresión, charset
  url.cpp          parseo y resolución de URLs
  image.cpp        PNG (con inflate propio), JPEG, GIF
installer/         Inno Setup + helpers del smoke test
```

## Límites conocidos

- El motor propio no ejecuta JavaScript; por eso `http(s)` va por WebView2.
- WebView2 solo existe en Windows (requiere el runtime de Edge; el instalador lo instala si falta).
- Fuentes del motor propio: TTFs con tablas `glyf`; las CFF/OTF se omiten.
- CSS del motor propio parcial: sin grid, sin `position: sticky`, sin transformaciones ni gradientes.
- El bloqueador usa una lista de dominios conocida, no listas tipo EasyList.
- Sin licencia definida (todavía).
