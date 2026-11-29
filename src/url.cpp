// url.cpp — implementación del parser de URLs
#include "url.hpp"
#include "util.hpp"
#include <algorithm>

namespace jp {

static bool is_scheme_char(char c, bool first){
  if(first) return (c>='a'&&c<='z')||(c>='A'&&c<='Z');
  return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='+'||c=='-'||c=='.';
}
static bool is_reg_name(char c){
  return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='.'||c=='_'||c=='~'||
         (unsigned char)c>=0x80; // permitimos unicode en host (IDN simple)
}
static bool is_path_char(char c){
  return is_reg_name(c)||c=='/'||c=='%'||c==':'||c=='@'||c=='!'||c=='$'||c=='&'||c=='\''||
         c=='('||c==')'||c=='*'||c=='+'||c==','||c==';'||c=='='||c=='['||c==']';
}
static bool is_query_char(char c){
  return is_path_char(c)||c=='?'||c=='#';
}

static std::string normalize_path(const std::string& p){
  // colapsa . y .. (RFC 3986 §5.2.4)
  if(p.empty()) return "/";
  std::vector<std::string_view> segs;
  bool abs = p[0]=='/';
  for(auto seg : split(p, '/')){
    if(seg==".") continue;
    if(seg==".."){ if(!segs.empty()) segs.pop_back(); continue; }
    segs.push_back(seg);
  }
  std::string out = abs ? "/" : "";
  for(size_t i=0;i<segs.size();i++){
    if(i) out+='/';
    out+=segs[i];
  }
  if(abs && out.empty()) out="/";
  if(!abs && out.empty()) out=".";
  if(!segs.empty() && !abs) {} // relativo se queda como está
  // barra final preservada si existía y no es solo "/"
  if(p.size()>1 && p.back()=='/' && out.back()!='/') out+='/';
  return out;
}

std::optional<Url> Url::parse(std::string_view raw, const Url* base){
  Url u;
  std::string_view s = raw;

  // scheme?
  size_t colon = s.find(':');
  bool has_scheme = false;
  if(colon!=std::string_view::npos && colon>0){
    bool ok=true;
    for(size_t i=0;i<colon;i++){
      if(!is_scheme_char(s[i], i==0)){ ok=false; break; }
    }
    if(ok){ has_scheme=true; }
  }

  if(!has_scheme){
    if(!base) return std::nullopt;
    // URL relativa: resolver contra base
    std::string_view ref = s;
    // quitar fragment del ref para decidir
    if(ref.empty()){
      u = *base;
      // solo cambia fragment
      size_t h = raw.find('#');
      u.fragment = h==std::string::npos ? "" : std::string(raw.substr(h+1));
      u.valid = true;
      return u;
    }
    if(ref[0]=='#'){
      u = *base;
      u.fragment = std::string(ref.substr(1));
      u.valid = true;
      return u;
    }
    if(ref[0]=='/'){
      // absolute-path reference
      if(ref.size()>1 && ref[1]=='/'){
        // protocol-relative: scheme heredado
        return Url::parse(std::string(base->scheme) + ":" + std::string(ref));
      }
      u = *base;
      size_t q = ref.find('?');
      size_t h = ref.find('#');
      std::string_view path_part = ref.substr(0, std::min(q==std::string_view::npos?ref.size():q,
                                                           h==std::string_view::npos?ref.size():h));
      u.path = normalize_path(std::string(path_part));
      if(q!=std::string_view::npos){
        size_t end = h==std::string_view::npos?ref.size():h;
        u.query = std::string(ref.substr(q+1, end-q-1));
      } else u.query.clear();
      if(h!=std::string_view::npos) u.fragment = std::string(ref.substr(h+1));
      else u.fragment.clear();
      u.valid=true;
      return u;
    }
    if(ref[0]=='?'){
      u = *base;
      size_t h = ref.find('#');
      u.query = std::string(ref.substr(1, h==std::string_view::npos?ref.size():h-1));
      u.fragment = h==std::string_view::npos?"":std::string(ref.substr(h+1));
      u.valid=true;
      return u;
    }
    // relative-path reference
    u = *base;
    // dir actual = base path hasta último '/'
    std::string dir = base->path;
    size_t slash = dir.rfind('/');
    dir = slash==std::string::npos ? "/" : dir.substr(0, slash+1);
    std::string combined = dir + std::string(ref);
    size_t q = combined.find('?');
    size_t h = combined.find('#');
    // ojo: combined.substr devuelve std::string temporal; guardarlo en string_view
    // dejaba la vista colgando (stack-use-after-scope) y URLs corruptas.
    std::string path_part = combined.substr(0, std::min(q==std::string::npos?combined.size():q,
                                                        h==std::string::npos?combined.size():h));
    u.path = normalize_path(path_part);
    if(q!=std::string::npos){
      size_t end = h==std::string::npos?combined.size():h;
      u.query = combined.substr(q+1, end-q-1);
    } else u.query.clear();
    if(h!=std::string::npos) u.fragment = combined.substr(h+1);
    else u.fragment.clear();
    u.valid=true;
    return u;
  }

  // URL absoluta
  u.scheme = to_lower(s.substr(0, colon));
  std::string_view rest = s.substr(colon+1);

  // about:, data:, javascript: — sin authority
  if(u.scheme=="about" || u.scheme=="data" || u.scheme=="javascript" || u.scheme=="blob" || u.scheme=="view-source"){
    u.path = std::string(rest);
    u.valid = true;
    return u;
  }

  // authority
  if(rest.size()>=2 && rest[0]=='/' && rest[1]=='/'){
    rest.remove_prefix(2);
    size_t end = rest.find_first_of("/?#");
    std::string_view auth = end==std::string_view::npos?rest:rest.substr(0,end);
    rest = end==std::string_view::npos?std::string_view{}:rest.substr(end);
    u.has_authority = true;
    // userinfo
    size_t at = auth.rfind('@');
    if(at!=std::string_view::npos){
      u.userinfo = std::string(auth.substr(0,at));
      auth.remove_prefix(at+1);
    }
    // host:port (soporta [IPv6])
    if(!auth.empty() && auth[0]=='['){
      size_t rb = auth.find(']');
      if(rb!=std::string_view::npos){
        u.host = to_lower(auth.substr(1, rb-1));
        if(rb+1<auth.size() && auth[rb+1]==':')
          u.port = std::string(auth.substr(rb+2));
      } else u.host = to_lower(auth);
    } else {
      size_t c = auth.rfind(':');
      if(c!=std::string_view::npos && auth.find(':')==c){
        u.host = to_lower(auth.substr(0,c));
        u.port = std::string(auth.substr(c+1));
      } else u.host = to_lower(auth);
    }
  } else {
    // file:///... u otros sin host
    if(starts_with(rest, "/")) { /* ok */ }
  }

  // path/query/fragment
  size_t h = rest.find('#');
  if(h!=std::string_view::npos){ u.fragment = std::string(rest.substr(h+1)); rest = rest.substr(0,h); }
  size_t q = rest.find('?');
  if(q!=std::string_view::npos){ u.query = std::string(rest.substr(q+1)); rest = rest.substr(0,q); }
  if(rest.empty()){
    u.path = u.has_authority ? "/" : "";
  } else {
    u.path = std::string(rest);
    if(u.has_authority && u.path[0]!='/') u.path = "/"+u.path;
    if(u.scheme=="http"||u.scheme=="https"||u.scheme=="file")
      u.path = normalize_path(u.path);
  }
  if((u.scheme=="http"||u.scheme=="https") && u.path.empty()) u.path="/";
  u.valid = true;
  return u;
}

std::string Url::str() const {
  std::string r;
  if(!scheme.empty()){ r+=scheme; r+=':'; }
  if(has_authority){
    r+="//";
    if(!userinfo.empty()){ r+=userinfo; r+='@'; }
    if(host.find(':')!=std::string::npos && host.find(']')==std::string::npos) { r+='['; r+=host; r+=']'; }
    else r+=host;
    if(!port.empty()){ r+=':'; r+=port; }
  }
  r+=path;
  if(!query.empty()){ r+='?'; r+=query; }
  if(!fragment.empty()){ r+='#'; r+=fragment; }
  return r;
}

std::string Url::origin() const {
  std::string r = scheme + "://";
  if(host.find(':')!=std::string::npos && host.find(']')==std::string::npos) { r+='['; r+=host; r+=']'; }
  else r+=host;
  if(!port.empty()) { r+=':'; r+=port; }
  return r;
}

std::string Url::pretty() const {
  std::string r;
  if(has_authority){
    if(scheme=="http" && (port.empty()||port=="80")) r = host;
    else if(scheme=="https" && (port.empty()||port=="443")) r = host;
    else r = host + (port.empty()?"":":"+port);
  }
  r += path;
  if(path=="/" && query.empty()) r = r.substr(0, r.size()-1);
  if(!query.empty()){ r+='?'; r+=query; }
  return r;
}

int Url::default_port() const {
  if(scheme=="http") return 80;
  if(scheme=="https") return 443;
  if(scheme=="file") return 0;
  return 0;
}

std::string Url::resolve(const std::string& base, const std::string& ref){
  auto b = Url::parse(base);
  auto r = Url::parse(ref, b ? &*b : nullptr);
  if(r) return r->str();
  return ref;
}

} // namespace jp
