# WebView2 (Microsoft Edge / Chromium)

- `include/WebView2.h`: cabecera oficial del SDK, del paquete NuGet
  `Microsoft.Web.WebView2` 1.0.2903.40 (licencia del SDK de WebView2).
- `include/EventToken.h`: shim de 1 línea porque MinGW-w64 no trae el del SDK.
- `x64/WebView2Loader.dll`: cargador oficial x64, se copia junto al .exe.
  Se carga con `LoadLibrary`, así no hace falta el `.lib` de MSVC.

El runtime de WebView2 ya viene con Windows 10/11 (es el motor de Edge).
