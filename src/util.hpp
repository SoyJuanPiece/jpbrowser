// util.hpp — utilidades básicas (UTF-8, texto, números). Todo escrito a mano.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace jp {

// ---------- ASCII ----------
inline bool is_ascii_space(char c) { return c==' '||c=='\t'||c=='\n'||c=='\r'||c=='\f'||c=='\v'; }
inline char to_lower(char c){ return (c>='A'&&c<='Z')?char(c+32):c; }
inline char to_upper(char c){ return (c>='a'&&c<='z')?char(c-32):c; }

inline std::string to_lower(std::string_view s){
  std::string r(s); for(char&c:r) c=to_lower(c); return r;
}
inline std::string trim(std::string_view s){
  size_t a=0,b=s.size();
  while(a<b && is_ascii_space(s[a])) a++;
  while(b>a && is_ascii_space(s[b-1])) b--;
  return std::string(s.substr(a,b-a));
}
inline bool starts_with(std::string_view s, std::string_view p){
  return s.size()>=p.size() && s.compare(0,p.size(),p)==0;
}
inline bool ends_with(std::string_view s, std::string_view p){
  return s.size()>=p.size() && s.compare(s.size()-p.size(),p.size(),p)==0;
}
inline std::vector<std::string_view> split(std::string_view s, char sep){
  std::vector<std::string_view> out; size_t start=0;
  for(size_t i=0;i<=s.size();i++){
    if(i==s.size()||s[i]==sep){ if(i>start) out.push_back(s.substr(start,i-start)); start=i+1; }
  }
  return out;
}
inline std::string join(const std::vector<std::string>& v, std::string_view sep){
  std::string r; for(size_t i=0;i<v.size();i++){ if(i) r+=sep; r+=v[i]; } return r;
}

// ---------- números ----------
inline bool parse_int(std::string_view s, long& out){
  if(s.empty()) return false;
  char* end=nullptr; std::string tmp(s);
  long v = strtol(tmp.c_str(), &end, 10);
  if(end==tmp.c_str() || *end!='\0') return false;
  out=v; return true;
}
inline bool parse_double(std::string_view s, double& out){
  if(s.empty()) return false;
  char* end=nullptr; std::string tmp(s);
  double v = strtod(tmp.c_str(), &end);
  while(end && *end && is_ascii_space(*end)) end++;
  if(end==tmp.c_str() || (end && *end!='\0')) return false;
  out=v; return true;
}
inline std::string to_str(long v){ char b[32]; snprintf(b,sizeof b,"%ld",v); return b; }
inline std::string to_str(double v){
  char b[64];
  if(v==(double)(long long)v && v>-1e15 && v<1e15) snprintf(b,sizeof b,"%lld",(long long)v);
  else snprintf(b,sizeof b,"%.6g",v);
  return b;
}

// ---------- UTF-8 ----------
// Decodifica un codepoint. Devuelve bytes consumidos (1..4), 0 si inválido.
inline int utf8_decode(const char* s, size_t len, uint32_t& cp){
  if(len==0) return 0;
  unsigned char c0=(unsigned char)s[0];
  if(c0<0x80){ cp=c0; return 1; }
  int n=0; uint32_t v=0;
  if((c0&0xE0)==0xC0){ n=2; v=c0&0x1F; }
  else if((c0&0xF0)==0xE0){ n=3; v=c0&0x0F; }
  else if((c0&0xF8)==0xF0){ n=4; v=c0&0x07; }
  else return 0;
  if((size_t)n>len) return 0;
  for(int i=1;i<n;i++){
    unsigned char ci=(unsigned char)s[i];
    if((ci&0xC0)!=0x80) return 0;
    v=(v<<6)|(ci&0x3F);
  }
  // validación básica
  if(n==2 && v<0x80) return 0;
  if(n==3 && v<0x800) return 0;
  if(n==4 && v<0x10000) return 0;
  if(v>0x10FFFF) return 0;
  cp=v; return n;
}
inline void utf8_encode(uint32_t cp, std::string& out){
  if(cp<0x80){ out.push_back(char(cp)); }
  else if(cp<0x800){ out.push_back(char(0xC0|(cp>>6))); out.push_back(char(0x80|(cp&0x3F))); }
  else if(cp<0x10000){ out.push_back(char(0xE0|(cp>>12))); out.push_back(char(0x80|((cp>>6)&0x3F))); out.push_back(char(0x80|(cp&0x3F))); }
  else { out.push_back(char(0xF0|(cp>>18))); out.push_back(char(0x80|((cp>>12)&0x3F))); out.push_back(char(0x80|((cp>>6)&0x3F))); out.push_back(char(0x80|(cp&0x3F))); }
}
inline size_t utf8_len(std::string_view s){
  size_t i=0,n=0; uint32_t cp;
  while(i<s.size()){ int k=utf8_decode(s.data()+i,s.size()-i,cp); if(!k){i++;continue;} i+=k; n++; }
  return n;
}
// Posición de byte del i-ésimo codepoint (para editar texto del omnibox)
inline size_t utf8_byte_index(std::string_view s, size_t char_index){
  size_t i=0,n=0; uint32_t cp;
  while(i<s.size() && n<char_index){ int k=utf8_decode(s.data()+i,s.size()-i,cp); if(!k){i++;continue;} i+=k; n++; }
  return i;
}

// ---------- entidades HTML (las esenciales) ----------
inline std::string html_unescape(std::string_view s){
  std::string out; out.reserve(s.size());
  for(size_t i=0;i<s.size();){
    if(s[i]!='&'){ out.push_back(s[i++]); continue; }
    size_t semi=i+1; while(semi<s.size() && semi-i<32 && s[semi]!=';' && s[semi]!='&' && s[semi]!=' ' && s[semi]!='\n' && s[semi]!='\t') semi++;
    if(semi>=s.size() || s[semi]!=';'){ out.push_back(s[i++]); continue; }
    std::string_view ent = s.substr(i+1, semi-i-1);
    bool ok=false;
    if(ent=="amp") { out+='&'; ok=true; }
    else if(ent=="lt") { out+='<'; ok=true; }
    else if(ent=="gt") { out+='>'; ok=true; }
    else if(ent=="quot") { out+='"'; ok=true; }
    else if(ent=="apos") { out+='\''; ok=true; }
    else if(ent=="nbsp") { out+='\xC2'; out+='\xA0'; ok=true; }
    else if(ent=="copy") { out+="\xC2\xA9"; ok=true; }
    else if(ent=="reg") { out+="\xC2\xAE"; ok=true; }
    else if(ent=="hellip") { out+="\xE2\x80\xA6"; ok=true; }
    else if(ent=="mdash") { out+="\xE2\x80\x94"; ok=true; }
    else if(ent=="ndash") { out+="\xE2\x80\x93"; ok=true; }
    else if(ent=="rsquo") { out+="\xE2\x80\x99"; ok=true; }
    else if(ent=="lsquo") { out+="\xE2\x80\x98"; ok=true; }
    else if(ent=="rdquo") { out+="\xE2\x80\x9D"; ok=true; }
    else if(ent=="ldquo") { out+="\xE2\x80\x9C"; ok=true; }
    else if(ent=="trade") { out+="\xE2\x84\xA2"; ok=true; }
    else if(ent=="deg")  { out+="\xC2\xB0"; ok=true; }
    else if(ent=="bull") { out+="\xE2\x80\xA2"; ok=true; }
    else if(!ent.empty() && ent[0]=='#'){
      long cpv;
      if(ent.size()>1 && (ent[1]=='x'||ent[1]=='X')){
        std::string hex(ent.substr(2)); char* e=nullptr;
        cpv=strtol(hex.c_str(),&e,16); if(e&&*e=='\0'&&!hex.empty()) { if(cpv>0&&cpv<=0x10FFFF) { utf8_encode((uint32_t)cpv,out); ok=true; } }
      } else {
        std::string dec(ent.substr(1)); char* e=nullptr;
        cpv=strtol(dec.c_str(),&e,10); if(e&&*e=='\0'&&!dec.empty()) { if(cpv>0&&cpv<=0x10FFFF) { utf8_encode((uint32_t)cpv,out); ok=true; } }
      }
    }
    if(ok){ i=semi+1; continue; }
    out.push_back(s[i++]);
  }
  return out;
}

// escape para atributos/texto de nuestro propio markup
inline std::string html_escape(std::string_view s){
  std::string o; o.reserve(s.size());
  for(char c:s){
    switch(c){
      case '&': o+="&amp;"; break;
      case '<': o+="&lt;"; break;
      case '>': o+="&gt;"; break;
      case '"': o+="&quot;"; break;
      default: o.push_back(c);
    }
  }
  return o;
}

// ---------- hex ----------
inline std::string bytes_to_hex(const uint8_t* p, size_t n){
  static const char* H="0123456789abcdef";
  std::string r; r.reserve(n*2);
  for(size_t i=0;i<n;i++){ r.push_back(H[p[i]>>4]); r.push_back(H[p[i]&15]); }
  return r;
}

} // namespace jp
