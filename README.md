# JPBrowser

Navegador web escrito desde cero en C++20: parser HTML, motor CSS, layout, rasterizado de fuentes, red y una ventana nativa Win32. **No usa Chromium, WebKit, Gecko ni ninguna librería de navegador.**

```
~10 000 líneas de C++ · sin dependencias de navegador · OpenSSL solo para TLS
```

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
| Extras | modo servidor web, render a PNG por CLI, instalador para Windows |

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
| `Ctrl+L` | enfocar la barra de direcciones |
| `Ctrl+T` / `Ctrl+W` | nueva pestaña / cerrar pestaña |
| `Ctrl+R`, `F5` | recargar |
| `Alt+←` / `Alt+→` | atrás / adelante |
| `Ctrl+Tab` | siguiente pestaña |
| `Esc` | salir del omnibox |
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

- No hay JavaScript.
- Fuentes: TTFs con tablas `glyf`; las CFF/OTF se omiten.
- CSS parcial: sin grid, sin `position: sticky`, sin transformaciones ni gradientes (se usa el color de fondo).
- Solo hay shell nativo en Windows; en Linux/macOS se usa el modo servidor (`--puerto`).
- Sin licencia definida (todavía).
