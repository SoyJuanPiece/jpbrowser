// url.hpp — parser de URLs (RFC 3986) y resolución de referencias. Escrito a mano.
#pragma once
#include <string>
#include <string_view>
#include <optional>

namespace jp {

struct Url {
  std::string scheme;      // http, https, file, about, data...
  std::string userinfo;
  std::string host;        // hostname o IP
  std::string port;        // vacío = por defecto
  std::string path;        // siempre empieza con / (salvo schemes especiales)
  std::string query;       // sin '?'
  std::string fragment;    // sin '#'
  bool has_authority = false;

  bool valid = false;

  std::string str() const;                 // reconstruye la URL
  std::string origin() const;              // scheme://host:port
  std::string pretty() const;              // para mostrar en la barra (sin fragment, sin http:// redundante)
  int default_port() const;                // 80/443/0
  bool is_special() const { return scheme=="http"||scheme=="https"||scheme=="file"; }

  static std::optional<Url> parse(std::string_view raw, const Url* base = nullptr);
  static std::string resolve(const std::string& base, const std::string& ref);
};

} // namespace jp
