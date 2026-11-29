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
  EXTRA_LIBS := -mwindows -lws2_32 -lcrypt32 -lbcrypt -luser32 -lgdi32 -static -static-libgcc -static-libstdc++
  WIN_RES := build/icon_res.o
else
  # ---- POSIX: encontrar libssl/libcrypto (con o sin -dev instalado) ----
  BIN      := jpbrowser
  SSL_LIBS := $(shell $(CXX) -x c++ - -o /dev/null -lssl -lcrypto </dev/null 2>/dev/null && echo "-lssl -lcrypto" || echo "/usr/lib/x86_64-linux-gnu/libssl.so.3 /usr/lib/x86_64-linux-gnu/libcrypto.so.3")
  EXTRA_LIBS :=
  WIN_RES :=
endif

SRC := $(wildcard src/*.cpp)
OBJ := $(SRC:src/%.cpp=build/%.o)
DEP := $(OBJ:.o=.d)

all: $(BIN)

$(BIN): $(OBJ) $(WIN_RES)
	$(CXX) $(LDFLAGS) -o $@ $(OBJ) $(WIN_RES) $(SSL_LIBS) $(EXTRA_LIBS)

# recursos de Windows (icono + manifest DPI) — solo existe en rama Windows_NT
build/icon_res.o: src/icon.rc src/icon.ico src/app.manifest | build
	windres src/icon.rc -O coff -o $@

build/%.o: src/%.cpp | build
	$(CXX) $(CXXFLAGS) -c -o $@ $<

build:
	mkdir -p build

# Render de prueba a PNG sin servidor: ./jpbrowser --dump out.png <url>
test: $(BIN)
	./$(BIN) --dump build/test-start.png about:start
	./jpbrowser --dump build/test-github.png https://github.com || true

clean:
	rm -rf build $(BIN)

-include $(DEP)
.PHONY: all clean test
