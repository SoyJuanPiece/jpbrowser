// css.cpp — parser CSS, matching de selectores, cascada y estilos computados
#include "css.hpp"
#include "util.hpp"
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <unordered_map>
#include <functional>

namespace jp {

// ======================== colores ========================
static const std::unordered_map<std::string, uint32_t>& named_colors(){
  static const std::unordered_map<std::string,uint32_t> m = {
    {"black",0x000000},{"white",0xffffff},{"red",0xff0000},{"green",0x008000},
    {"blue",0x0000ff},{"yellow",0xffff00},{"cyan",0x00ffff},{"magenta",0xff00ff},
    {"gray",0x808080},{"grey",0x808080},{"silver",0xc0c0c0},{"maroon",0x800000},
    {"olive",0x808000},{"lime",0x00ff00},{"aqua",0x00ffff},{"teal",0x008080},
    {"navy",0x000080},{"fuchsia",0xff00ff},{"purple",0x800080},{"orange",0xffa500},
    {"pink",0xffc0cb},{"brown",0xa52a2a},{"gold",0xffd700},{"indigo",0x4b0082},
    {"violet",0xee82ee},{"tomato",0xff6347},{"salmon",0xfa8072},{"khaki",0xf0e68c},
    {"lavender",0xe6e6fa},{"beige",0xf5f5dc},{"crimson",0xdc143c},
    {"darkred",0x8b0000},{"darkgreen",0x006400},{"darkblue",0x00008b},
    {"darkgray",0xa9a9a9},{"darkgrey",0xa9a9a9},{"darkorange",0xff8c00},
    {"darkslategray",0x2f4f4f},{ "lightgray",0xd3d3d3},{"lightgrey",0xd3d3d3},
    {"lightblue",0xadd8e6},{"lightgreen",0x90ee90},{"lightyellow",0xffffe0},
    {"white",0xffffff},{"whitesmoke",0xf5f5f5},{"gainsboro",0xdcdcdc},
    {"royalblue",0x4169e1},{"steelblue",0x4682b4},{"skyblue",0x87ceeb},
    {"slateblue",0x6a5acd},{"slategray",0x708090},{"seagreen",0x2e8b57},
    {"forestgreen",0x228b22},{"dodgerblue",0x1e90ff},{"cornflowerblue",0x6495ed},
    {"cadetblue",0x5f9ea0},{"midnightblue",0x191970},{"turquoise",0x40e0d0},
    {"mediumblue",0x0000cd},{"orchid",0xda70d6},{"plum",0xdda0dd},
    {"thistle",0xd8bfd8},{"tan",0xd2b48c},{"chocolate",0xd2691e},
    {"peru",0xcd853f},{"sienna",0xa0522d},{"saddlebrown",0x8b4513},
    {"firebrick",0xb22222},{"indianred",0xcd5c5c},{"mediumseagreen",0x3cb371},
    {"mediumturquoise",0x48d1cc},{"rosybrown",0xbc8f8f},{"burlywood",0xdeb887},
    {"wheat",0xf5deb3},{"sandybrown",0xf4a460},{"peachpuff",0xffdab9},
    {"mistyrose",0xffe4e1},{"aliceblue",0xf0f8ff},{"antiquewhite",0xfaebd7},
    {"aquamarine",0x7fffd4},{"azure",0xf0ffff},{"bisque",0xffe4c4},
    {"blanchedalmond",0xffebcd},{"blueviolet",0x8a2be2},{"brown",0xa52a2a},
    {"burlywood",0xdeb887},{"chartreuse",0x7fff00},{"chocolate",0xd2691e},
    {"coral",0xff7f50},{"cornsilk",0xfff8dc},{"darkcyan",0x008b8b},
    {"darkgoldenrod",0xb8860b},{"darkmagenta",0x8b008b},{"darkolivegreen",0x556b2f},
    {"darkorange",0xff8c00},{"darkorchid",0x9932cc},{"darksalmon",0xe9967a},
    {"darkseagreen",0x8fbc8f},{"darkslateblue",0x483d8b},{"darkslategray",0x2f4f4f},
    {"darkturquoise",0x00ced1},{"darkviolet",0x9400d3},{"deeppink",0xff1493},
    {"deepskyblue",0x00bfff},{"dimgray",0x696969},{"dimgrey",0x696969},
    {"dodgerblue",0x1e90ff},{"firebrick",0xb22222},{"floralwhite",0xfffaf0},
    {"gainsboro",0xdcdcdc},{"ghostwhite",0xf8f8ff},{"gold",0xffd700},
    {"goldenrod",0xdaa520},{"greenyellow",0xadff2f},{"honeydew",0xf0fff0},
    {"hotpink",0xff69b4},{"indianred",0xcd5c5c},{"ivory",0xfffff0},
    {"khaki",0xf0e68c},{"lavenderblush",0xfff0f5},{"lawngreen",0x7cfc00},
    {"lemonchiffon",0xfffacd},{"lightblue",0xadd8e6},{"lightcoral",0xf08080},
    {"lightcyan",0xe0ffff},{"lightgoldenrodyellow",0xfafad2},{"lightpink",0xffb6c1},
    {"lightsalmon",0xffa07a},{"lightseagreen",0x20b2aa},{"lightskyblue",0x87cefa},
    {"lightslategray",0x778899},{"lightsteelblue",0xb0c4de},{"lightyellow",0xffffe0},
    {"limegreen",0x32cd32},{"linen",0xfaf0e6},{"mediumaquamarine",0x66cdaa},
    {"mediumorchid",0xba55d3},{"mediumpurple",0x9370db},{"mediumslateblue",0x7b68ee},
    {"mediumspringgreen",0x00fa9a},{"mediumvioletred",0xc71585},{ "midnightblue",0x191970},
    {"mintcream",0xf5fffa},{"mistyrose",0xffe4e1},{"moccasin",0xffe4b5},
    {"navajowhite",0xffdead},{"oldlace",0xfdf5e6},{"olivedrab",0x6b8e23},
    {"orange",0xffa500},{"orangered",0xff4500},{"orchid",0xda70d6},
    {"palegoldenrod",0xeee8aa},{"palegreen",0x98fb98},{"paleturquoise",0xafeeee},
    {"palevioletred",0xdb7093},{"papayawhip",0xffefd5},{"peachpuff",0xffdab9},
    {"peru",0xcd853f},{"pink",0xffc0cb},{"plum",0xdda0dd},{"powderblue",0xb0e0e6},
    {"rebeccapurple",0x663399},{"rosybrown",0xbc8f8f},{"royalblue",0x4169e1},
    {"saddlebrown",0x8b4513},{"salmon",0xfa8072},{"sandybrown",0xf4a460},
    {"seagreen",0x2e8b57},{"seashell",0xfff5ee},{"sienna",0xa0522d},
    {"silver",0xc0c0c0},{"skyblue",0x87ceeb},{"slateblue",0x6a5acd},
    {"slategray",0x708090},{"snow",0xfffafa},{"springgreen",0x00ff7f},
    {"steelblue",0x4682b4},{"tan",0xd2b48c},{"teal",0x008080},{"thistle",0xd8bfd8},
    {"tomato",0xff6347},{"turquoise",0x40e0d0},{"violet",0xee82ee},
    {"wheat",0xf5deb3},{"whitesmoke",0xf5f5f5},{"yellowgreen",0x9acd32},
    {"transparent",0x000000}
  };
  return m;
}

bool parse_color(std::string_view sv, Color& out){
  std::string trimmed = trim(sv);
  std::string_view s = trimmed;
  if(s.empty()) return false;
  std::string ls = to_lower(s);
  if(ls == "transparent"){ out = Color{0,0,0,0}; return true; }
  auto& nc = named_colors();
  auto it = nc.find(ls);
  if(it != nc.end()){ out = Color::from_rgb(it->second); if(ls=="transparent") out.a=0; return true; }
  if(s[0]=='#'){
    std::string h(s.substr(1));
    auto hex = [](char c)->int{
      if(c>='0'&&c<='9') return c-'0';
      if(c>='a'&&c<='f') return c-'a'+10;
      if(c>='A'&&c<='F') return c-'A'+10;
      return -1;
    };
    if(h.size()==3 || h.size()==4){
      int r=hex(h[0]),g=hex(h[1]),b=hex(h[2]);
      int a = h.size()==4?hex(h[3]):15;
      if(r<0||g<0||b<0||a<0) return false;
      out = Color{uint8_t(r*17),uint8_t(g*17),uint8_t(b*17),uint8_t(a*17)};
      return true;
    }
    if(h.size()==6 || h.size()==8){
      int v[8];
      for(int i=0;i<(int)h.size();i++){ v[i]=hex(h[i]); if(v[i]<0) return false; }
      out = Color{uint8_t(v[0]*16+v[1]),uint8_t(v[2]*16+v[3]),uint8_t(v[4]*16+v[5]),
                  h.size()==8?uint8_t(v[6]*16+v[7]):255};
      return true;
    }
    return false;
  }
  if(starts_with(ls, "rgb") || starts_with(ls, "hsl")){
    size_t open = s.find('(');
    size_t close = s.rfind(')');
    if(open==std::string_view::npos || close==std::string_view::npos || close<open) return false;
    std::string inside(s.substr(open+1, close-open-1));
    auto parts = split(inside, ',');
    if(parts.size() < 3) return false;
    auto num = [](std::string_view tv, bool& ok)->float{
      std::string tt = trim(tv); std::string_view t = tt;
      ok=false;
      double d; if(parse_double(t, d)){ ok=true; return (float)d; }
      return 0;
    };
    bool ok1,ok2,ok3;
    float r=num(parts[0],ok1), g=num(parts[1],ok2), b=num(parts[2],ok3);
    float a = 1.f;
    if(parts.size()>=4){ bool ok4; a = num(parts[3],ok4); if(!ok4) a=1.f; }
    if(!ok1||!ok2||!ok3) return false;
    // percentages
    if(trim(parts[0]).ends_with('%')) r = r*255/100;
    if(trim(parts[1]).ends_with('%')) g = g*255/100;
    if(trim(parts[2]).ends_with('%')) b = b*255/100;
    if(ls.starts_with("hsl")){
      // hsl → rgb
      float h=fmod(r,360.f); if(h<0)h+=360;
      float sat=g/100.f, lig=b/100.f;
      float c=(1-fabs(2*lig-1))*sat;
      float x=c*(1-fabs(fmod(h/60.f,2.f)-1));
      float m=lig-c/2;
      float rr=0,gg=0,bb=0;
      if(h<60){rr=c;gg=x;} else if(h<120){rr=x;gg=c;}
      else if(h<180){gg=c;bb=x;} else if(h<240){gg=x;bb=c;}
      else if(h<300){rr=x;bb=c;} else {rr=c;bb=x;}
      r=(rr+m)*255; g=(gg+m)*255; b=(bb+m)*255;
    }
    auto cl=[](float v)->uint8_t{ return uint8_t(std::clamp(v,0.f,255.f)+0.5f); };
    out = Color{cl(r),cl(g),cl(b),cl(a*255)};
    return true;
  }
  return false;
}

bool parse_length(std::string_view sv, Length& out){
  std::string trimmed = trim(sv); // trim devuelve string temporal: no encadenar en sv
  std::string_view s = trimmed;
  if(s.empty()) return false;
  if(s=="auto"){ out = Length::auto_(); return true; }
  if(s=="0"){ out = Length::from_px(0); return true; }
  double v; std::string num;
  size_t i=0;
  if(s[0]=='-'||s[0]=='+') i=1;
  while(i<s.size() && (isdigit((unsigned char)s[i])||s[i]=='.')) { num.push_back(s[i]); i++; }
  if(num.empty() || !parse_double(num, v)) return false;
  std::string unit = to_lower(s.substr(i));
  if(unit.empty() || unit=="px"){ out = Length::from_px((float)v); return true; }
  if(unit=="pt"){ out = Length::from_px((float)v * 96.f/72.f); return true; }
  if(unit=="pc"){ out = Length::from_px((float)v * 16.f); return true; }
  if(unit=="in"){ out = Length::from_px((float)v * 96.f); return true; }
  if(unit=="cm"){ out = Length::from_px((float)v * 96.f/2.54f); return true; }
  if(unit=="mm"){ out = Length::from_px((float)v * 96.f/25.4f); return true; }
  if(unit=="em"){ out = Length::from_px((float)v); out.is_percent=false; out.px=(float)v; /* em se resuelve luego con font-size */ return true; }
  if(unit=="rem"){ out = Length::from_px((float)v); return true; }
  if(unit=="%"){ out = Length::from_pct((float)v); return true; }
  if(unit=="vw"){ out = Length::from_pct((float)v/10.f); return true; } // aproximado como % de ancho
  if(unit=="vh"){ out = Length::from_pct((float)v/10.f); return true; }
  return false;
}

// ======================== tokenizer CSS ========================
namespace {

enum class CT { Ident, Number, Dimension, Percent, String, Hash, Delim, LParen, RParen,
                LBrace, RBrace, LBracket, RBracket, Colon, Semicolon, Comma, AtKeyword,
                IncludeMatch, DashMatch, PrefixMatch, SuffixMatch, ContainsMatch, CDelim,
                Whitespace, Comment, Eof };

struct CToken {
  CT type = CT::Eof;
  std::string value;
  double num = 0;
};

struct CssLexer {
  std::string_view src;
  size_t pos = 0;
  explicit CssLexer(std::string_view s): src(s) {}
  bool eof() const { return pos >= src.size(); }
  char cur() const { return pos<src.size()?src[pos]:'\0'; }
  char at(size_t i) const { return pos+i<src.size()?src[pos+i]:'\0'; }

  void skip_ws_and_comments(){
    while(!eof()){
      if(is_ascii_space(cur())){ pos++; continue; }
      if(cur()=='/' && at(1)=='*'){
        pos += 2;
        while(!eof() && !(cur()=='*' && at(1)=='/')) pos++;
        if(!eof()) pos += 2;
        continue;
      }
      break;
    }
  }

  CToken next(){
    skip_ws_and_comments();
    if(eof()) return {CT::Eof, "", 0};
    char c = cur();
    if(isalpha((unsigned char)c) || c=='_' || c=='-' || (unsigned char)c>=0x80 || c=='\\'){
      std::string id;
      while(!eof()){
        char ch = cur();
        if(ch=='\\'){ pos++; if(!eof()){ id.push_back(cur()); pos++; } continue; }
        if(isalnum((unsigned char)ch) || ch=='_' || ch=='-' || (unsigned char)ch>=0x80){
          id.push_back(ch); pos++;
        } else break;
      }
      // puede ser @keyword
      if(id.size() && id[0]=='@'){ /* raro, tratado abajo */ }
      return {CT::Ident, id, 0};
    }
    if(isdigit((unsigned char)c) || ((c=='.'||c=='-'||c=='+') && isdigit((unsigned char)at(1))) ||
       ((c=='-'||c=='+') && at(1)=='.' && isdigit((unsigned char)at(2)))){
      std::string num;
      if(c=='-'||c=='+'){ num.push_back(c); pos++; }
      while(!eof() && (isdigit((unsigned char)cur())||cur()=='.')){ num.push_back(cur()); pos++; }
      // exponente
      if(cur()=='e'||cur()=='E'){
        size_t save=pos;
        std::string e; e.push_back(cur()); pos++;
        if(cur()=='-'||cur()=='+'){ e.push_back(cur()); pos++; }
        if(isdigit((unsigned char)cur())){
          while(isdigit((unsigned char)cur())){ e.push_back(cur()); pos++; }
          num += e;
        } else pos = save;
      }
      double v = atof(num.c_str());
      // unidad?
      if(!eof() && (isalpha((unsigned char)cur())||cur()=='-'||cur()=='%')){
        std::string unit;
        if(cur()=='%'){ pos++; return {CT::Percent, "", v}; }
        while(!eof() && (isalnum((unsigned char)cur())||cur()=='-')){ unit.push_back(cur()); pos++; }
        return {CT::Dimension, unit, v};
      }
      return {CT::Number, num, v};
    }
    if(c=='"' || c=='\''){
      char q = c; pos++;
      std::string s;
      while(!eof() && cur()!=q){
        if(cur()=='\\'){ pos++; if(!eof()){ s.push_back(cur()); pos++; } continue; }
        if(cur()=='\n') break;
        s.push_back(cur()); pos++;
      }
      if(!eof()) pos++;
      return {CT::String, s, 0};
    }
    if(c=='#'){
      pos++;
      std::string h;
      while(!eof() && (isalnum((unsigned char)cur())||cur()=='-'||cur()=='_'||(unsigned char)cur()>=0x80)){
        h.push_back(cur()); pos++;
      }
      return {CT::Hash, h, 0};
    }
    if(c=='@'){ pos++; auto t = next(); if(t.type==CT::Ident){ t.type=CT::AtKeyword; } return t; }
    if(c=='/' && at(1)=='='){ pos+=2; return {CT::IncludeMatch,"",0}; }
    if(c=='|' && at(1)=='='){ pos+=2; return {CT::DashMatch,"",0}; }
    if(c=='^' && at(1)=='='){ pos+=2; return {CT::PrefixMatch,"",0}; }
    if(c=='$' && at(1)=='='){ pos+=2; return {CT::SuffixMatch,"",0}; }
    if(c=='*' && at(1)=='='){ pos+=2; return {CT::ContainsMatch,"",0}; }
    if(c=='~'){ pos++; return {CT::Delim,"~",0}; }
    pos++;
    switch(c){
      case '(': return {CT::LParen,"",0};
      case ')': return {CT::RParen,"",0};
      case '{': return {CT::LBrace,"",0};
      case '}': return {CT::RBrace,"",0};
      case '[': return {CT::LBracket,"",0};
      case ']': return {CT::RBracket,"",0};
      case ':': return {CT::Colon,"",0};
      case ';': return {CT::Semicolon,"",0};
      case ',': return {CT::Comma,"",0};
      case '.': return {CT::Delim,".",0};
      default: return {CT::Delim, std::string(1,c), 0};
    }
  }

  CToken peek(){ size_t save=pos; auto t=next(); pos=save; return t; }
};

// lee raw text de {} balanceado o ; para valores
std::string read_value_raw(CssLexer& lx){
  std::string out;
  int depth = 0;
  while(!lx.eof()){
    char c = lx.cur();
    if(c=='{' && depth==0) break;
    if(c=='}' && depth==0) break;
    if(c==';' && depth==0){ lx.pos++; break; }
    if(c=='(') depth++;
    if(c==')') depth--;
    // comentarios
    if(c=='/' && lx.at(1)=='*'){
      lx.pos += 2;
      while(!lx.eof() && !(lx.cur()=='*' && lx.at(1)=='/')) lx.pos++;
      if(!lx.eof()) lx.pos += 2;
      continue;
    }
    out.push_back(c);
    lx.pos++;
  }
  return trim(out);
}

// lee bloque {} para at-rule
std::string read_block_raw(CssLexer& lx){
  lx.skip_ws_and_comments();
  if(lx.cur()!='{') return "";
  lx.pos++;
  std::string out;
  int depth = 1;
  while(!lx.eof() && depth>0){
    char c = lx.cur();
    if(c=='{') depth++;
    if(c=='}'){ depth--; if(depth==0){ lx.pos++; break; } }
    out.push_back(c);
    lx.pos++;
  }
  return out;
}

} // namespace

// ======================== parseo de selectores ========================
static bool parse_simple_selector(CssLexer& lx, SimpleSelector& out){
  bool any = false;
  for(;;){
    // Un compuesto termina en espacio o combinador. next()/peek() saltan
    // espacios, así que hay que mirar el carácter crudo antes de consumir:
    // sin esto, ".card a" se leía como un solo compuesto (clase card + tipo a).
    if(lx.eof()) break;
    char raw = lx.cur();
    if(is_ascii_space(raw) || raw=='>' || raw=='+' || raw=='~' ||
       raw==',' || raw=='{' || raw=='}' || raw=='(') break;
    if(raw=='/' && lx.at(1)=='*') break;
    auto t = lx.peek();
    if(t.type == CT::Ident){
      auto tok = lx.next();
      if(out.type.empty() && out.classes.empty() && out.id.empty() && out.attrs.empty() && out.pseudos.empty())
        out.type = tok.value;
      else if(out.type.empty() && out.classes.empty() && out.id.empty() && out.attrs.empty() && out.pseudos.empty())
        out.type = tok.value;
      else {
        // tipo después de combinador u otro — solo si está vacío
        if(out.type.empty()) out.type = tok.value; else return false;
      }
      any = true;
    } else if(t.type == CT::Delim && t.value == "*"){
      lx.next();
      any = true;
    } else if(t.type == CT::Delim && t.value == "."){
      lx.next();
      auto id = lx.next();
      if(id.type != CT::Ident) return false;
      out.classes.push_back(id.value);
      any = true;
    } else if(t.type == CT::Hash){
      lx.next();
      out.id = t.value;
      any = true;
    } else if(t.type == CT::LBracket){
      lx.next();
      auto name = lx.next();
      if(name.type != CT::Ident) return false;
      SimpleSelector::Attr a; a.name = name.value; a.op = AttrOp::Exists;
      auto op = lx.peek();
      if(op.type==CT::Delim && op.value=="="){ lx.next(); a.op=AttrOp::Equals; }
      else if(op.type==CT::IncludeMatch){ lx.next(); a.op=AttrOp::Includes; }
      else if(op.type==CT::DashMatch){ lx.next(); a.op=AttrOp::DashMatch; }
      else if(op.type==CT::PrefixMatch){ lx.next(); a.op=AttrOp::Prefix; }
      else if(op.type==CT::SuffixMatch){ lx.next(); a.op=AttrOp::Suffix; }
      else if(op.type==CT::ContainsMatch){ lx.next(); a.op=AttrOp::Contains; }
      if(a.op != AttrOp::Exists){
        auto v = lx.next();
        if(v.type != CT::String && v.type != CT::Ident) return false;
        a.value = v.value;
        // posible i/s flag
        auto flag = lx.peek();
        if(flag.type==CT::Ident && (flag.value=="i"||flag.value=="s")) lx.next();
      }
      auto close = lx.next();
      if(close.type != CT::RBracket) return false;
      out.attrs.push_back(a);
      any = true;
    } else if(t.type == CT::Colon){
      lx.next();
      auto name = lx.next();
      if(name.type != CT::Ident) return false;
      SimpleSelector::Pseudo p; p.name = to_lower(name.value);
      // doble colon → pseudo-element (lo tratamos como pseudo simple por ahora)
      if(lx.peek().type == CT::Colon){ lx.next(); auto el = lx.next(); p.name = to_lower(el.value); p.name = "::"+p.name; }
      if(lx.peek().type == CT::LParen){
        lx.next();
        // leer hasta ) balanceado
        std::string arg; int depth=1;
        while(!lx.eof() && depth>0){
          char c = lx.cur();
          if(c=='(') depth++;
          if(c==')'){ depth--; if(depth==0){ lx.pos++; break; } }
          arg.push_back(c); lx.pos++;
        }
        p.arg = trim(arg);
      }
      out.pseudos.push_back(p);
      any = true;
    } else break;
  }
  return any;
}

static bool parse_selector_text(const std::string& text, Selector& out){
  CssLexer lx(text);
  Combinator pending = Combinator::None;
  for(;;){
    // El espacio ES el combinador descendiente; hay que anotarlo antes de
    // que skip_ws_and_comments() se lo coma.
    bool had_space = false;
    if(!lx.eof() && is_ascii_space(lx.cur())) had_space = true;
    lx.skip_ws_and_comments();
    if(lx.eof()) break;
    if(had_space && pending == Combinator::None) pending = Combinator::Descendant;
    // combinadores
    char c = lx.cur();
    if(c=='>'){ lx.next(); pending = Combinator::Child; continue; }
    if(c=='+'){ lx.next(); pending = Combinator::AdjacentSibling; continue; }
    if(c=='~'){ lx.next(); pending = Combinator::GeneralSibling; continue; }
    CompoundSelector comp;
    comp.combinator = pending;
    pending = Combinator::None;
    if(!parse_simple_selector(lx, comp.simple)) return false;
    out.parts.push_back(comp);
  }
  return !out.parts.empty();
}

void Selector::compute_specificity(){
  specificity_a = specificity_b = specificity_c = 0;
  for(auto& part : parts){
    if(!part.simple.id.empty()) specificity_a++;
    for(auto& c : part.simple.classes) (void)c, specificity_b++;
    for(auto& a : part.simple.attrs) (void)a, specificity_b++;
    for(auto& p : part.simple.pseudos){
      if(p.name=="hover"||p.name=="link"||p.name=="visited"||p.name=="active"||
         p.name=="focus"||p.name=="first-child"||p.name=="last-child"||p.name=="nth-child"||
         p.name=="root"||p.name=="empty"||p.name=="target"||p.name=="enabled"||
         p.name=="disabled"||p.name=="checked")
        specificity_b++;
      else if(p.name=="not" || p.name.starts_with("::"))
        specificity_c++;
      else
        specificity_c++;
    }
    if(!part.simple.type.empty()) specificity_c++;
  }
}

// ======================== matching ========================
static bool match_simple(const SimpleSelector& s, ElementRef& el){
  if(!s.type.empty() && s.type != el.tag) return false;
  if(!s.id.empty() && s.id != el.id) return false;
  for(auto& c : s.classes) if(!el.has_class(c)) return false;
  for(auto& a : s.attrs){
    std::string_view v = el.attr(a.name);
    bool has = !v.empty() || (el.attributes && [&]{ for(auto& kv: *el.attributes) if(kv.first==a.name) return true; return false; }());
    switch(a.op){
      case AttrOp::Exists: if(!has) return false; break;
      case AttrOp::Equals: if(v != a.value) return false; break;
      case AttrOp::Includes: {
        bool ok=false; size_t i=0;
        std::string sv(v);
        while(i<sv.size()){
          while(i<sv.size() && sv[i]==' ') i++;
          size_t j=i; while(j<sv.size() && sv[j]!=' ') j++;
          if(sv.substr(i,j-i)==a.value){ ok=true; break; }
          i=j;
        }
        if(!ok) return false; break;
      }
      case AttrOp::DashMatch:
        if(!(v==a.value || (v.size()>a.value.size() && v.substr(0,a.value.size())==a.value && v[a.value.size()]=='-')))
          return false;
        break;
      case AttrOp::Prefix: if(!starts_with(v, a.value)) return false; break;
      case AttrOp::Suffix: if(!ends_with(v, a.value)) return false; break;
      case AttrOp::Contains: if(v.find(a.value)==std::string_view::npos) return false; break;
    }
  }
  for(auto& p : s.pseudos){
    std::string name = p.name;
    if(name.starts_with("::")) continue; // pseudo-element: ignorar en matching simple (se maneja en layout)
    if(name=="hover"){ if(!el.hover) return false; }
    else if(name=="link"){ if(!el.link) return false; }
    else if(name=="visited"){ if(!el.visited) return false; }
    else if(name=="active"||name=="focus"){ /* estado dinámico: por ahora false → no matchea */ return false; }
    else if(name=="root"){ if(!el.is_root) return false; }
    else if(name=="first-child"){ if(el.index_in_parent != 0) return false; }
    else if(name=="last-child"){
      if(!el.siblings || el.index_in_parent != (int)el.siblings->size()-1) return false;
    }
    else if(name=="nth-child"){
      // acepta odd, even, n, an+b simple
      std::string arg = p.arg;
      // quitar espacios
      arg.erase(std::remove_if(arg.begin(),arg.end(),::isspace), arg.end());
      int idx = el.index_in_parent + 1;
      bool ok=false;
      if(arg=="odd") ok = (idx%2)==1;
      else if(arg=="even") ok = (idx%2)==0;
      else {
        char* end=nullptr;
        long n = strtol(arg.c_str(), &end, 10);
        if(end && *end=='\0') ok = (idx==(int)n);
        else {
          // an+b: ej "2n+1", "-n+3"
          int a=0,b=0;
          if(sscanf(arg.c_str(), "%dn%+d", &a, &b)==2 || sscanf(arg.c_str(), "%dn", &a)==1){
            if(a!=0){
              int k = idx - b;
              ok = (k % a == 0) && (k/a >= 0);
              if(a<0){ ok = (b - idx) % (-a) == 0 && idx <= b; }
            }
          } else if(sscanf(arg.c_str(), "%+d", &b)==1 || sscanf(arg.c_str(), "%d", &b)==1){
            ok = (idx==(int)b);
          }
        }
      }
      if(!ok) return false;
    }
    else if(name=="not"){
      // sub-selector simple
      Selector sub;
      if(parse_selector_text(p.arg, sub)){
        // matches si alguno de sus selectores matchea → negar
        bool m = false;
        for(auto& part : sub.parts){
          if(match_simple(part.simple, el)){ m=true; break; }
        }
        if(m) return false;
      }
    }
    else if(name=="empty"){
      // sin hijos de texto — el caller no provee hijos aquí; aceptar
    }
    // pseudo-elementos :: no afectan aquí
  }
  return true;
}

bool Selector::matches(ElementRef& el, int) const {
  if(parts.empty()) return false;
  // matchea de derecha a izquierda
  int i = (int)parts.size() - 1;
  if(!match_simple(parts[i].simple, el)) return false;
  i--;
  ElementRef* cur = const_cast<ElementRef*>(&el);
  while(i >= 0){
    Combinator comb = parts[i+1].combinator;
    bool matched = false;
    if(comb == Combinator::None){
      // compuesto sin combinador: debe matchear el mismo elemento (raro)
      if(!match_simple(parts[i].simple, *cur)) return false;
      i--;
      continue;
    }
    if(comb == Combinator::Descendant){
      ElementRef* p = const_cast<ElementRef*>(cur->parent);
      while(p){
        if(match_simple(parts[i].simple, *p)){ cur = p; matched = true; break; }
        p = const_cast<ElementRef*>(p->parent);
      }
    } else if(comb == Combinator::Child){
      ElementRef* p = const_cast<ElementRef*>(cur->parent);
      if(p && match_simple(parts[i].simple, *p)){ cur = p; matched = true; }
    } else if(comb == Combinator::AdjacentSibling){
      // hermano anterior: buscamos en siblings
      if(cur->siblings && cur->index_in_parent > 0){
        ElementRef* prev = const_cast<ElementRef*>(&(*cur->siblings)[cur->index_in_parent-1]);
        if(match_simple(parts[i].simple, *prev)){ cur = prev; matched = true; }
      }
    } else if(comb == Combinator::GeneralSibling){
      if(cur->siblings){
        for(int k=cur->index_in_parent-1;k>=0;k--){
          ElementRef* sib = const_cast<ElementRef*>(&(*cur->siblings)[k]);
          if(match_simple(parts[i].simple, *sib)){ cur = sib; matched = true; break; }
        }
      }
    }
    if(!matched) return false;
    i--;
  }
  return true;
}

// ======================== parseo de hoja de estilo ========================
static void parse_rule_list(std::string_view text, Stylesheet& sheet, const std::string& base);

bool media_matches(const MediaCondition& c, float vw, float vh){
  switch(c.kind){
    case MediaCondition::Always: return true;
    case MediaCondition::MaxWidth: return vw <= c.value;
    case MediaCondition::MinWidth: return vw >= c.value;
    case MediaCondition::MaxHeight: return vh <= c.value;
    case MediaCondition::MinHeight: return vh >= c.value;
    case MediaCondition::Width: return vw == c.value;
    case MediaCondition::Height: return vh == c.value;
    case MediaCondition::OrientationLandscape: return vw > vh;
    case MediaCondition::OrientationPortrait: return vh >= vw;
    case MediaCondition::ColorSchemeDark: return false; // sin preferencia del sistema → claro
    case MediaCondition::ColorSchemeLight: return true;
  }
  return true;
}

static MediaCondition parse_media_condition(std::string s){
  MediaCondition c;
  s = trim(s);
  if(s.empty()){ c.kind = MediaCondition::Always; return c; }
  std::string ls = to_lower(s);
  // quitar paréntesis externos si envuelven todo
  if(ls.size()>=2 && ls.front()=='(' && ls.back()==')'){
    // verificar balance
    int d=0; bool bal=true;
    for(size_t i=0;i<ls.size();i++){
      if(ls[i]=='(') d++;
      else if(ls[i]==')'){ d--; if(d==0 && i<ls.size()-1){ bal=false; break; } }
    }
    if(bal) ls = trim(ls.substr(1, ls.size()-2));
  }
  auto colon = ls.find(':');
  std::string feature = colon==std::string::npos ? ls : trim(ls.substr(0,colon));
  std::string value = colon==std::string::npos ? "" : trim(ls.substr(colon+1));
  if(feature=="max-width"){ c.kind=MediaCondition::MaxWidth; Length l; parse_length(value,l); c.value=l.resolve(0); if(l.is_percent) c.value = l.percent/100.f*1280; }
  else if(feature=="min-width"){ c.kind=MediaCondition::MinWidth; Length l; parse_length(value,l); c.value=l.is_percent?l.percent/100.f*1280:l.px; }
  else if(feature=="max-height"){ c.kind=MediaCondition::MaxHeight; Length l; parse_length(value,l); c.value=l.is_percent?l.percent/100.f*800:l.px; }
  else if(feature=="min-height"){ c.kind=MediaCondition::MinHeight; Length l; parse_length(value,l); c.value=l.is_percent?l.percent/100.f*800:l.px; }
  else if(feature=="orientation"){ c.kind = value=="landscape"?MediaCondition::OrientationLandscape:MediaCondition::OrientationPortrait; }
  else if(feature=="prefers-color-scheme"){ c.kind = value=="dark"?MediaCondition::ColorSchemeDark:MediaCondition::ColorSchemeLight; }
  else if(feature=="width"){ c.kind=MediaCondition::Width; Length l; parse_length(value,l); c.value=l.px; }
  else c.kind = MediaCondition::Always;
  return c;
}

static void parse_rule_list(std::string_view text, Stylesheet& sheet, const std::string& base){
  CssLexer lx(text);
  static int global_order = 0;
  for(;;){
    lx.skip_ws_and_comments();
    if(lx.eof()) break;
    auto t = lx.peek();
    if(t.type == CT::AtKeyword){
      auto kw = lx.next();
      std::string name = to_lower(kw.value);
      if(name=="media"){
        // leer prelude hasta {
        std::string prelude;
        while(!lx.eof() && lx.cur()!='{'){ prelude.push_back(lx.cur()); lx.pos++; }
        std::string block = read_block_raw(lx);
        MediaCondition cond = parse_media_condition(prelude);
        Stylesheet sub;
        sub.base_url = base;
        parse_rule_list(block, sub, base);
        sheet.media_blocks.push_back({cond, std::move(sub)});
      } else if(name=="import"){
        // prelude hasta ; — el engine lo resuelve (href en declaration)
        std::string prelude;
        while(!lx.eof() && lx.cur()!=';' && lx.cur()!='{'){ prelude.push_back(lx.cur()); lx.pos++; }
        if(!lx.eof() && lx.cur()==';') lx.pos++;
        StyleRule r;
        r.selectors.resize(1);
        // guardamos como regla especial via media_blocks no; usamos una convención:
        Declaration d; d.property="@import"; d.value = trim(prelude);
        // almacenamos en una hoja "import" — simplificado: ignoramos aquí, el engine recoge imports por separado
        (void)d; (void)r;
      } else if(name=="charset" || name=="namespace" || name=="supports" || name=="keyframes" ||
                name=="font-face" || name=="page" || name=="counter-style" || name=="property"){
        // skip prelude + bloque o ;
        while(!lx.eof() && lx.cur()!='{' && lx.cur()!=';'){ lx.pos++; }
        if(!lx.eof() && lx.cur()=='{') read_block_raw(lx);
        else if(!lx.eof() && lx.cur()==';') lx.pos++;
      } else {
        while(!lx.eof() && lx.cur()!='{' && lx.cur()!=';'){ lx.pos++; }
        if(!lx.eof() && lx.cur()=='{') read_block_raw(lx);
        else if(!lx.eof() && lx.cur()==';') lx.pos++;
      }
      continue;
    }
    if(t.type == CT::RBrace){ lx.next(); continue; }
    // regla normal: selectores { decls }
    std::string sel_text;
    while(!lx.eof() && lx.cur()!='{'){ sel_text.push_back(lx.cur()); lx.pos++; }
    if(lx.eof()) break;
    lx.pos++; // '{'
    // leer declaraciones balanceadas
    std::string decl_text; int depth=1;
    while(!lx.eof() && depth>0){
      char c = lx.cur();
      if(c=='{') depth++;
      if(c=='}'){ depth--; if(depth==0){ lx.pos++; break; } }
      decl_text.push_back(c); lx.pos++;
    }
    sel_text = trim(sel_text);
    if(sel_text.empty()) continue;

    StyleRule rule;
    // separar selectores por coma (respetando paréntesis/corchetes)
    {
      int d=0; std::string cur;
      for(char c : sel_text){
        if(c=='('||c=='[') d++;
        if(c==')'||c==']') d--;
        if(c==',' && d==0){
          auto s = trim(cur); if(!s.empty()){
            Selector sel;
            if(parse_selector_text(s, sel)){
              sel.order = global_order++;
              sel.compute_specificity();
              rule.selectors.push_back(std::move(sel));
            }
          }
          cur.clear();
        } else cur.push_back(c);
      }
      auto s = trim(cur);
      if(!s.empty()){
        Selector sel;
        if(parse_selector_text(s, sel)){
          sel.order = global_order++;
          sel.compute_specificity();
          rule.selectors.push_back(std::move(sel));
        }
      }
    }
    if(rule.selectors.empty()) continue;

    // declaraciones
    {
      CssLexer dl(decl_text);
      for(;;){
        dl.skip_ws_and_comments();
        if(dl.eof()) break;
        auto nt = dl.next();
        if(nt.type != CT::Ident) { // skip hasta ;
          while(!dl.eof() && dl.cur()!=';') dl.pos++;
          if(!dl.eof()) dl.pos++;
          continue;
        }
        std::string prop = to_lower(nt.value);
        dl.skip_ws_and_comments();
        if(dl.eof() || dl.cur()!=':'){
          while(!dl.eof() && dl.cur()!=';') dl.pos++;
          if(!dl.eof()) dl.pos++;
          continue;
        }
        dl.pos++; // ':'
        std::string val = read_value_raw(dl);
        bool imp = false;
        // !important
        auto pos = val.rfind("!important");
        if(pos != std::string::npos){
          std::string tail = trim(val.substr(pos));
          if(tail=="!important" || tail=="! important"){ imp = true; val = trim(val.substr(0,pos)); }
        }
        // quitar ! important con espacios
        if(!imp){
          auto p2 = val.find('!');
          if(p2 != std::string::npos){
            std::string tail = to_lower(trim(val.substr(p2+1)));
            if(tail=="important"){ imp=true; val=trim(val.substr(0,p2)); }
          }
        }
        if(!prop.empty() && !val.empty())
          rule.declarations.push_back({prop, val, imp});
      }
    }
    if(!rule.declarations.empty())
      sheet.rules.push_back(std::move(rule));
  }
}

Stylesheet parse_css(std::string_view text, const std::string& base_url){
  Stylesheet sheet;
  sheet.base_url = base_url;
  parse_rule_list(text, sheet, base_url);
  return sheet;
}

// ======================== estilos computados ========================
bool Style::inherited_property(const std::string& prop) const {
  static const char* INH[] = {
    "color","font-family","font-size","font-weight","font-style","line-height",
    "text-align","text-decoration","white-space","letter-spacing","visibility",
    "cursor","list-style-type","list-style-position","text-indent","word-spacing",
    "direction","quotes","border-collapse","empty-cells","caption-side",
    "font-variant","font-stretch","tab-size","hung-punctuation","text-transform",
    nullptr
  };
  for(int i=0; INH[i]; i++) if(prop==INH[i]) return true;
  return false;
}

// separa valores por espacio respetando paréntesis y strings
static std::vector<std::string> split_values(const std::string& s){
  std::vector<std::string> out;
  int d=0; std::string cur; char in_str=0;
  for(char c : s){
    if(in_str){ cur.push_back(c); if(c==in_str) in_str=0; continue; }
    if(c=='"'||c=='\''){ in_str=c; cur.push_back(c); continue; }
    if(c=='(') d++;
    if(c==')') d--;
    if(d==0 && is_ascii_space(c)){
      if(!cur.empty()){ out.push_back(cur); cur.clear(); }
    } else cur.push_back(c);
  }
  if(!cur.empty()) out.push_back(cur);
  return out;
}

static std::vector<std::string> parse_font_family(const std::string& v){
  std::vector<std::string> out;
  std::string cur; char in_str=0;
  for(size_t i=0;i<v.size();i++){
    char c = v[i];
    if(in_str){
      if(c==in_str){ out.push_back(cur); cur.clear(); in_str=0; }
      else cur.push_back(c);
      continue;
    }
    if(c=='"'||c=='\''){ in_str=c; continue; }
    if(c==','){
      auto t = trim(cur);
      if(!t.empty()) out.push_back(t);
      cur.clear();
      continue;
    }
    cur.push_back(c);
  }
  auto t = trim(cur);
  if(!t.empty()) out.push_back(t);
  return out;
}

static void apply_declaration(Style& st, const std::string& prop, const std::string& raw_val,
                              const Style* parent, float viewport_w, float viewport_h){
  std::string val = trim(raw_val);
  if(val.empty()) return;

  auto first = split_values(val);
  std::string v1 = first.empty() ? "" : first[0];
  std::string lv1 = to_lower(v1);

  // helpers de longitud con contexto em
  auto L = [&](std::string_view s)->Length{
    Length l;
    if(!parse_length(s, l)) return Length::auto_();
    if(!l.is_percent && !l.is_auto){
      // si la unidad era em/parse_length dejó px como valor raw; resolvemos contra font-size
      // detectamos sufijo em/rem en el string original
      std::string ss(s);
      std::string low = to_lower(trim(ss));
      if(ends_with(low,"em")){
        double d=0; std::string num = low.substr(0, low.size()-2);
        if(parse_double(num,d)) l.px = (float)d * st.font_size;
      } else if(ends_with(low,"rem")){
        double d=0; std::string num = low.substr(0, low.size()-3);
        if(parse_double(num,d)) l.px = (float)d * 16.f;
      }
    }
    return l;
  };

  if(prop=="display"){
    if(lv1=="none") st.display=Display::None;
    else if(lv1=="block") st.display=Display::Block;
    else if(lv1=="inline") st.display=Display::Inline;
    else if(lv1=="inline-block") st.display=Display::InlineBlock;
    else if(lv1=="flex"||lv1=="inline-flex") st.display=Display::Flex;
    else if(lv1=="table") st.display=Display::Table;
    else if(lv1=="table-row") st.display=Display::TableRow;
    else if(lv1=="table-cell") st.display=Display::TableCell;
    else if(lv1=="list-item") st.display=Display::ListItem;
    else if(lv1=="none") st.display=Display::None;
    else if(lv1=="flow-root") st.display=Display::FlowRoot;
    else if(lv1=="inline"||lv1.find("inline")!=std::string::npos) st.display=Display::Inline;
    return;
  }
  if(prop=="position"){
    if(lv1=="static") st.position=Position::Static;
    else if(lv1=="relative") st.position=Position::Relative;
    else if(lv1=="absolute") st.position=Position::Absolute;
    else if(lv1=="fixed") st.position=Position::Fixed;
    else if(lv1=="sticky") st.position=Position::Sticky;
    return;
  }
  if(prop=="top"){ st.top=L(val); return; }
  if(prop=="right"){ st.right=L(val); return; }
  if(prop=="bottom"){ st.bottom=L(val); return; }
  if(prop=="left"){ st.left=L(val); return; }
  if(prop=="width"){ st.width=L(val); return; }
  if(prop=="height"){ st.height=L(val); return; }
  if(prop=="min-width"){ st.min_width=L(val); return; }
  if(prop=="max-width"){ st.max_width=L(val); return; }
  if(prop=="min-height"){ st.min_height=L(val); return; }
  if(prop=="max-height"){ st.max_height=L(val); return; }
  if(prop=="box-sizing"){
    st.box_sizing = lv1=="border-box"?BoxSizing::BorderBox:BoxSizing::ContentBox;
    return;
  }
  if(prop=="margin"){
    auto parts = split_values(val);
    auto set4=[&](std::vector<std::string>& p){
      if(p.size()==1){ st.margin[0]=st.margin[1]=st.margin[2]=st.margin[3]=L(p[0]); }
      else if(p.size()==2){ st.margin[0]=st.margin[2]=L(p[0]); st.margin[1]=st.margin[3]=L(p[1]); }
      else if(p.size()==3){ st.margin[0]=L(p[0]); st.margin[1]=st.margin[3]=L(p[1]); st.margin[2]=L(p[2]); }
      else if(p.size()>=4){ st.margin[0]=L(p[0]); st.margin[1]=L(p[1]); st.margin[2]=L(p[2]); st.margin[3]=L(p[3]); }
    };
    set4(parts);
    return;
  }
  if(prop=="margin-top"){ st.margin[0]=L(val); return; }
  if(prop=="margin-right"){ st.margin[1]=L(val); return; }
  if(prop=="margin-bottom"){ st.margin[2]=L(val); return; }
  if(prop=="margin-left"){ st.margin[3]=L(val); return; }
  if(prop=="padding"){
    auto parts = split_values(val);
    if(parts.size()==1){ st.padding[0]=st.padding[1]=st.padding[2]=st.padding[3]=L(parts[0]); }
    else if(parts.size()==2){ st.padding[0]=st.padding[2]=L(parts[0]); st.padding[1]=st.padding[3]=L(parts[1]); }
    else if(parts.size()==3){ st.padding[0]=L(parts[0]); st.padding[1]=st.padding[3]=L(parts[1]); st.padding[2]=L(parts[2]); }
    else if(parts.size()>=4){ st.padding[0]=L(parts[0]); st.padding[1]=L(parts[1]); st.padding[2]=L(parts[2]); st.padding[3]=L(parts[3]); }
    return;
  }
  if(prop=="padding-top"){ st.padding[0]=L(val); return; }
  if(prop=="padding-right"){ st.padding[1]=L(val); return; }
  if(prop=="padding-bottom"){ st.padding[2]=L(val); return; }
  if(prop=="padding-left"){ st.padding[3]=L(val); return; }
  if(prop=="border" || prop=="border-top" || prop=="border-right" || prop=="border-bottom" || prop=="border-left"){
    int side = 0;
    if(prop=="border-top") side=0;
    else if(prop=="border-right") side=1;
    else if(prop=="border-bottom") side=2;
    else if(prop=="border-left") side=3;
    auto parts = split_values(val);
    for(auto& p : parts){
      Length l;
      if(parse_length(p, l) && !l.is_auto && !l.is_percent && lv1!="none" && lv1!="solid" && lv1!="dashed" &&
         to_lower(p)!="none" && to_lower(p)!="solid" && to_lower(p)!="dashed" && to_lower(p)!="dotted" &&
         to_lower(p)!="double" && to_lower(p)!="groove" && to_lower(p)!="ridge" && to_lower(p)!="inset" &&
         to_lower(p)!="outset" && to_lower(p)!="hidden"){
        Color probe{};
        if(!parse_color(p, probe)){
          // es width
          Length lw; if(parse_length(p, lw)){
            if(ends_with(to_lower(p),"em")){
              double d=0; std::string num=to_lower(p); num=num.substr(0,num.size()-2);
              if(parse_double(num,d)) lw.px=(float)d*st.font_size;
            }
            if(prop=="border") { st.border_width[0]=st.border_width[1]=st.border_width[2]=st.border_width[3]=lw.px; }
            else st.border_width[side]=lw.px;
          }
        }
      }
      std::string pl = to_lower(p);
      if(pl=="none"||pl=="hidden"||pl=="solid"||pl=="dashed"||pl=="dotted"||pl=="double"||
         pl=="groove"||pl=="ridge"||pl=="inset"||pl=="outset"){
        BorderStyle bs = BorderStyle::Solid;
        if(pl=="none"||pl=="hidden") bs=BorderStyle::None;
        else if(pl=="dashed") bs=BorderStyle::Dashed;
        else if(pl=="dotted") bs=BorderStyle::Dotted;
        else if(pl=="double") bs=BorderStyle::Double;
        else if(pl=="groove") bs=BorderStyle::Groove;
        else if(pl=="ridge") bs=BorderStyle::Ridge;
        else if(pl=="inset") bs=BorderStyle::Inset;
        else if(pl=="outset") bs=BorderStyle::Outset;
        if(prop=="border"){ st.border_style[0]=st.border_style[1]=st.border_style[2]=st.border_style[3]=bs; }
        else st.border_style[side]=bs;
        continue;
      }
      Color c;
      if(parse_color(p, c)){
        if(prop=="border"){ st.border_color[0]=st.border_color[1]=st.border_color[2]=st.border_color[3]=c; }
        else st.border_color[side]=c;
      }
    }
    // si solo se dio width sin style, mantener solid implícito si había width
    return;
  }
  if(starts_with(prop, "border-")){
    auto rest = prop.substr(7);
    if(rest=="width"){ if(parse_length(val, *(Length*)nullptr)){ Length l; parse_length(val,l); st.border_width[0]=st.border_width[1]=st.border_width[2]=st.border_width[3]=l.px; } return; }
    if(rest=="style"){
      BorderStyle bs=BorderStyle::Solid;
      if(lv1=="none"||lv1=="hidden") bs=BorderStyle::None;
      else if(lv1=="dashed") bs=BorderStyle::Dashed;
      else if(lv1=="dotted") bs=BorderStyle::Dotted;
      else if(lv1=="double") bs=BorderStyle::Double;
      st.border_style[0]=st.border_style[1]=st.border_style[2]=st.border_style[3]=bs;
      return;
    }
    if(rest=="color"){ Color c; if(parse_color(val,c)){ st.border_color[0]=st.border_color[1]=st.border_color[2]=st.border_color[3]=c; } return; }
    // border-top-width etc.
    static const char* sides[] = {"top","right","bottom","left"};
    for(int i=0;i<4;i++){
      std::string sp = std::string("border-")+sides[i];
      if(prop == sp+"-width"){ Length l; if(parse_length(val,l)) st.border_width[i]=l.px; return; }
      if(prop == sp+"-style"){
        BorderStyle bs=BorderStyle::Solid;
        if(lv1=="none"||lv1=="hidden") bs=BorderStyle::None;
        else if(lv1=="dashed") bs=BorderStyle::Dashed;
        else if(lv1=="dotted") bs=BorderStyle::Dotted;
        st.border_style[i]=bs; return;
      }
      if(prop == sp+"-color"){ Color c; if(parse_color(val,c)) st.border_color[i]=c; return; }
    }
    // border-radius
    if(rest=="radius"){
      Length l; if(parse_length(val,l)){
        st.border_radius[0]=st.border_radius[1]=st.border_radius[2]=st.border_radius[3]=l;
      }
      return;
    }
    return;
  }
  if(prop=="border-radius"){
    auto parts = split_values(val);
    for(size_t i=0;i<parts.size() && i<4;i++){
      Length l; if(parse_length(parts[i], l)) st.border_radius[i]=l;
    }
    if(parts.size()==1){ for(int i=1;i<4;i++) st.border_radius[i]=st.border_radius[0]; }
    return;
  }
  if(prop=="background" || prop=="background-color"){
    // puede contener color e image
    auto parts = split_values(val);
    for(auto& p : parts){
      std::string pl = to_lower(p);
      if(pl=="none") continue;
      if(starts_with(pl,"url(")){
        std::string u = p;
        size_t o = u.find('('); size_t c = u.rfind(')');
        if(o!=std::string::npos && c!=std::string::npos && c>o){
          u = u.substr(o+1, c-o-1);
          if(!u.empty() && (u.front()=='"'||u.front()=='\'')) u = u.substr(1, u.size()-2);
          st.background_image = u;
        }
        continue;
      }
      if(pl=="repeat"||pl=="no-repeat"||pl=="repeat-x"||pl=="repeat-y"){ st.background_repeat = pl!="no-repeat"; continue; }
      Color c;
      if(parse_color(p, c)){ st.background_color = c; continue; }
      Length l; if(parse_length(p, l) && !l.is_auto){ /* background-position por ahora ignorado */ }
    }
    return;
  }
  if(prop=="background-image"){
    if(starts_with(lv1,"url(")){
      std::string u = val;
      size_t o = u.find('('); size_t c = u.rfind(')');
      if(o!=std::string::npos && c!=std::string::npos && c>o){
        u = u.substr(o+1, c-o-1);
        if(!u.empty() && (u.front()=='"'||u.front()=='\'')) u = u.substr(1, u.size()-2);
        st.background_image = u;
      }
    }
    return;
  }
  if(prop=="opacity"){
    double d; if(parse_double(val,d)) st.opacity = (float)std::clamp(d,0.0,1.0);
    return;
  }
  if(prop=="color"){ Color c; if(parse_color(val,c)) st.color=c; return; }
  if(prop=="font-family"){ st.font_family = parse_font_family(val); return; }
  if(prop=="font-size"){
    Length l;
    std::string low = to_lower(val);
    if(ends_with(low,"em") || ends_with(low,"rem") || ends_with(low,"%")){
      double d=0; std::string num;
      if(ends_with(low,"%")){ num = low.substr(0,low.size()-1); if(parse_double(num,d)) st.font_size = (float)(d/100.0 * (parent?parent->font_size:16.0)); }
      else if(ends_with(low,"rem")){ num = low.substr(0,low.size()-3); if(parse_double(num,d)) st.font_size = (float)d*16.f; }
      else { num = low.substr(0,low.size()-2); if(parse_double(num,d)) st.font_size = (float)d * (parent?parent->font_size:16.0); }
    } else if(parse_length(val, l)){
      st.font_size = l.px;
      // keywords
    } else {
      // keywords de tamaño
      static const std::pair<const char*,float> kw[] = {
        {"xx-small",9},{"x-small",10},{"small",13},{"medium",16},{"large",18},
        {"x-large",24},{"xx-large",32},{"smaller",0.85f},{"larger",1.2f},{nullptr,0}
      };
      for(int i=0;kw[i].first;i++){
        if(lv1==kw[i].first){
          if(lv1=="smaller") st.font_size = (parent?parent->font_size:16.f)*0.85f;
          else if(lv1=="larger") st.font_size = (parent?parent->font_size:16.f)*1.2f;
          else st.font_size = kw[i].second;
          break;
        }
      }
    }
    if(st.font_size <= 0) st.font_size = 16.f;
    return;
  }
  if(prop=="font-weight"){
    if(lv1=="bold"||lv1=="bolder") st.font_weight = 700;
    else if(lv1=="normal"||lv1=="lighter") st.font_weight = 400;
    else { long w; if(parse_int(val, w)) st.font_weight = (int)std::clamp(w,1L,1000L); }
    return;
  }
  if(prop=="font-style"){ st.font_style = lv1=="italic"||lv1=="oblique"?FontStyle::Italic:FontStyle::Normal; return; }
  if(prop=="line-height"){
    if(lv1=="normal"){ st.line_height_normal = true; return; }
    st.line_height_normal = false;
    if(ends_with(to_lower(val),"%")){
      double d; std::string num = val.substr(0,val.size()-1);
      if(parse_double(num,d)) st.line_height = (float)(d/100.0 * st.font_size);
    } else {
      Length l;
      if(parse_length(val,l)) st.line_height = l.px;
      else { double d; if(parse_double(val,d)) st.line_height = (float)d * st.font_size; } // unitless
    }
    if(st.line_height<=0) st.line_height = st.font_size*1.2f;
    return;
  }
  if(prop=="text-align"){
    if(lv1=="center") st.text_align=TextAlign::Center;
    else if(lv1=="right"||lv1=="end") st.text_align=TextAlign::Right;
    else if(lv1=="justify") st.text_align=TextAlign::Justify;
    else st.text_align=TextAlign::Left;
    return;
  }
  if(prop=="text-decoration"){
    if(lv1=="none") st.text_decoration=TextDecoration::None;
    else if(lv1=="underline") st.text_decoration=TextDecoration::Underline;
    else if(lv1=="overline") st.text_decoration=TextDecoration::Overline;
    else if(lv1=="line-through") st.text_decoration=TextDecoration::LineThrough;
    return;
  }
  if(prop=="white-space"){
    if(lv1=="nowrap") st.white_space=WhiteSpace::Nowrap;
    else if(lv1=="pre") st.white_space=WhiteSpace::Pre;
    else if(lv1=="pre-wrap"||lv1=="pre-line") st.white_space=WhiteSpace::PreWrap;
    else st.white_space=WhiteSpace::Normal;
    return;
  }
  if(prop=="overflow" || prop=="overflow-x" || prop=="overflow-y"){
    Overflow o = Overflow::Visible;
    if(lv1=="hidden") o=Overflow::Hidden;
    else if(lv1=="auto") o=Overflow::Auto;
    else if(lv1=="scroll") o=Overflow::Scroll;
    else if(lv1=="clip") o=Overflow::Hidden;
    if(prop=="overflow"){ st.overflow_x=st.overflow_y=o; }
    else if(prop=="overflow-x") st.overflow_x=o;
    else st.overflow_y=o;
    return;
  }
  if(prop=="visibility"){ st.visible = lv1!="hidden" && lv1!="collapse"; return; }
  if(prop=="flex-direction"){
    if(lv1=="row") st.flex_direction=FlexDirection::Row;
    else if(lv1=="row-reverse") st.flex_direction=FlexDirection::RowReverse;
    else if(lv1=="column") st.flex_direction=FlexDirection::Column;
    else if(lv1=="column-reverse") st.flex_direction=FlexDirection::ColumnReverse;
    return;
  }
  if(prop=="justify-content"){
    if(lv1=="flex-start"||lv1=="start"||lv1=="left") st.justify_content=JustifyContent::FlexStart;
    else if(lv1=="flex-end"||lv1=="end"||lv1=="right") st.justify_content=JustifyContent::FlexEnd;
    else if(lv1=="center") st.justify_content=JustifyContent::Center;
    else if(lv1=="space-between") st.justify_content=JustifyContent::SpaceBetween;
    else if(lv1=="space-around") st.justify_content=JustifyContent::SpaceAround;
    else if(lv1=="space-evenly") st.justify_content=JustifyContent::SpaceEvenly;
    return;
  }
  if(prop=="align-items" || prop=="align-self"){
    AlignItems a = AlignItems::Stretch;
    if(lv1=="flex-start"||lv1=="start"||lv1=="top") a=AlignItems::FlexStart;
    else if(lv1=="flex-end"||lv1=="end"||lv1=="bottom") a=AlignItems::FlexEnd;
    else if(lv1=="center") a=AlignItems::Center;
    else if(lv1=="baseline") a=AlignItems::Baseline;
    else if(lv1=="stretch") a=AlignItems::Stretch;
    if(prop=="align-items") st.align_items=a; // align-self se resuelve en layout vía is_flex_item
    return;
  }
  if(prop=="flex-grow"){ double d; if(parse_double(val,d)) st.flex_grow=(float)std::max(0.0,d); return; }
  if(prop=="flex-shrink"){ double d; if(parse_double(val,d)) st.flex_shrink=(float)std::max(0.0,d); return; }
  if(prop=="flex-basis"){ st.flex_basis=L(val); return; }
  if(prop=="flex"){
    // shorthand: grow shrink basis
    auto parts = split_values(val);
    for(auto& p : parts){
      double d;
      if(parse_double(p,d)){
        if(p.find('.')!=std::string::npos || p.find('%')!=std::string::npos){ st.flex_basis = L(p); }
        else st.flex_grow = (float)d;
      } else if(p=="auto"){ st.flex_basis=Length::auto_(); }
      else if(p=="none"){ st.flex_grow=0; st.flex_shrink=0; st.flex_basis=Length::auto_(); }
      else { Length l; if(parse_length(p,l)) st.flex_basis=l; }
    }
    // si solo grow dado
    if(parts.size()==1){ double d; if(parse_double(parts[0],d) && parts[0].find('.')==std::string::npos){ st.flex_grow=(float)d; st.flex_shrink=1; } }
    return;
  }
  if(prop=="gap" || prop=="row-gap" || prop=="column-gap"){
    Length l; if(parse_length(val,l)) st.gap=l.px;
    return;
  }
  if(prop=="order"){ double d; if(parse_double(val,d)) st.order=(float)d; return; }
  if(prop=="list-style-type"){
    if(lv1=="disc") st.list_style_type=ListStyleType::Disc;
    else if(lv1=="circle") st.list_style_type=ListStyleType::Circle;
    else if(lv1=="square") st.list_style_type=ListStyleType::Square;
    else if(lv1=="decimal") st.list_style_type=ListStyleType::Decimal;
    else if(lv1=="none") st.list_style_type=ListStyleType::None;
    else st.list_style_type=ListStyleType::Disc;
    return;
  }
  if(prop=="list-style-position"){ st.list_style_inside = lv1=="inside"; return; }
  if(prop=="vertical-align"){
    if(lv1=="top") st.vertical_align=VerticalAlign::Top;
    else if(lv1=="middle") st.vertical_align=VerticalAlign::Middle;
    else if(lv1=="bottom") st.vertical_align=VerticalAlign::Bottom;
    else if(lv1=="text-top") st.vertical_align=VerticalAlign::TextTop;
    else if(lv1=="text-bottom") st.vertical_align=VerticalAlign::TextBottom;
    else if(lv1=="sub") st.vertical_align=VerticalAlign::Sub;
    else if(lv1=="super") st.vertical_align=VerticalAlign::Super;
    else st.vertical_align=VerticalAlign::Baseline;
    return;
  }
  if(prop=="letter-spacing"){
    if(lv1=="normal"){ st.letter_spacing=0; return; }
    Length l; if(parse_length(val,l)) st.letter_spacing=l.px;
    return;
  }
  if(prop=="cursor"){ /* no afecta layout */ return; }
  if(prop=="float" || prop=="clear"){ /* floats: soporte básico futuro */ return; }
  // propiedades no soportadas se ignoran silenciosamente
  (void)viewport_w; (void)viewport_h;
}

static void sort_selectors(std::vector<const Selector*>& out){
  std::stable_sort(out.begin(), out.end(), [](const Selector* a, const Selector* b){
    if(a->important != b->important) return !a->important; // !important primero? no: cascada —
    // orden: por specificity, luego order
    if(a->specificity_a != b->specificity_a) return a->specificity_a < b->specificity_a;
    if(a->specificity_b != b->specificity_b) return a->specificity_b < b->specificity_b;
    if(a->specificity_c != b->specificity_c) return a->specificity_c < b->specificity_c;
    return a->order < b->order;
  });
}

Style compute_style(const ComputedInput& in, ElementRef* self_ptr){
  Style st;
  // 1. heredar del padre
  if(in.parent_style){
    const Style& p = *in.parent_style;
    st.color = p.color;
    st.font_family = p.font_family;
    st.font_size = p.font_size;
    st.font_weight = p.font_weight;
    st.font_style = p.font_style;
    st.line_height = p.line_height;
    st.line_height_normal = p.line_height_normal;
    st.text_align = p.text_align;
    st.text_decoration = p.text_decoration;
    st.white_space = p.white_space;
    st.letter_spacing = p.letter_spacing;
    st.list_style_type = p.list_style_type;
    st.list_style_inside = p.list_style_inside;
    st.visible = p.visible;
  }

  // 2. valores iniciales si es raíz
  if(in.is_root || !in.parent_style){
    st.font_family = {"DejaVu Sans", "Arial", "Helvetica", "sans-serif"};
    st.font_size = 16;
    st.font_weight = 400;
    st.line_height_normal = true;
    st.color = Color{0,0,0,255};
    // transparente: el blanco por defecto lo pinta el viewport. Si el root
    // fuera blanco opaco, nunca se propagaría el fondo de <body>.
    st.background_color = Color{0,0,0,0};
  }

  // 3. recolectar reglas matching
  struct Matched { const Selector* sel; const Declaration* decl; };
  std::vector<Matched> matched;

  // usar el ElementRef enlazado si se dio; si no, uno aislado
  ElementRef isolated;
  if(!self_ptr){
    isolated.tag = in.tag;
    isolated.id = in.id;
    isolated.classes = in.classes;
    isolated.attributes = in.attributes;
    isolated.index_in_parent = in.nth_child_index;
    isolated.is_root = in.is_root;
    isolated.hover = in.hover;
    isolated.link = in.link;
    isolated.visited = in.visited;
    self_ptr = &isolated;
  }
  ElementRef& el = *self_ptr;

  if(in.sheet){
    std::function<void(const Stylesheet&, float, float)> collect =
    [&](const Stylesheet& sh, float vw, float vh){
      for(auto& rule : sh.rules){
        for(auto& sel : rule.selectors){
          if(sel.matches(el)){
            for(auto& d : rule.declarations)
              matched.push_back({&sel, &d});
          }
        }
      }
      for(auto& [cond, sub] : sh.media_blocks){
        if(media_matches(cond, vw, vh)) collect(sub, vw, vh);
      }
    };
    collect(*in.sheet, in.viewport_w, in.viewport_h);
  }

  // 4. inline style — especificidad máxima de autor
  std::vector<Declaration> inline_decls;
  if(!in.inline_style.empty()){
    CssLexer lx(in.inline_style);
    for(;;){
      lx.skip_ws_and_comments();
      if(lx.eof()) break;
      auto nt = lx.next();
      if(nt.type != CT::Ident){ while(!lx.eof()&&lx.cur()!=';')lx.pos++; if(!lx.eof())lx.pos++; continue; }
      std::string prop = to_lower(nt.value);
      lx.skip_ws_and_comments();
      if(lx.eof()||lx.cur()!=':'){ while(!lx.eof()&&lx.cur()!=';')lx.pos++; if(!lx.eof())lx.pos++; continue; }
      lx.pos++;
      std::string val = read_value_raw(lx);
      bool imp = val.find("!important")!=std::string::npos || to_lower(val).find("! important")!=std::string::npos;
      auto p2 = val.find('!');
      if(p2!=std::string::npos){ val = trim(val.substr(0,p2)); imp=true; }
      if(!prop.empty()&&!val.empty()) inline_decls.push_back({prop,val,imp});
    }
  }

  // 5. ordenar: no-important primero (menor→mayor), luego important
  std::vector<const Selector*> sels;
  for(auto& m : matched) sels.push_back(m.sel);
  std::sort(sels.begin(), sels.end(), [](const Selector* a, const Selector* b){
    if(a->important != b->important) return !a->important;
    if(a->specificity_a != b->specificity_a) return a->specificity_a < b->specificity_a;
    if(a->specificity_b != b->specificity_b) return a->specificity_b < b->specificity_b;
    if(a->specificity_c != b->specificity_c) return a->specificity_c < b->specificity_c;
    return a->order < b->order;
  });

  // aplicar en orden: para cada selector, sus declaraciones — necesitamos orden estable por sel
  // reaplicar matched ordenado
  std::stable_sort(matched.begin(), matched.end(), [&](const Matched& a, const Matched& b){
    auto rank = [&](const Selector* s, bool imp){
      // key compuesto
      return 0;
    };
    (void)rank;
    if(a.sel->important != b.sel->important) return !a.sel->important;
    if(a.sel->specificity_a != b.sel->specificity_a) return a.sel->specificity_a < b.sel->specificity_a;
    if(a.sel->specificity_b != b.sel->specificity_b) return a.sel->specificity_b < b.sel->specificity_b;
    if(a.sel->specificity_c != b.sel->specificity_c) return a.sel->specificity_c < b.sel->specificity_c;
    return a.sel->order < b.sel->order;
  });

  auto is_font_prop = [](const std::string& p){
    return p=="font-size"||p=="font-family"||p=="font-weight"||p=="font-style"||
           p=="line-height"||p=="font";
  };
  // pass 1: fuentes primero (em/rel dependen de font-size)
  for(auto& m : matched){
    if(m.decl->important) continue;
    if(is_font_prop(m.decl->property))
      apply_declaration(st, m.decl->property, m.decl->value, in.parent_style, in.viewport_w, in.viewport_h);
  }
  for(auto& m : matched){
    if(m.decl->important) continue;
    if(!is_font_prop(m.decl->property))
      apply_declaration(st, m.decl->property, m.decl->value, in.parent_style, in.viewport_w, in.viewport_h);
  }
  // inline (sin important primero)
  for(auto& d : inline_decls){
    if(d.important) continue;
    apply_declaration(st, d.property, d.value, in.parent_style, in.viewport_w, in.viewport_h);
    st.inline_style = true;
  }
  // importantes
  for(auto& m : matched){
    if(!m.decl->important) continue;
    apply_declaration(st, m.decl->property, m.decl->value, in.parent_style, in.viewport_w, in.viewport_h);
  }
  for(auto& d : inline_decls){
    if(!d.important) continue;
    apply_declaration(st, d.property, d.value, in.parent_style, in.viewport_w, in.viewport_h);
    st.inline_style = true;
  }

  // display:inline + position absolute → block (per spec)
  if(st.position==Position::Absolute || st.position==Position::Fixed){
    if(st.display==Display::Inline) st.display=Display::Block;
  }
  return st;
}

} // namespace jp
