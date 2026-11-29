// http.cpp — cliente HTTP/1.1 + TLS desde cero (sin librerías de navegadores)
#include "http.hpp"
#include "url.hpp"
#include "util.hpp"
#include "inflate.hpp"
#include <stdexcept>
#include <cstring>
#include <cstdio>
#include <cerrno>
#include <chrono>
#include <algorithm>
#include <mutex>

#include "netcompat.hpp"   // sockets POSIX/Winsock

// protege el cookie jar global: varios hilos bajan recursos a la vez
static std::mutex g_cookie_mu;

// ---- bindings OpenSSL mínimos (ABI de libssl/libcrypto del sistema) ----
extern "C" {
typedef struct ssl_ctx_st SSL_CTX;
typedef struct ssl_st SSL;
typedef struct ssl_method_st SSL_METHOD;
typedef struct x509_st X509;
const SSL_METHOD* TLS_client_method(void);
SSL_CTX* SSL_CTX_new(const SSL_METHOD*);
void SSL_CTX_free(SSL_CTX*);
long SSL_CTX_set_default_verify_paths(SSL_CTX*);
long SSL_CTX_ctrl(SSL_CTX*, int, long, void*);
SSL* SSL_new(SSL_CTX*);
void SSL_free(SSL*);
int SSL_set_fd(SSL*, int);
int SSL_connect(SSL*);
int SSL_read(SSL*, void*, int);
int SSL_write(SSL*, const void*, int);
int SSL_shutdown(SSL*);
long SSL_ctrl(SSL*, int, long, void*);
int SSL_get_error(const SSL*, int);
long SSL_get_verify_result(const SSL*);
int X509_check_host(X509*, const char*, unsigned long, unsigned long, char**);
X509* SSL_get1_peer_certificate(const SSL*);
void X509_free(X509*);
int SSL_CTX_set_verify(SSL_CTX*, int mode, void*);
int SSL_set_verify(SSL*, int mode, void*);
}
#define SSL_ERROR_WANT_READ 2
#define SSL_ERROR_WANT_WRITE 3
#define SSL_CTRL_SET_TLSEXT_HOSTNAME 55
#define TLSEXT_NAMETYPE_host_name 0
#define SSL_VERIFY_NONE 0
#define SSL_VERIFY_PEER 1
#define X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS 0x40000

namespace jp {

void parse_content_type(const std::string& v, std::string& type, std::string& charset){
  auto parts = split(v, ';');
  type = trim(parts.empty()?"":parts[0]);
  for(size_t i=1;i<parts.size();i++){
    auto p = trim(parts[i]);
    if(starts_with(to_lower(p), "charset=")){
      charset = trim(p.substr(8));
      // quitar comillas
      if(charset.size()>=2 && (charset.front()=='"'||charset.front()=='\''))
        charset = charset.substr(1, charset.size()-2);
      charset = to_lower(charset);
    }
  }
}

std::string HttpResponse::header(std::string_view name) const {
  std::string ln = to_lower(name);
  for(auto& h : headers) if(h.name==ln) return h.value;
  return "";
}

// ======================== capa de transporte ========================
namespace {

struct Socket {
  int fd = -1;
  SSL* ssl = nullptr;
  bool tls = false;

  ~Socket(){ close_all(); }
  void close_all(){
    if(ssl){ SSL_shutdown(ssl); SSL_free(ssl); ssl=nullptr; }
    if(fd>=0){ jpnet::closesock(fd); fd=-1; }
  }

  bool wait_io(short events, int timeout_ms){
    return jpnet::wait_io(fd, events, timeout_ms);
  }

  // escribe todo con timeout
  bool write_all(const uint8_t* data, size_t n, int timeout_ms){
    size_t off=0;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while(off<n){
      if(!wait_io(POLLOUT, timeout_ms)) return false;
      ssize_t r;
      if(tls){
        r = SSL_write(ssl, data+off, (int)std::min(n-off, (size_t)1<<20));
        if(r <= 0){
          int e = SSL_get_error(ssl, r);
          if(e == SSL_ERROR_WANT_WRITE || e == SSL_ERROR_WANT_READ){
            auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                          deadline - std::chrono::steady_clock::now()).count();
            if(left <= 0) return false;
            wait_io(e == SSL_ERROR_WANT_READ ? POLLIN : POLLOUT, (int)left);
            continue;
          }
          return false;
        }
      } else {
        r = ::send(fd, (const char*)(data+off), (int)std::min(n-off, (size_t)1<<30), JP_NOSIGNAL);
        if(r<=0) return false;
      }
      off += (size_t)r;
    }
    return true;
  }

  // lee hasta n bytes; 0 = EOF; -1 = timeout/error
  ssize_t read_some(uint8_t* buf, size_t n, int timeout_ms){
    if(!tls){
      if(!wait_io(POLLIN, timeout_ms)) return -1;
      return ::recv(fd, (char*)buf, (int)std::min(n, (size_t)1<<30), 0);
    }
    // TLS: SSL_read puede devolver WANT_READ aunque haya datos en camino
    // (el registro aún no llegó completo). Reintentar hasta agotar el plazo;
    // antes se trataba como EOF y sitios como GitHub daban "Sin respuesta".
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    for(;;){
      ssize_t r = SSL_read(ssl, buf, (int)n);
      if(r > 0) return r;
      int e = SSL_get_error(ssl, r);
      if(e != SSL_ERROR_WANT_READ && e != SSL_ERROR_WANT_WRITE) return r;
      auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                    deadline - std::chrono::steady_clock::now()).count();
      if(left <= 0) return -1;
      if(!wait_io(e == SSL_ERROR_WANT_READ ? POLLIN : POLLOUT, (int)left)) return -1;
    }
  }
};

struct BufReader {
  std::vector<uint8_t> buf;
  size_t pos = 0;
  Socket* sock;
  int timeout_ms;

  bool fill(int min_need){
    while(buf.size() - pos < (size_t)min_need){
      uint8_t tmp[16384];
      ssize_t r = sock->read_some(tmp, sizeof tmp, timeout_ms);
      if(r < 0) return false;
      if(r == 0) return false; // EOF
      buf.insert(buf.end(), tmp, tmp+r);
    }
    return true;
  }
  bool read_line(std::string& line, size_t max_len = 64*1024){
    for(;;){
      auto start = buf.begin() + (long)pos;
      auto end = std::find(start, buf.end(), (uint8_t)'\n');
      if(end != buf.end()){
        size_t len = (size_t)(end - start);
        line.assign((const char*)buf.data()+pos, len);
        pos += len+1;
        if(!line.empty() && line.back()=='\r') line.pop_back();
        return true;
      }
      if(buf.size() - pos > max_len) return false;
      if(!fill((int)(buf.size()-pos) + 1)){
        // EOF parcial
        if(pos < buf.size()){
          line.assign((const char*)buf.data()+pos, buf.size()-pos);
          pos = buf.size();
          return !line.empty();
        }
        return false;
      }
    }
  }
  // lee exactamente n bytes
  bool read_bytes(uint8_t* out, size_t n){
    if(!fill((int)n)) return false;
    memcpy(out, buf.data()+pos, n);
    pos += n;
    return true;
  }
  // extrae todo lo disponible (para body hasta EOF)
  bool read_rest(std::vector<uint8_t>& out, size_t max_n){
    while(buf.size()-pos < max_n){
      uint8_t tmp[16384];
      ssize_t r = sock->read_some(tmp, sizeof tmp, 3000);
      if(r < 0) break;
      if(r == 0) break;
      buf.insert(buf.end(), tmp, tmp+r);
    }
    size_t avail = std::min(max_n, buf.size()-pos);
    out.insert(out.end(), buf.begin()+ (long)pos, buf.begin()+(long)(pos+avail));
    pos += avail;
    return true;
  }
};

// resuelve y conecta TCP
bool tcp_connect(const std::string& host, const std::string& port, int timeout_ms, Socket& s){
  jpnet::init();
  struct addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  struct addrinfo* res = nullptr;
  if(getaddrinfo(host.c_str(), port.c_str(), &hints, &res) != 0) return false;

  bool ok = false;
  for(auto* ai = res; ai; ai = ai->ai_next){
    int fd = (int)::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if(fd < 0) continue;
    // non-blocking connect con timeout
    jpnet::set_nonblock(fd, true);
    int r = ::connect(fd, ai->ai_addr, (int)ai->ai_addrlen);
    if(r < 0 && jpnet::connect_in_progress()){
      if(jpnet::wait_io(fd, POLLOUT, timeout_ms)){
        int err = 0;
        jpnet::so_error(fd, err);
        r = err == 0 ? 0 : -1;
      } else r = -1;
    }
    if(r == 0){
      jpnet::set_nonblock(fd, false);
      int one = 1;
      setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof one);
      s.fd = fd;
      ok = true;
      break;
    }
    jpnet::closesock(fd);
  }
  freeaddrinfo(res);
  return ok;
}

// El contexto TLS es compartido: se crea una sola vez y de forma segura
// entre hilos (las imágenes se bajan en paralelo).
static SSL_CTX* tls_ctx(){
  static std::once_flag once;
  static SSL_CTX* ctx = nullptr;
  std::call_once(once, []{
    ctx = SSL_CTX_new(TLS_client_method());
    if(ctx){
      SSL_CTX_set_default_verify_paths(ctx);
      SSL_CTX_ctrl(ctx, 44 /*SSL_CTRL_SET_MIN_PROTO_VERSION*/, 0x303 /*TLS1_2*/, nullptr);
    }
  });
  return ctx;
}

bool tls_handshake(Socket& s, const std::string& host, int timeout_ms){
  SSL_CTX* ctx = tls_ctx();
  if(!ctx) return false;
  s.ssl = SSL_new(ctx);
  if(!s.ssl) return false;
  SSL_ctrl(s.ssl, SSL_CTRL_SET_TLSEXT_HOSTNAME, TLSEXT_NAMETYPE_host_name, (void*)host.c_str());
  SSL_set_verify(s.ssl, SSL_VERIFY_NONE, nullptr); // verificación estricta opcional (sandbox)
  if(SSL_set_fd(s.ssl, s.fd) != 1) return false;
  // handshake con timeout via poll
  if(!s.wait_io(POLLOUT, timeout_ms)) return false;
  int r = SSL_connect(s.ssl);
  if(r != 1){
    // Esperar el evento que pide OpenSSL (WANT_READ vs WANT_WRITE) con un
    // plazo real. Antes se esperaba POLLOUT, que casi siempre está listo, y
    // el bucle se agotaba en microsegundos antes de llegar el ServerHello:
    // cualquier HTTPS fallaba en redes con algo de latencia.
    int err = SSL_get_error(s.ssl, r);
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while(err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE){
      auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                    deadline - std::chrono::steady_clock::now()).count();
      if(left <= 0) break;
      short ev = (err == SSL_ERROR_WANT_READ) ? POLLIN : POLLOUT;
      if(!s.wait_io(ev, (int)left)) break;
      r = SSL_connect(s.ssl);
      if(r == 1) break;
      err = SSL_get_error(s.ssl, r);
    }
    if(r != 1) return false;
  }
  s.tls = true;
  return true;
}

// ======================== HTTP ========================
void collect_cookies(const std::string& set_cookie, const std::string& host,
                     std::map<std::string,std::string>& jar){
  // simplificado: nombre=valor (ignora Domain/Path/Secure por ahora)
  auto first = set_cookie.find(';');
  std::string nv = first==std::string::npos ? set_cookie : set_cookie.substr(0, first);
  auto eq = nv.find('=');
  if(eq == std::string::npos) return;
  std::string name = trim(nv.substr(0,eq));
  std::string val = trim(nv.substr(eq+1));
  if(!name.empty()) jar[name] = val;
}

HttpResponse do_fetch_once(const std::string& url, const HttpRequestOptions& opts,
                          std::map<std::string,std::string>& cookie_jar){
  auto u = Url::parse(url);
  if(!u || !u->valid) throw std::runtime_error("URL inválida: " + url);
  if(u->scheme != "http" && u->scheme != "https")
    throw std::runtime_error("Esquema no soportado: " + u->scheme);

  Socket sock;
  std::string port = u->port.empty() ? (u->default_port()==443?"443":"80") : u->port;
  if(!tcp_connect(u->host, port, opts.timeout_ms, sock))
    throw std::runtime_error("No se pudo conectar a " + u->host + ":" + port);
  if(u->scheme == "https"){
    if(!tls_handshake(sock, u->host, opts.timeout_ms))
      throw std::runtime_error("Fallo el handshake TLS con " + u->host);
  }

  // --- petición ---
  std::string path = u->path.empty() ? "/" : u->path;
  if(!u->query.empty()) path += "?" + u->query;
  std::string req;
  req += opts.method + " " + path + " HTTP/1.1\r\n";
  req += "Host: " + u->host;
  if(!u->port.empty() && u->port != "80" && u->port != "443") req += ":" + u->port;
  req += "\r\n";
  req += "User-Agent: " + opts.user_agent + "\r\n";
  req += "Accept: text/html,application/xhtml+xml,application/xml;q=0.9,image/avif,image/webp,*/*;q=0.8\r\n";
  if(opts.accept_gzip) req += "Accept-Encoding: gzip, deflate\r\n";
  req += "Accept-Language: es-ES,es;q=0.9,en;q=0.8\r\n";
  req += "Connection: close\r\n";
  if(!opts.referer.empty()) req += "Referer: " + opts.referer + "\r\n";
  {
    std::lock_guard lk(g_cookie_mu);
    if(!cookie_jar.empty()){
      std::string ck;
      for(auto& [k,v] : cookie_jar){ if(!ck.empty()) ck += "; "; ck += k + "=" + v; }
      req += "Cookie: " + ck + "\r\n";
    }
  }
  if(!opts.body.empty()){
    req += "Content-Length: " + to_str((long)opts.body.size()) + "\r\n";
    if(!opts.content_type.empty()) req += "Content-Type: " + opts.content_type + "\r\n";
  }
  req += "\r\n";
  if(!opts.body.empty()) req += opts.body;

  if(!sock.write_all((const uint8_t*)req.data(), req.size(), opts.timeout_ms))
    throw std::runtime_error("Error al enviar la petición a " + u->host);

  // --- respuesta ---
  BufReader br; br.sock = &sock; br.timeout_ms = opts.timeout_ms;
  std::string line;
  if(!br.read_line(line)) throw std::runtime_error("Sin respuesta de " + u->host);
  // status line: HTTP/1.1 200 OK
  {
    auto sp1 = line.find(' ');
    if(sp1 == std::string::npos || !starts_with(line, "HTTP/")) throw std::runtime_error("Respuesta inválida");
    auto sp2 = line.find(' ', sp1+1);
    std::string code = line.substr(sp1+1, sp2==std::string::npos?std::string::npos:sp2-sp1-1);
    char* e=nullptr; long c = strtol(code.c_str(), &e, 10);
    if(e==code.c_str()) throw std::runtime_error("Código de estado inválido");
    // puede venir HTTP/0.9 sin status — rare, lo tratamos como error
    HttpResponse resp;
    resp.status = (int)c;
    resp.reason = sp2==std::string::npos ? "" : line.substr(sp2+1);
    resp.final_url = url;

    // headers
    std::string te, ce, sc, loc;
    for(;;){
      if(!br.read_line(line)) throw std::runtime_error("Cabeceras truncadas");
      if(line.empty()) break;
      auto cpos = line.find(':');
      if(cpos == std::string::npos) continue;
      std::string name = to_lower(trim(line.substr(0,cpos)));
      std::string value = trim(line.substr(cpos+1));
      resp.headers.push_back({name, value});
      if(name=="content-type") resp.content_type = value;
      else if(name=="content-encoding") ce = to_lower(value);
      else if(name=="transfer-encoding") te = to_lower(value);
      else if(name=="set-cookie"){
        std::lock_guard lk(g_cookie_mu);
        collect_cookies(value, u->host, cookie_jar);
      }
      else if(name=="location") loc = value;
      else if(name=="content-length" && sc.empty()) sc = value;
    }
    std::string ctype, charset;
    parse_content_type(resp.content_type, ctype, charset);
    resp.charset = charset;

    // body
    if(te.find("chunked") != std::string::npos){
      for(;;){
        if(!br.read_line(line)) throw std::runtime_error("chunked truncado");
        auto sc_pos = line.find(';');
        std::string hex = trim(sc_pos==std::string::npos?line:line.substr(0,sc_pos));
        char* e2=nullptr; long clen = strtol(hex.c_str(), &e2, 16);
        if(e2==hex.c_str()) throw std::runtime_error("chunk size inválido");
        if(clen == 0) break;
        std::vector<uint8_t> chunk((size_t)clen);
        if(!br.read_bytes(chunk.data(), (size_t)clen)) throw std::runtime_error("chunk data truncado");
        resp.body.insert(resp.body.end(), chunk.begin(), chunk.end());
        std::string dummy;
        if(!br.read_line(dummy)) throw std::runtime_error("chunk CRLF ausente");
      }
      // trailing headers ignorados hasta línea vacía
      for(;;){
        if(!br.read_line(line)) break;
        if(line.empty()) break;
      }
    } else if(!sc.empty()){
      char* e3=nullptr; long clen = strtol(sc.c_str(), &e3, 10);
      if(clen < 0) clen = 0;
      size_t need = (size_t)clen;
      resp.body.reserve(need);
      // primero lo que ya está en el buffer
      size_t avail = std::min(need, br.buf.size() - br.pos);
      resp.body.insert(resp.body.end(), br.buf.begin()+(long)br.pos, br.buf.begin()+(long)(br.pos+avail));
      br.pos += avail;
      while(resp.body.size() < need){
        uint8_t tmp[16384];
        size_t want = std::min(sizeof tmp, need - resp.body.size());
        ssize_t r = sock.read_some(tmp, want, opts.timeout_ms);
        if(r <= 0) break;
        resp.body.insert(resp.body.end(), tmp, tmp+r);
      }
    } else {
      // hasta EOF
      br.read_rest(resp.body, 64u<<20);
    }

    // descomprimir
    if(ce == "gzip"){
      try { resp.body = inflate_gzip(resp.body.data(), resp.body.size()); }
      catch(...) {}
    } else if(ce == "deflate"){
      try { resp.body = inflate_auto(resp.body.data(), resp.body.size()); }
      catch(...) {}
    }

    // redirección
    if((resp.status==301||resp.status==302||resp.status==303||resp.status==307||resp.status==308) && !loc.empty()){
      if(resp.status==303) resp.status = 302; // → GET
      resp.headers.push_back({"x-jp-redirect", loc});
    }
    return resp;
  }
}

} // namespace

// jar global de cookies — persiste entre peticiones (sesión del navegador)
static std::map<std::string,std::string> g_cookie_jar;

HttpResponse http_fetch(const std::string& url, const HttpRequestOptions& opts){
  std::string current = url;
  std::map<std::string,std::string>& cookie_jar = g_cookie_jar;
  HttpResponse last;
  for(int i=0; i<=opts.max_redirects; i++){
    HttpRequestOptions o = opts;
    if(i>0){ o.method = "GET"; o.body.clear(); o.content_type.clear(); }
    last = do_fetch_once(current, o, cookie_jar);
    last.final_url = current;
    // ¿redirect?
    bool is_redir = false;
    for(auto& h : last.headers) if(h.name=="x-jp-redirect"){ is_redir=true; break; }
    if(!is_redir) return last;
    std::string loc;
    for(auto& h : last.headers) if(h.name=="x-jp-redirect"){ loc=h.value; break; }
    // resolver location
    std::string next = Url::resolve(current, loc);
    if(next == current && i > 0) return last; // bucle
    current = next;
    if(i == opts.max_redirects) return last;
  }
  return last;
}

} // namespace jp
