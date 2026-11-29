// server.hpp — servidor HTTP desde cero que sirve la UI del navegador (frames + input)
#pragma once
#include <string>
#include "engine.hpp"

namespace jp {

// arranca el servidor en 0.0.0.0:port (bloquea)
// sirve: GET / (shell HTML), GET /frame (PNG), POST /input (eventos), GET /health
void run_server(BrowserEngine& engine, int port);

} // namespace jp
