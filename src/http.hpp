// http.hpp — cliente HTTP/1.1 con TLS (bindings OpenSSL propios) desde cero
#pragma once
#include <string>
#include <string_view>
#include <vector>
#include <map>
#include <optional>
#include <cstdint>

namespace jp {

struct HttpHeader {
  std::string name;   // minúsculas
  std::string value;
};

struct HttpResponse {
  int status = 0;
  std::string reason;
  std::vector<HttpHeader> headers;
  std::vector<uint8_t> body;
  std::string final_url;    // URL después de redirecciones
  std::string content_type;
  std::string charset = "utf-8";
  bool from_cache = false;

  std::string header(std::string_view name) const;
  bool ok() const { return status >= 200 && status < 400; }
};

struct HttpRequestOptions {
  std::string method = "GET";
  std::string body;
  std::string content_type;
  int timeout_ms = 15000;
  int max_redirects = 20;
  std::string user_agent = "JPBrowser/0.1 (from-scratch engine; C++20)";
  std::string referer;
  std::map<std::string,std::string> cookies; // nombre → valor
  bool accept_gzip = true;
};

// Descarga una URL (http/https). Maneja chunked, gzip, redirects, cookies básicos.
// Lanza std::runtime_error en error de red/protocolo.
HttpResponse http_fetch(const std::string& url, const HttpRequestOptions& opts = {});

// Solo parsea el header Content-Type para extraer charset/content-type
void parse_content_type(const std::string& v, std::string& type, std::string& charset);

} // namespace jp
