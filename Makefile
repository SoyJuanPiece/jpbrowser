# JPBrowser — motor de navegador desde cero (C++20, sin dependencias de otros navegadores)
CXX      ?= g++
CXXFLAGS ?= -std=c++20 -O2 -Wall -Wextra -Wno-unused-parameter -pthread -MMD -MP
LDFLAGS  ?= -pthread

# Encontrar libssl/libcrypto (con o sin -dev instalado)
SSL_LIBS := $(shell $(CXX) -x c++ - -o /dev/null -lssl -lcrypto </dev/null 2>/dev/null && echo "-lssl -lcrypto" || echo "/usr/lib/x86_64-linux-gnu/libssl.so.3 /usr/lib/x86_64-linux-gnu/libcrypto.so.3")

SRC := $(wildcard src/*.cpp)
OBJ := $(SRC:src/%.cpp=build/%.o)
DEP := $(OBJ:.o=.d)

BIN := jpbrowser

all: $(BIN)

$(BIN): $(OBJ)
	$(CXX) $(LDFLAGS) -o $@ $^ $(SSL_LIBS)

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
