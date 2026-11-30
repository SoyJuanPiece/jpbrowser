# JPBrowser — motor de navegador desde cero (C++20, sin dependencias de otros navegadores)
CXX      ?= g++
CXXFLAGS ?= -std=c++20 -O2 -Wall -Wextra -Wno-unused-parameter -pthread -MMD -MP
LDFLAGS  ?= -pthread

ifeq ($(OS),Windows_NT)
  # ---- Windows (MinGW-w64 en MSYS2): exe portátil autocontenido ----
  # -static liga libstdc++/winpthreads/openssl estáticos → un solo .exe
  BIN      := jpbrowser.exe
  SSL_LIBS := -lssl -lcrypto
  # -mwindows: subsystem WINDOWS (sin consola al doble clic; los modos CLI
  # usan AttachConsole/AllocConsole). windres embebe icono + manifest DPI.
  # -luuid define IID_IUnknown, que usa el QueryInterface de las opciones de
  # WebView2 (extensiones). Sin ella el link falla con MinGW.
  EXTRA_LIBS := -mwindows -lws2_32 -lcrypt32 -lbcrypt -luser32 -lgdi32 -lole32 -luuid -static -static-libgcc -static-libstdc++
  WIN_RES := build/icon_res.o
  # SDK de WebView2 (motor Chromium del sistema) + cargador junto al .exe
  EXTRA_INC := -Ithird_party/webview2/include
  COPY_DLL  := cp third_party/webview2/x64/WebView2Loader.dll .
else
  # ---- POSIX: encontrar libssl/libcrypto (con o sin -dev instalado) ----
  BIN      := jpbrowser
  SSL_LIBS := $(shell $(CXX) -x c++ - -o /dev/null -lssl -lcrypto </dev/null 2>/dev/null && echo "-lssl -lcrypto" || echo "/usr/lib/x86_64-linux-gnu/libssl.so.3 /usr/lib/x86_64-linux-gnu/libcrypto.so.3")
  EXTRA_LIBS :=
  WIN_RES :=
  EXTRA_INC :=
  COPY_DLL  :=
endif

SRC := $(wildcard src/*.cpp)
OBJ := $(SRC:src/%.cpp=build/%.o)
DEP := $(OBJ:.o=.d)

all: $(BIN)

$(BIN): $(OBJ) $(WIN_RES)
	$(CXX) $(LDFLAGS) -o $@ $(OBJ) $(WIN_RES) $(SSL_LIBS) $(EXTRA_LIBS)
	$(COPY_DLL)

# recursos de Windows (icono + manifest DPI) — solo existe en rama Windows_NT
build/icon_res.o: src/icon.rc src/icon.ico src/app.manifest | build
	windres src/icon.rc -O coff -o $@

build/%.o: src/%.cpp | build
	$(CXX) $(CXXFLAGS) $(EXTRA_INC) -c -o $@ $<

build:
	mkdir -p build

# Render de prueba a PNG sin servidor: ./jpbrowser --dump out.png <url>
test: $(BIN)
	./$(BIN) --dump build/test-start.png about:start
	./$(BIN) --dump build/test-github.png https://github.com || true

clean:
	rm -rf build $(BIN) WebView2Loader.dll

-include $(DEP)
.PHONY: all clean test
