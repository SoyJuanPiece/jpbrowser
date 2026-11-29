// font.cpp — parser TrueType + rasterizador de glifos desde cero
#include "font.hpp"
#include "util.hpp"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>

namespace jp {

namespace fs = std::filesystem;

// ---------- lectores de bytes big-endian ----------
static inline uint16_t rd16(const uint8_t* p){ return (uint16_t)((p[0]<<8)|p[1]); }
static inline int16_t  rds16(const uint8_t* p){ return (int16_t)rd16(p); }
static inline uint32_t rd32(const uint8_t* p){ return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3]; }

struct Font::Impl {
  std::vector<uint8_t> data;
  std::string path;
  std::string family_name;
  std::string subfamily;      // name id 2 ("Regular","Bold","Bold Italic"...)
  bool cff = false;
  int ttc_index = 0;
  int weight_class = 400;     // OS/2 usWeightClass (100..900)
  bool italic_face = false;   // OS/2 fsSelection bit0 o subfamilia

  // offsets de tablas
  uint32_t off_head=0, off_hhea=0, off_maxp=0, off_cmap=0, off_loca=0, off_glyf=0;
  uint32_t off_hmtx=0, off_name=0, off_os2=0, off_cff=0;
  uint32_t len_head=0, len_loca=0, len_glyf=0, len_cmap=0, len_hmtx=0, len_cff=0;

  uint16_t num_glyphs = 0;
  uint16_t num_hmetrics = 0;
  uint16_t units_per_em = 1000;
  int16_t ascender = 0, descender = 0, line_gap = 0;
  int16_t index_to_loc_format = 0;

  // cmap subtable (format 4 y/o 12)
  uint32_t cmap4_off = 0, cmap12_off = 0;

  // cache de glyphs rasterizados: key = (glyph<<10)|size_decis
  std::unordered_map<uint64_t, GlyphBitmap> glyph_cache;
  std::unordered_map<uint32_t, uint32_t> cp_cache;

  const uint8_t* p(uint32_t off) const { return data.data() + off; }
  bool has(uint32_t off, uint32_t n) const { return off + n <= data.size(); }
};

Font::~Font() = default;

static bool parse_tables(std::vector<uint8_t>& data, Font::Impl* im);

// ---------- metadatos sin cargar el archivo completo ----------
// Para arrancar basta saber familia/peso/estilo de cada TTF. Leer los ~400
// archivos de C:/Windows/Fonts enteros costaba segundos y cientos de MB; aquí
// solo se leen el directorio de tablas, 'name' y 'OS/2'.
struct NameRec { std::string family, subfamily; };

static void parse_name_table(const uint8_t* np, size_t n, NameRec& out){
  if(!np || n < 6) return;
  uint16_t count = rd16(np+2);
  uint16_t str_off = rd16(np+4);
  for(uint16_t i=0;i<count;i++){
    const uint8_t* r = np + 6 + (size_t)i*12;
    if((size_t)(r - np) + 12 > n) break;
    uint16_t platform = rd16(r);
    uint16_t encoding = rd16(r+2);
    uint16_t name_id = rd16(r+6);
    uint16_t len = rd16(r+8);
    uint16_t off = rd16(r+10);
    if(name_id != 1 && name_id != 2) continue; // familia / subfamilia
    if((size_t)str_off + off + len > n) continue;
    const uint8_t* sp = np + str_off + off;
    std::string name;
    if(platform == 3 && (encoding == 1 || encoding == 10)){
      // UTF-16BE
      for(uint16_t k=0;k+1<len;k+=2){
        uint16_t c = rd16(sp+k);
        if(c < 0x80) name.push_back((char)c);
        else if(c < 0x800){ name.push_back((char)(0xC0|(c>>6))); name.push_back((char)(0x80|(c&0x3F))); }
        else { name.push_back((char)(0xE0|(c>>12))); name.push_back((char)(0x80|((c>>6)&0x3F))); name.push_back((char)(0x80|(c&0x3F))); }
      }
    } else if(platform == 1){
      name.assign((const char*)sp, len);
    } else continue;
    if(name.empty()) continue;
    if(name_id == 1){ if(out.family.empty()) out.family = name; }
    else { if(out.subfamily.empty()) out.subfamily = name; }
  }
}

struct FontMeta {
  std::string family, subfamily;
  int weight = 400;
  bool italic = false;
};

static bool read_at(std::ifstream& f, uint32_t off, void* dst, size_t n){
  if(n == 0) return true;
  f.clear();
  f.seekg((std::streamoff)off, std::ios::beg);
  if(!f) return false;
  f.read((char*)dst, (std::streamsize)n);
  return (size_t)f.gcount() == n;
}

// Devuelve false si el archivo no sirve (CFF, corrupto, sin cmap…), igual
// que hacía parse_tables al cargarlo entero.
static bool read_meta(const std::string& path, int ttc_index, FontMeta& m){
  std::ifstream f(path, std::ios::binary);
  if(!f) return false;
  f.seekg(0, std::ios::end);
  std::streamoff end = f.tellg();
  if(end < 12) return false;
  uint64_t fsize = (uint64_t)end;

  uint8_t hdr[16]{};
  if(!read_at(f, 0, hdr, 12)) return false;
  uint32_t base = 0;
  if(rd32(hdr) == 0x74746366){ // 'ttcf'
    if(fsize < 16 || !read_at(f, 0, hdr, 16)) return false;
    uint32_t num = rd32(hdr+8);
    if((uint32_t)ttc_index >= num) return false;
    if(!read_at(f, 12 + (uint32_t)ttc_index*4, hdr, 4)) return false;
    base = rd32(hdr);
  }
  if((uint64_t)base + 12 > fsize) return false;

  uint8_t dh[12]{};
  if(!read_at(f, base, dh, 12)) return false;
  uint32_t scaler = rd32(dh);
  if(scaler != 0x00010000 && scaler != 0x4F54544F /*OTTO*/ && scaler != 0x74727565 /*true*/)
    return false;
  uint16_t num_tables = rd16(dh+4);
  if(!num_tables) return false;
  if((uint64_t)base + 12 + (uint64_t)num_tables*16 > fsize) return false;

  std::vector<uint8_t> dir((size_t)num_tables*16);
  if(!read_at(f, base + 12, dir.data(), dir.size())) return false;

  uint32_t name_off = 0, name_len = 0, os2_off = 0, os2_len = 0;
  bool cff = false, has_head = false, has_hhea = false, has_maxp = false, has_cmap = false;
  for(uint16_t i=0;i<num_tables;i++){
    const uint8_t* e = dir.data() + (size_t)i*16;
    uint32_t tag = rd32(e), off = rd32(e+8), len = rd32(e+12);
    if((uint64_t)off > fsize) continue;
    if((uint64_t)off + len > fsize) len = (uint32_t)(fsize - off);
    switch(tag){
      case 0x68656164: has_head = true; break;              // head
      case 0x68686561: has_hhea = true; break;              // hhea
      case 0x6D617870: has_maxp = true; break;              // maxp
      case 0x636D6170: has_cmap = true; break;              // cmap
      case 0x6E616D65: name_off = off; name_len = len; break; // name
      case 0x4F532F32: os2_off = off; os2_len = len; break;   // OS/2
      case 0x43464620: cff = true; break;                     // CFF
    }
  }
  if(!has_head || !has_hhea || !has_maxp || !has_cmap) return false;
  if(cff) return false; // sin soporte CFF aún

  if(name_off && name_len){
    std::vector<uint8_t> nb(std::min<uint32_t>(name_len, 256u*1024u));
    if(read_at(f, name_off, nb.data(), nb.size())){
      NameRec nr;
      parse_name_table(nb.data(), nb.size(), nr);
      m.family = nr.family;
      m.subfamily = nr.subfamily;
    }
  }

  if(os2_off && os2_len >= 8){
    uint8_t o[64]{};
    size_t want = std::min<size_t>(sizeof o, os2_len);
    if(read_at(f, os2_off, o, want)){
      uint16_t w = rd16(o+4);
      if(w >= 1 && w <= 1000) m.weight = w;
      if(want >= 64){
        uint16_t fs = rd16(o+62);
        m.italic = (fs & 0x1) != 0;
        if((fs & 0x20) && m.weight < 700) m.weight = 700;
      }
    }
  }

  std::string sub = to_lower(m.subfamily);
  if(sub.find("bold") != std::string::npos && m.weight < 700) m.weight = 700;
  if(sub.find("italic") != std::string::npos || sub.find("oblique") != std::string::npos)
    m.italic = true;

  if(m.family.empty()) m.family = fs::path(path).stem().string();
  return true;
}

std::shared_ptr<Font> Font::open_file(const std::string& path, int ttc_index){
  std::ifstream f(path, std::ios::binary);
  if(!f) return nullptr;
  std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if(data.size() < 12) return nullptr;

  auto font = std::shared_ptr<Font>(new Font());
  font->impl = std::make_unique<Impl>();
  font->impl->path = path;
  font->impl->ttc_index = ttc_index;

  // detectar TTC
  uint32_t tag = rd32(data.data());
  int offset = 0;
  if(tag == 0x74746366){ // 'ttcf'
    if(data.size() < 16) return nullptr;
    uint32_t num = rd32(data.data()+8);
    if((uint32_t)ttc_index >= num) return nullptr;
    offset = (int)rd32(data.data()+12 + ttc_index*4);
    if(offset < 0 || (size_t)offset+12 > data.size()) return nullptr;
  }
  // verificar scaler type
  uint32_t scaler = rd32(data.data()+offset);
  if(scaler != 0x00010000 && scaler != 0x4F54544F /*OTTO*/ && scaler != 0x74727565 /*true*/)
    return nullptr;
  font->impl->data = std::move(data);
  if(!parse_tables(font->impl->data, font->impl.get())) return nullptr;
  if(font->impl->family_name.empty()){
    // fallback: nombre del archivo
    fs::path p(path);
    font->impl->family_name = p.stem().string();
  }
  return font;
}

static bool parse_tables(std::vector<uint8_t>& data, Font::Impl* im){
  using I = Font::Impl;
  uint32_t base = 0;
  if(rd32(data.data()) == 0x74746366){
    base = (uint32_t)rd32(data.data()+12 + im->ttc_index*4);
  }
  if(base + 12 > data.size()) return false;
  uint16_t num_tables = rd16(data.data()+base+4);
  if(base + 12 + (uint32_t)num_tables*16 > data.size()) return false;

  for(uint16_t i=0;i<num_tables;i++){
    const uint8_t* e = data.data() + base + 12 + i*16;
    uint32_t tag = rd32(e);
    uint32_t off = rd32(e+8);
    uint32_t len = rd32(e+12);
    if(off > data.size()) continue;
    len = std::min<uint32_t>(len, (uint32_t)data.size() - off);
    switch(tag){
      case 0x68656164: im->off_head=off; im->len_head=len; break; // head
      case 0x68686561: im->off_hhea=off; break;                    // hhea
      case 0x6D617870: im->off_maxp=off; break;                    // maxp
      case 0x636D6170: im->off_cmap=off; im->len_cmap=len; break;  // cmap
      case 0x6C6F6361: im->off_loca=off; im->len_loca=len; break;  // loca
      case 0x676C7966: im->off_glyf=off; im->len_glyf=len; break;  // glyf
      case 0x686D7478: im->off_hmtx=off; im->len_hmtx=len; break;  // hmtx
      case 0x6E616D65: im->off_name=off; break;                    // name
      case 0x4F532F32: im->off_os2=off; break;                     // OS/2
      case 0x43464620: im->off_cff=off; im->len_cff=len; im->cff=true; break; // CFF
    }
  }
  if(!im->off_head || !im->off_hhea || !im->off_maxp) return false;

  // head
  if(im->len_head < 54) return false;
  im->units_per_em = rd16(data.data()+im->off_head+18);
  if(im->units_per_em == 0) im->units_per_em = 1000;
  im->index_to_loc_format = rds16(data.data()+im->off_head+50);

  // hhea
  im->ascender = rds16(data.data()+im->off_hhea+4);
  im->descender = rds16(data.data()+im->off_hhea+6);
  im->line_gap = rds16(data.data()+im->off_hhea+8);
  im->num_hmetrics = rd16(data.data()+im->off_hhea+34);

  // maxp
  im->num_glyphs = rd16(data.data()+im->off_maxp+4);
  if(im->num_glyphs == 0) return false;

  // name table → familia
  if(im->off_name && im->off_name+6 <= data.size()){
    NameRec nr;
    parse_name_table(data.data()+im->off_name, data.size()-im->off_name, nr);
    im->family_name = nr.family;
    im->subfamily = nr.subfamily;
  }

  // OS/2 → peso/estilo reales (fallback: nombre de subfamilia)
  if(im->off_os2 && im->off_os2 + 8 <= data.size()){
    uint16_t usWeightClass = rd16(data.data()+im->off_os2+4);
    if(usWeightClass >= 1 && usWeightClass <= 1000) im->weight_class = usWeightClass;
    if(im->off_os2 + 64 <= data.size()){
      uint16_t fsSelection = rd16(data.data()+im->off_os2+62);
      im->italic_face = (fsSelection & 0x1) != 0;
      if((fsSelection & 0x20) && im->weight_class < 700) im->weight_class = 700;
    }
  }
  {
    std::string sub = to_lower(im->subfamily);
    if(sub.find("bold") != std::string::npos && im->weight_class < 700)
      im->weight_class = 700;
    if(sub.find("italic") != std::string::npos || sub.find("oblique") != std::string::npos)
      im->italic_face = true;
  }

  // cmap: buscar subtable Unicode (3,10) formato 12 o (3,1) formato 4
  if(im->off_cmap && im->off_cmap+4 <= data.size()){
    const uint8_t* cp = data.data()+im->off_cmap;
    uint16_t n = rd16(cp+2);
    uint32_t best4=0, best12=0;
    for(uint16_t i=0;i<n;i++){
      const uint8_t* r = cp + 4 + i*8;
      if(r+8 > data.data()+data.size()) break;
      uint16_t plat = rd16(r), enc = rd16(r+2);
      uint32_t off = rd32(r+4);
      uint32_t abs_off = im->off_cmap + off;
      if(abs_off+2 > data.size()) continue;
      uint16_t fmt = rd16(data.data()+abs_off);
      if((plat==3 && (enc==1||enc==10)) || (plat==0)){
        if(fmt==4 && !best4) best4 = abs_off;
        if(fmt==12 && !best12) best12 = abs_off;
      }
    }
    im->cmap4_off = best4;
    im->cmap12_off = best12;
  }
  return im->off_cmap != 0 || im->cff; // CFF sin cmap aún no soportado
}

float Font::units_per_em() const { return impl->units_per_em; }
float Font::ascent() const { return impl->ascender; }
float Font::descent() const { return -impl->descender; } // descender suele ser negativo
float Font::line_gap() const { return impl->line_gap; }
const std::string& Font::family() const { return impl->family_name; }
const std::string& Font::path() const { return impl->path; }
bool Font::has_cff() const { return impl->cff; }

int Font::weight() const { return impl->weight_class; }
bool Font::is_bold() const { return impl->weight_class >= 600; }
bool Font::is_italic() const { return impl->italic_face; }

uint32_t Font::glyph_for_codepoint(uint32_t cp){
  auto it = impl->cp_cache.find(cp);
  if(it != impl->cp_cache.end()) return it->second;

  uint32_t gid = 0;
  if(impl->cmap12_off){
    const uint8_t* t = impl->p(impl->cmap12_off);
    uint32_t ngroups = rd32(t+12);
    for(uint32_t i=0;i<ngroups;i++){
      const uint8_t* g = t + 16 + i*12;
      if(!impl->has(impl->cmap12_off + 16 + i*12 + 12, 0)) break;
      uint32_t start = rd32(g), end = rd32(g+4), start_gid = rd32(g+8);
      if(cp >= start && cp <= end){ gid = start_gid + (cp - start); break; }
    }
  }
  if(!gid && impl->cmap4_off){
    const uint8_t* t = impl->p(impl->cmap4_off);
    uint16_t segX2 = rd16(t+6);
    const uint8_t* end_codes = t + 14;
    const uint8_t* start_codes = end_codes + segX2 + 2;
    const uint8_t* deltas = start_codes + segX2;
    const uint8_t* ranges = deltas + segX2;
    int nseg = segX2/2;
    if(cp > 0xFFFF) cp = 0xFFFD;
    for(int i=0;i<nseg;i++){
      uint16_t end = rd16(end_codes + i*2);
      if(cp <= end){
        uint16_t start = rd16(start_codes + i*2);
        if(cp >= start){
          int16_t delta = rds16(deltas + i*2);
          uint16_t range_off = rd16(ranges + i*2);
          if(range_off == 0){
            gid = (uint16_t)((int)cp + delta);
          } else {
            const uint8_t* gi = ranges + i*2 + range_off + (cp - start)*2;
            if(gi+1 < impl->data.data()+impl->data.size()){
              uint16_t g = rd16(gi);
              if(g) gid = (uint16_t)(g + delta);
            }
          }
          break;
        }
      }
    }
  }
  impl->cp_cache[cp] = gid;
  return gid;
}

float Font::advance(uint32_t glyph_id, float size){
  if(glyph_id >= impl->num_glyphs) glyph_id = 0;
  uint32_t off;
  if(glyph_id < impl->num_hmetrics){
    off = impl->off_hmtx + glyph_id*4;
  } else {
    off = impl->off_hmtx + (impl->num_hmetrics-1)*4;
  }
  if(!impl->has(off, 2)) return size * 0.5f;
  uint16_t adv = rd16(impl->p(off));
  return adv * size / impl->units_per_em;
}

// ---------- outline del glifo ----------
namespace {

struct Pt { float x,y; bool on; };

struct Outline {
  std::vector<std::vector<Pt>> contours;
  float minx=1e9f, miny=1e9f, maxx=-1e9f, maxy=-1e9f;
  void bbox(){
    minx=miny=1e9f; maxx=maxy=-1e9f;
    for(auto& c : contours) for(auto& p : c){
      minx=std::min(minx,p.x); maxx=std::max(maxx,p.x);
      miny=std::min(miny,p.y); maxy=std::max(maxy,p.y);
    }
  }
};

bool parse_glyph(const Font::Impl* im, uint32_t gid, Outline& out, int depth=0);

bool parse_glyph(const Font::Impl* im, uint32_t gid, Outline& out, int depth){
  if(depth > 5) return false;
  if(!im->off_glyf) return false;
  uint32_t start, end;
  if(im->index_to_loc_format == 0){
    if(!im->has(im->off_loca, (gid+1)*2)) return false;
    start = (uint32_t)rd16(im->p(im->off_loca + gid*2)) * 2;
    end   = (uint32_t)rd16(im->p(im->off_loca + (gid+1)*2)) * 2;
  } else {
    if(!im->has(im->off_loca, (gid+1)*4)) return false;
    start = rd32(im->p(im->off_loca + gid*4));
    end   = rd32(im->p(im->off_loca + (gid+1)*4));
  }
  if(end <= start) return true; // glifo vacío (espacio)
  uint32_t gaddr = im->off_glyf + start;
  if(!im->has(gaddr, 10)) return false;
  const uint8_t* g = im->p(gaddr);
  int16_t ncont = rds16(g);
  if(ncont < 0){
    // glifo compuesto
    uint16_t flags = 0, glyph_index = 0;
    size_t pos = 10;
    do {
      if(!im->has(gaddr + pos, 4)) return false;
      flags = rd16(g + pos);
      glyph_index = rd16(g + pos + 2);
      pos += 4;
      float dx=0, dy=0;
      if(flags & 1){ // ARG_1_AND_2_ARE_WORDS
        if(!im->has(gaddr+pos,4)) return false;
        dx = (float)rds16(g+pos); dy = (float)rds16(g+pos+2); pos += 4;
      } else {
        if(!im->has(gaddr+pos,2)) return false;
        dx = (float)(int8_t)g[pos]; dy = (float)(int8_t)g[pos+1]; pos += 2;
      }
      float a=1,b=0,c=0,d=1;
      if(flags & 8){ // WE_HAVE_A_SCALE
        if(!im->has(gaddr+pos,2)) return false;
        a = d = (float)rds16(g+pos)/16384.f; pos += 2;
      } else if(flags & 0x40){ // X_AND_Y_SCALE
        if(!im->has(gaddr+pos,4)) return false;
        a = (float)rds16(g+pos)/16384.f; d = (float)rds16(g+pos+2)/16384.f; pos += 4;
      } else if(flags & 0x80){ // TWO_BY_TWO
        if(!im->has(gaddr+pos,8)) return false;
        a = (float)rds16(g+pos)/16384.f; b = (float)rds16(g+pos+2)/16384.f;
        c = (float)rds16(g+pos+4)/16384.f; d = (float)rds16(g+pos+6)/16384.f; pos += 8;
      }
      Outline sub;
      if(parse_glyph(im, glyph_index, sub, depth+1)){
        for(auto& cont : sub.contours){
          std::vector<Pt> nc;
          nc.reserve(cont.size());
          for(auto& pt : cont){
            float x = pt.x*a + pt.y*c + dx;
            float y = pt.x*b + pt.y*d + dy;
            nc.push_back({x,y,pt.on});
          }
          out.contours.push_back(std::move(nc));
        }
      }
    } while(flags & 0x20); // MORE_COMPONENTS
    return true;
  }
  if(ncont == 0) return true;
  // glifo simple
  if(!im->has(gaddr, 10)) return false;
  uint16_t end_pts[256];
  uint32_t pos = 10;
  for(int i=0;i<ncont;i++){
    if(!im->has(gaddr+pos, 2)) return false;
    end_pts[i] = rd16(g+pos); pos += 2;
  }
  uint16_t npts = ncont>0 ? end_pts[ncont-1]+1 : 0;
  if(npts > 10000) return false;
  if(!im->has(gaddr+pos, 2)) return false;
  uint16_t ilen = rd16(g+pos); pos += 2;
  // instruction length
  pos += ilen;
  // flags
  std::vector<uint8_t> flags;
  flags.reserve(npts);
  while(flags.size() < npts){
    if(!im->has(gaddr+pos, 1)) return false;
    uint8_t f = g[pos++];
    flags.push_back(f);
    if(f & 8){ // repeat
      if(!im->has(gaddr+pos,1)) return false;
      uint8_t rep = g[pos++];
      for(uint8_t r=0;r<rep && flags.size()<npts;r++) flags.push_back(f);
    }
  }
  // coordenadas
  std::vector<float> xs(npts), ys(npts);
  int x=0;
  for(uint16_t i=0;i<npts;i++){
    uint8_t f = flags[i];
    if(f & 2){ // x short
      if(!im->has(gaddr+pos,1)) return false;
      uint8_t v = g[pos++];
      x += (f & 16) ? v : -(int)v;
    } else if(!(f & 16)){ // x es delta int16
      if(!im->has(gaddr+pos,2)) return false;
      x += rds16(g+pos); pos += 2;
    }
    xs[i] = (float)x;
  }
  int y=0;
  for(uint16_t i=0;i<npts;i++){
    uint8_t f = flags[i];
    if(f & 4){ // y short
      if(!im->has(gaddr+pos,1)) return false;
      uint8_t v = g[pos++];
      y += (f & 32) ? v : -(int)v;
    } else if(!(f & 32)){
      if(!im->has(gaddr+pos,2)) return false;
      y += rds16(g+pos); pos += 2;
    }
    ys[i] = (float)y;
  }
  // construir contornos
  uint16_t s = 0;
  for(int ci=0; ci<ncont; ci++){
    uint16_t e = end_pts[ci];
    if(e < s || e >= npts) break;
    std::vector<Pt> cont;
    for(uint16_t i=s;i<=e;i++)
      cont.push_back({xs[i], ys[i], (flags[i]&1)!=0});
    if(cont.size() >= 2) out.contours.push_back(std::move(cont));
    s = e+1;
  }
  return true;
}

// ---------- rasterización: scanline con covarianza acumulada (AA) ----------
// aplana curvas cuadráticas y rellena con regla de no-paridad por submuestra vertical

struct Edge { float x0,y0,x1,y1; };

void flatten(const Pt& p0, const Pt& p1, const Pt& p2, std::vector<Edge>& edges, int rec=0){
  // curva cuadrática: subdividir
  if(rec > 8){
    edges.push_back({p0.x,p0.y,p2.x,p2.y});
    return;
  }
  // aplanar por distancia al chord
  float dx = p2.x-p0.x, dy = p2.y-p0.y;
  float d = std::fabs((p1.x-p0.x)*dy - (p1.y-p0.y)*dx);
  float len2 = dx*dx+dy*dy;
  if(d*d < 0.1f*len2 || len2 < 0.01f){
    edges.push_back({p0.x,p0.y,p2.x,p2.y});
    return;
  }
  // punto medio de De Casteljau
  Pt m01{(p0.x+p1.x)*0.5f,(p0.y+p1.y)*0.5f,true};
  Pt m12{(p1.x+p2.x)*0.5f,(p1.y+p2.y)*0.5f,true};
  Pt m{(m01.x+m12.x)*0.5f,(m01.y+m12.y)*0.5f,true};
  flatten(p0,m01,m,edges,rec+1);
  flatten(m,m12,p2,edges,rec+1);
}

void rasterize_outline(const Outline& ol, int W, int H, float scale, float ox, float oy,
                       std::vector<uint8_t>& cover){
  // escala: x' = x*scale + ox ; y' = -y*scale + oy  (y invertido: TTF y arriba)
  std::vector<Edge> edges;
  for(auto& cont : ol.contours){
    if(cont.size() < 2) continue;
    // encontrar primer punto on-curve
    size_t n = cont.size();
    size_t first_on = n;
    for(size_t i=0;i<n;i++) if(cont[i].on){ first_on = i; break; }
    if(first_on == n){
      // todos off-curve: inventar puntos medios
      Pt prev{(cont[n-1].x+cont[0].x)*0.5f,(cont[n-1].y+cont[0].y)*0.5f,true};
      size_t i=0;
      Pt start = prev;
      for(; i<n; i++){
        Pt cur = cont[i];
        if(i+1<n){
          Pt nxt = cont[(i+1)%n];
          Pt mid{(cur.x+nxt.x)*0.5f,(cur.y+nxt.y)*0.5f,true};
          flatten(prev, cur, mid, edges);
          prev = mid;
        } else {
          flatten(prev, cur, start, edges);
        }
      }
      continue;
    }
    // rotar para empezar en un punto on-curve
    std::vector<Pt> c;
    for(size_t i=0;i<n;i++) c.push_back(cont[(first_on+i)%n]);
    Pt start = c[0];
    Pt prev_off;
    bool have_off = false;
    Pt cur = start;
    for(size_t i=1;i<=n;i++){
      Pt p = (i<n) ? c[i] : start;
      if(p.on){
        if(have_off){ flatten(cur, prev_off, p, edges); have_off=false; }
        else edges.push_back({cur.x,cur.y,p.x,p.y});
        cur = p;
      } else {
        if(have_off){
          Pt mid{(prev_off.x+p.x)*0.5f,(prev_off.y+p.y)*0.5f,true};
          flatten(cur, prev_off, mid, edges);
          cur = mid;
        }
        prev_off = p; have_off = true;
      }
    }
  }

  // transformar a espacio de pantalla (y invertido)
  struct SE { float x0,y0,x1,y1; };
  std::vector<SE> ses;
  ses.reserve(edges.size());
  for(auto& e : edges){
    float x0 = e.x0*scale + ox, y0 = -e.y0*scale + oy;
    float x1 = e.x1*scale + ox, y1 = -e.y1*scale + oy;
    if(std::fabs(x0-x1) < 1e-6f && std::fabs(y0-y1) < 1e-6f) continue;
    ses.push_back({x0,y0,x1,y1});
  }
  if(ses.empty()) return;

  // scanlines con submuestreo vertical (SS=4) y cobertura por área
  const int SS = 4;
  float inv_ss = 1.f/SS;
  // precalcular por scanline: acumular cruces
  // Para cada submuestra y = ypix + (k+0.5)/SS, hallar intersecciones x con las aristas
  // Acumular en cov[] el área cubierta por regla de paridad.

  // bbox rápido
  float miny=1e9f, maxy=-1e9f;
  for(auto& e : ses){ miny=std::min(miny,std::min(e.y0,e.y1)); maxy=std::max(maxy,std::max(e.y0,e.y1)); }
  int y0 = std::max(0, (int)std::floor(miny));
  int y1 = std::min(H-1, (int)std::ceil(maxy));
  if(y1 < y0) return;

  struct XCross { float x; int dir; };
  std::vector<XCross> crosses;
  std::vector<float> row(W+1);

  for(int ypix=y0; ypix<=y1; ypix++){
    std::fill(row.begin(), row.end(), 0.f);
    for(int k=0;k<SS;k++){
      float y = (float)ypix + (k+0.5f)*inv_ss;
      crosses.clear();
      for(auto& e : ses){
        float y0e = e.y0, y1e = e.y1;
        if(y0e == y1e) continue;
        if(y >= std::min(y0e,y1e) && y < std::max(y0e,y1e)){
          float t = (y - y0e)/(y1e - y0e);
          float x = e.x0 + t*(e.x1 - e.x0);
          int dir = (y1e > y0e) ? 1 : -1;
          crosses.push_back({x, dir});
        }
      }
      if(crosses.empty()) continue;
      std::sort(crosses.begin(), crosses.end(), [](const XCross& a, const XCross& b){ return a.x < b.x; });
      // paridad: dentro si dirección acumulada != 0 (regla de no-paridad con winding)
      // usamos regla de paridad simple (xor) — suficiente para glifos TrueType (non-zero de hecho)
      // TrueType usa non-zero winding: contamos dirección
      int winding = 0;
      for(size_t i=0;i+1<crosses.size();i++){
        winding += crosses[i].dir;
        if(winding != 0){
          float xa = crosses[i].x, xb = crosses[i+1].x;
          int ia = std::max(0, (int)std::floor(xa));
          int ib = std::min(W-1, (int)std::ceil(xb));
          for(int x=ia; x<=ib; x++){
            float l = std::max((float)x, xa);
            float r = std::min((float)x+1, xb);
            if(r > l) row[x] += (r-l) * inv_ss;
          }
        }
      }
    }
    uint8_t* dst = cover.data() + (size_t)ypix*W;
    for(int x=0;x<W;x++){
      float v = std::min(1.f, row[x]);
      uint8_t c = (uint8_t)(v*255.f + 0.5f);
      if(c > dst[x]) dst[x] = c;
    }
  }
}

} // namespace

GlyphBitmap Font::rasterize(uint32_t gid, float size, bool oblique){
  // cache (bit 63 = oblicuo sintético)
  uint64_t key = ((uint64_t)gid << 20) | (uint64_t)(int)(size*16.f + 0.5f);
  if(oblique) key |= (uint64_t)1 << 63;
  auto it = impl->glyph_cache.find(key);
  if(it != impl->glyph_cache.end()) return it->second;

  GlyphBitmap gb;
  if(gid >= impl->num_glyphs || !impl->off_glyf || impl->cff){
    // sin outline (CFF aún no soportado): devolver vacío con advance
    gb.advance = advance(gid, size);
    impl->glyph_cache[key] = gb;
    return gb;
  }

  Outline ol;
  if(!parse_glyph(impl.get(), gid, ol) || ol.contours.empty()){
    gb.advance = advance(gid, size);
    impl->glyph_cache[key] = gb;
    return gb;
  }
  if(oblique){
    // sesgo itálico sintético ~12°: x' = x + y*tan(12°) (y arriba es positiva)
    const float tan12 = 0.2126f;
    for(auto& ct : ol.contours)
      for(auto& pt : ct)
        pt.x += pt.y * tan12;
  }
  ol.bbox();
  float upem = (float)impl->units_per_em;
  float scale = size / upem;
  // bbox en px (y invertido para cálculo de top)
  float x0 = ol.minx*scale, x1 = ol.maxx*scale;
  float y0 = -ol.maxy*scale, y1 = -ol.miny*scale; // en espacio de pantalla
  int margin = 2;
  int gx0 = (int)std::floor(x0) - margin;
  int gy0 = (int)std::floor(y0) - margin;
  int gx1 = (int)std::ceil(x1) + margin;
  int gy1 = (int)std::ceil(y1) + margin;
  int W = gx1-gx0, H = gy1-gy0;
  if(W <= 0 || H <= 0 || W > 4096 || H > 4096){
    gb.advance = advance(gid, size);
    impl->glyph_cache[key] = gb;
    return gb;
  }
  gb.w = W; gb.h = H;
  gb.left = gx0;
  gb.top = gy0; // respecto a baseline (negativo = arriba de baseline en coord TTF→screen)
  // En nuestro sistema: baseline en y=0, arriba es negativo.
  // cover[y*W+x] donde y=0 es la fila superior del bitmap.
  gb.cover.assign((size_t)W*H, 0);
  rasterize_outline(ol, W, H, scale, (float)(-gx0), (float)(-gy0), gb.cover);
  gb.advance = advance(gid, size);
  impl->glyph_cache[key] = gb;
  return gb;
}

float measure_cp(Font* f, float size, uint32_t cp, float letter_spacing){
  if(!f) return size*0.5f;
  uint32_t g = f->glyph_for_codepoint(cp);
  return f->advance(g, size) + letter_spacing;
}

float measure_text_width(Font* f, float size, std::string_view utf8, float letter_spacing){
  if(!f) return (float)utf8.size()*size*0.5f;
  float w = 0;
  size_t i = 0;
  while(i < utf8.size()){
    uint32_t cp; int k = utf8_decode(utf8.data()+i, utf8.size()-i, cp);
    if(!k){ i++; continue; }
    i += k;
    w += measure_cp(f, size, cp, letter_spacing);
  }
  return w;
}

// ======================== FontDb ========================
FontDb& FontDb::get(){ static FontDb db; return db; }

static void collect_fonts_in(const std::string& dir, int depth, std::vector<std::string>& out){
  if(depth > 6) return;
  std::error_code ec;
  for(auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
      it != fs::recursive_directory_iterator(); ++it){
    if(ec) break;
    if(!it->is_regular_file(ec)) continue;
    auto ext = to_lower(it->path().extension().string());
    if(ext==".ttf" || ext==".ttc" || ext==".otf"){
      out.push_back(it->path().string());
    }
    if(out.size() > 400) return;
  }
}

std::shared_ptr<Font> FontDb::load(Entry& e){
  if(!e.font) e.font = Font::open_file(e.path);
  return e.font;
}

void FontDb::add_font_dir(const std::string& dir){
  std::vector<std::string> files;
  collect_fonts_in(dir, 0, files);
  for(auto& f : files){
    FontMeta m;
    if(!read_meta(f, 0, m)) continue; // CFF y archivos inválidos se descartan
    Entry e;
    e.path = f;
    e.family = std::move(m.family);
    e.family_lc = to_lower(e.family);
    e.weight = m.weight;
    e.italic = m.italic;
    entries.push_back(std::move(e));
  }
  resolve_cache.clear(); // nuevas fuentes pueden cambiar la mejor cara
}

void FontDb::scan_system(){
  if(scanned) return;
  scanned = true;
#ifdef _WIN32
  add_font_dir("C:/Windows/Fonts");
#else
  add_font_dir("/usr/share/fonts");
  add_font_dir("/usr/local/share/fonts");
  add_font_dir(std::string(getenv("HOME") ? getenv("HOME") : "") + "/.fonts");
  add_font_dir("/System/Library/Fonts");
  add_font_dir("/Library/Fonts");
  add_font_dir(std::string(getenv("HOME") ? getenv("HOME") : "") + "/Library/Fonts");
#endif
  // elegir fallbacks por nombre
  auto find_family = [&](std::initializer_list<const char*> names)->std::shared_ptr<Font>{
    for(auto* n : names){
      std::string ln = to_lower(n);
      int any = -1;
      for(size_t i=0;i<entries.size();i++){
        std::string fl = to_lower(entries[i].family);
        if(fl == ln || fl.find(ln) != std::string::npos){
          // preferir la cara regular para el fallback por defecto
          if(entries[i].weight < 600 && !entries[i].italic) return load(entries[i]);
          if(any < 0) any = (int)i;
        }
      }
      if(any >= 0) return load(entries[any]);
    }
    return nullptr;
  };
  fallback_sans = find_family({"DejaVu Sans","Liberation Sans","Arial","Helvetica",
                               "Noto Sans","FreeSans","Segoe UI","Ubuntu","Roboto"});
  fallback_serif = find_family({"DejaVu Serif","Liberation Serif","Times New Roman","Times",
                                "Noto Serif","FreeSerif","Georgia"});
  fallback_mono  = find_family({"DejaVu Sans Mono","Liberation Mono","Consolas","Courier New",
                                "Menlo","Monaco","Noto Sans Mono","Ubuntu Mono"});
  if(!fallback_sans && !entries.empty()) fallback_sans = load(entries[0]);
  if(!fallback_serif) fallback_serif = fallback_sans;
  if(!fallback_mono) fallback_mono = fallback_sans;
}

std::shared_ptr<Font> FontDb::default_sans(){ scan_system(); return fallback_sans; }
std::shared_ptr<Font> FontDb::default_serif(){ scan_system(); return fallback_serif; }
std::shared_ptr<Font> FontDb::default_mono(){ scan_system(); return fallback_mono; }
size_t FontDb::count() const { return entries.size(); }

std::shared_ptr<Font> FontDb::resolve(const std::vector<std::string>& families,
                                      const std::string& generic, int weight, bool italic){
  scan_system();
  // clave de la petición: mismos argumentos → mismo Font (evita escanear cientos
  // de fuentes por cada palabra de la página)
  std::string key;
  key.reserve(48);
  for(auto& f : families){ key += to_lower(trim(f)); key.push_back('\x1f'); }
  key += generic; key.push_back('\x1f');
  key += std::to_string(weight); key.push_back('\x1f');
  key += italic ? '1' : '0';
  if(auto it = resolve_cache.find(key); it != resolve_cache.end()) return it->second;
  auto remember = [&](std::shared_ptr<Font> f){
    resolve_cache.emplace(key, f);
    return f;
  };
  // puntuación: cercanía de peso + coincidencia de estilo (italic real > sintético)
  auto score = [&](const Entry& e){
    int s = std::abs(e.weight - weight);
    if(e.italic != italic) s += 300;
    else if(italic) s -= 50;
    return s;
  };
  // solo se carga el TTF de la cara elegida
  auto pick_best = [&](const std::vector<size_t>& cands)->std::shared_ptr<Font>{
    size_t best = cands[0];
    int bs = score(entries[best]);
    for(size_t i : cands){
      int s = score(entries[i]);
      if(s < bs){ best = i; bs = s; }
    }
    return load(entries[best]);
  };
  for(auto& fam : families){
    std::string f = trim(fam);
    if(f.empty()) continue;
    std::string lf = to_lower(f);
    if(lf=="sans-serif"||lf=="serif"||lf=="monospace"||lf=="cursive"||lf=="fantasy"||lf=="system-ui"){
      continue; // genéricos al final
    }
    // familia exacta: elegir la cara más cercana a weight/italic
    std::vector<size_t> cands;
    for(size_t i=0;i<entries.size();i++){
      if(entries[i].family_lc == lf) cands.push_back(i);
    }
    if(!cands.empty()) return remember(pick_best(cands));
    // coincidencia parcial: solo contra familias no vacías
    cands.clear();
    for(size_t i=0;i<entries.size();i++){
      const std::string& fl = entries[i].family_lc;
      if(fl.empty()) continue;
      if(fl.find(lf) != std::string::npos || lf.find(fl) != std::string::npos) cands.push_back(i);
    }
    if(!cands.empty()) return remember(pick_best(cands));
  }
  // genérico: mismo nombre de familia que el fallback, mejor cara
  std::string g = generic;
  std::shared_ptr<Font> fb = fallback_sans;
  if(g=="serif") fb = fallback_serif;
  else if(g=="monospace"||g=="mono") fb = fallback_mono;
  if(fb){
    std::string ffl = to_lower(fb->family());
    std::vector<size_t> cands;
    for(size_t i=0;i<entries.size();i++)
      if(entries[i].family_lc == ffl) cands.push_back(i);
    if(!cands.empty()) return remember(pick_best(cands));
  }
  return remember(fb);
}

} // namespace jp
