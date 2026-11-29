// inflate.cpp — DEFLATE/zlib/gzip desde cero (RFC 1950/1951/1952)
#include "inflate.hpp"
#include <stdexcept>
#include <cstring>
#include <algorithm>

namespace jp {

// ======================== CRC32 / Adler32 ========================
static uint32_t crc_table[256];
static bool crc_init = false;
static void init_crc(){
  for(uint32_t i=0;i<256;i++){
    uint32_t c=i;
    for(int k=0;k<8;k++) c = (c&1) ? (0xEDB88320u ^ (c>>1)) : (c>>1);
    crc_table[i]=c;
  }
  crc_init=true;
}
uint32_t crc32(const uint8_t* data, size_t len, uint32_t seed){
  if(!crc_init) init_crc();
  uint32_t c = seed ^ 0xFFFFFFFFu;
  for(size_t i=0;i<len;i++) c = crc_table[(c ^ data[i]) & 0xFF] ^ (c>>8);
  return c ^ 0xFFFFFFFFu;
}
uint32_t adler32(const uint8_t* data, size_t len, uint32_t seed){
  uint32_t a = seed & 0xFFFF, b = (seed>>16) & 0xFFFF;
  for(size_t i=0;i<len;i++){
    a += data[i];
    if(a >= 65521) a -= 65521;
    b += a;
    if(b >= 65521) b -= 65521;
  }
  return (b<<16) | a;
}

// ======================== Inflate (bit reader + Huffman) ========================
namespace {

struct BitReader {
  const uint8_t* p; size_t len; size_t pos = 0; uint32_t bitbuf = 0; int bitcnt = 0;
  bool eof = false;

  BitReader(const uint8_t* data, size_t n): p(data), len(n) {}

  // lee n bits (LSB primero, como deflate)
  uint32_t bits(int n){
    while(bitcnt < n){
      if(pos >= len){ eof = true; return 0; }
      bitbuf |= (uint32_t)p[pos++] << bitcnt;
      bitcnt += 8;
    }
    uint32_t v = bitbuf & ((1u<<n)-1);
    bitbuf >>= n; bitcnt -= n;
    return v;
  }
  void align_byte(){
    int rem = bitcnt % 8;
    bitbuf >>= rem; bitcnt -= rem;
  }
  // byte alineado directo
  bool read_bytes(uint8_t* out, size_t n){
    align_byte();
    if(pos + n > len) return false;
    memcpy(out, p+pos, n); pos += n;
    return true;
  }
  size_t byte_pos() const { return pos - (bitcnt/8); }
};

// Tabla Huffman canónica (código → símbolo) con lookup rápido
struct Huffman {
  // counts[nbits] = nº códigos de esa longitud; symbols ordenados
  uint16_t counts[16] = {};
  uint16_t symbols[288] = {};
  int min_bits = 0, max_bits = 0;

  void build(const uint8_t* lengths, int n){
    memset(counts,0,sizeof counts);
    for(int i=0;i<n;i++) counts[lengths[i]]++;
    counts[0]=0;
    // offsets
    int offs[16]; int total=0;
    for(int i=1;i<16;i++){ offs[i]=total; total+=counts[i]; }
    for(int i=0;i<n;i++) if(lengths[i]) symbols[offs[lengths[i]]++] = (uint16_t)i;
    min_bits=0; max_bits=0;
    for(int i=1;i<16;i++) if(counts[i]){ if(!min_bits) min_bits=i; max_bits=i; }
    // construir mapa de códigos canónicos para decodificación rápida
    // usamos decodificación bit-a-bit con counts/symbols (canónica)
    // calculamos primer código por longitud
  }

  // decodifica un símbolo bit a bit (canónico)
  int decode(BitReader& br) const {
    int code = 0, first = 0, index = 0;
    for(int len=1; len<16; len++){
      code |= (int)br.bits(1);
      int count = counts[len];
      if(code - first < count) return symbols[index + (code - first)];
      index += count;
      first = (first + count) << 1;
      code <<= 1;
      if(br.eof) return -1;
    }
    return -1;
  }
};

// Tablas fijas de longitud/distancia (RFC 1951 §3.2.5)
static const uint16_t LEN_BASE[29] = {
  3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
static const uint8_t LEN_EXTRA[29] = {
  0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const uint16_t DIST_BASE[30] = {
  1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const uint8_t DIST_EXTRA[30] = {
  0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };

struct InflateState {
  BitReader br;
  std::vector<uint8_t> out;
  Huffman fixed_lit, fixed_dist;
  bool fixed_ready = false;

  InflateState(const uint8_t* d, size_t n, size_t est): br(d,n) {
    out.reserve(est ? est : (n*4 + 1024));
  }

  void ensure_fixed(){
    if(fixed_ready) return;
    uint8_t lens[288];
    for(int i=0;i<144;i++) lens[i]=8;
    for(int i=144;i<256;i++) lens[i]=9;
    for(int i=256;i<280;i++) lens[i]=7;
    for(int i=280;i<288;i++) lens[i]=8;
    fixed_lit.build(lens, 288);
    uint8_t dlens[30];
    for(int i=0;i<30;i++) dlens[i]=5;
    fixed_dist.build(dlens, 30);
    fixed_ready = true;
  }

  void stored_block(){
    br.align_byte();
    uint8_t hdr[4];
    if(!br.read_bytes(hdr,4)) throw std::runtime_error("deflate: stored truncated");
    uint32_t len = hdr[0] | (hdr[1]<<8);
    uint32_t nlen = hdr[2] | (hdr[3]<<8);
    if((len ^ 0xFFFF) != nlen) throw std::runtime_error("deflate: stored nlen");
    size_t start = out.size();
    out.resize(start + len);
    if(!br.read_bytes(out.data()+start, len)) throw std::runtime_error("deflate: stored data");
  }

  void fixed_block(){
    ensure_fixed();
    decode_block(fixed_lit, fixed_dist);
  }

  void dynamic_block(){
    int hlit = (int)br.bits(5) + 257;
    int hdist = (int)br.bits(5) + 1;
    int hclen = (int)br.bits(4) + 4;
    static const uint8_t ORDER[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    uint8_t clens[19] = {};
    for(int i=0;i<hclen;i++) clens[ORDER[i]] = (uint8_t)br.bits(3);
    Huffman clh; clh.build(clens, 19);

    uint8_t lens[320] = {};
    int n = 0;
    while(n < hlit + hdist){
      int sym = clh.decode(br);
      if(sym < 0) throw std::runtime_error("deflate: bad code length");
      if(sym < 16){ lens[n++] = (uint8_t)sym; }
      else if(sym == 16){
        if(n==0) throw std::runtime_error("deflate: repeat no prev");
        int rep = 3 + (int)br.bits(2);
        uint8_t prev = lens[n-1];
        while(rep-- && n < hlit+hdist) lens[n++] = prev;
      } else if(sym == 17){
        int rep = 3 + (int)br.bits(3);
        while(rep-- && n < hlit+hdist) lens[n++] = 0;
      } else {
        int rep = 11 + (int)br.bits(7);
        while(rep-- && n < hlit+hdist) lens[n++] = 0;
      }
    }
    Huffman lit, dist;
    lit.build(lens, hlit);
    dist.build(lens + hlit, hdist);
    decode_block(lit, dist);
  }

  void decode_block(const Huffman& lit, const Huffman& dist){
    for(;;){
      int sym = lit.decode(br);
      if(sym < 0) throw std::runtime_error("deflate: bad literal");
      if(sym < 256){ out.push_back((uint8_t)sym); continue; }
      if(sym == 256) break; // fin
      sym -= 257;
      if(sym > 28) throw std::runtime_error("deflate: bad length sym");
      uint32_t length = LEN_BASE[sym] + br.bits(LEN_EXTRA[sym]);
      int dsym = dist.decode(br);
      if(dsym < 0 || dsym > 29) throw std::runtime_error("deflate: bad dist");
      uint32_t distance = DIST_BASE[dsym] + br.bits(DIST_EXTRA[dsym]);
      if(distance > out.size()) throw std::runtime_error("deflate: dist > out");
      size_t start = out.size() - distance;
      for(uint32_t i=0;i<length;i++) out.push_back(out[start + i]);
    }
  }

  std::vector<uint8_t> run(){
    for(;;){
      int bfinal = (int)br.bits(1);
      int btype = (int)br.bits(2);
      if(btype == 0) stored_block();
      else if(btype == 1) fixed_block();
      else if(btype == 2) dynamic_block();
      else throw std::runtime_error("deflate: bad btype");
      if(bfinal) break;
    }
    return std::move(out);
  }
};

} // namespace

std::vector<uint8_t> inflate_raw(const uint8_t* data, size_t len, size_t expected_out){
  InflateState st(data, len, expected_out);
  return st.run();
}

std::vector<uint8_t> inflate_zlib(const uint8_t* data, size_t len){
  if(len < 2) throw std::runtime_error("zlib: too short");
  uint8_t cmf = data[0], flg = data[1];
  if((cmf & 0x0F) != 8) throw std::runtime_error("zlib: not deflate");
  if(((cmf<<8)|flg) % 31 != 0) throw std::runtime_error("zlib: bad check");
  if(flg & 0x20) throw std::runtime_error("zlib: preset dict unsupported");
  return inflate_raw(data+2, len-2);
}

std::vector<uint8_t> inflate_gzip(const uint8_t* data, size_t len){
  if(len < 10 || data[0]!=0x1f || data[1]!=0x8b || data[2]!=8)
    throw std::runtime_error("gzip: bad header");
  uint8_t flg = data[3];
  size_t pos = 10;
  if(flg & 4){ // FEXTRA
    if(pos+2 > len) throw std::runtime_error("gzip: truncated");
    uint16_t xlen = data[pos] | (data[pos+1]<<8); pos += 2 + xlen;
  }
  if(flg & 8){ while(pos<len && data[pos]) pos++; pos++; } // FNAME
  if(flg & 16){ while(pos<len && data[pos]) pos++; pos++; } // FCOMMENT
  if(flg & 2) pos += 2; // FHCRC
  if(pos >= len) throw std::runtime_error("gzip: truncated");
  auto out = inflate_raw(data+pos, len-pos);
  // trailer: crc32 + isize (ignoramos verificación estricta por robustez)
  return out;
}

std::vector<uint8_t> inflate_auto(const uint8_t* data, size_t len){
  if(len>=2 && data[0]==0x1f && data[1]==0x8b) return inflate_gzip(data,len);
  if(len>=2 && (data[0]&0x0F)==8 && (((data[0]<<8)|data[1])%31)==0) return inflate_zlib(data,len);
  return inflate_raw(data,len);
}

// ======================== Deflate (LZ77 + Huffman fijo) ========================
namespace {

struct BitWriter {
  std::vector<uint8_t> out;
  uint32_t bitbuf = 0; int bitcnt = 0;
  void bits(uint32_t v, int n){
    bitbuf |= (v & ((1u<<n)-1)) << bitcnt; bitcnt += n;
    while(bitcnt >= 8){ out.push_back((uint8_t)(bitbuf & 0xFF)); bitbuf >>= 8; bitcnt -= 8; }
  }
  void flush(){
    if(bitcnt){ out.push_back((uint8_t)(bitbuf & 0xFF)); bitbuf=0; bitcnt=0; }
  }
};

// símbolos → código fijo (longitudes)
static int fixed_lit_len(int sym){
  if(sym<144) return 8;
  if(sym<256) return 9;
  if(sym<280) return 7;
  return 8;
}
// código canónico para longitud fija
static uint32_t fixed_lit_code(int sym, int len){
  // códigos canónicos: 0-143: 0x30..0xBF (8 bits), 144-255: 0x190..0x1FF (9 bits),
  // 256-279: 0x0..0x17 (7 bits), 280-287: 0xC0..0xC7 (8 bits)
  if(sym<144) return 0x30 + sym;
  if(sym<256) return 0x190 + (sym-144);
  if(sym<280) return (sym-256);
  return 0xC0 + (sym-280);
}
static uint32_t rev_bits(uint32_t c, int n){
  uint32_t r=0;
  for(int i=0;i<n;i++){ r=(r<<1)|(c&1); c>>=1; }
  return r;
}

void write_length(BitWriter& bw, uint32_t length){
  // encuentra símbolo
  int sym = 28;
  for(int i=0;i<29;i++){ if(length >= LEN_BASE[i] && length <= (i==28?258:LEN_BASE[i+1]-1)){ sym=i; break; } }
  int len_code = fixed_lit_len(257+sym);
  bw.bits(rev_bits(fixed_lit_code(257+sym, len_code), len_code), len_code);
  bw.bits(length - LEN_BASE[sym], LEN_EXTRA[sym]);
}
void write_dist(BitWriter& bw, uint32_t dist){
  int sym = 29;
  for(int i=0;i<30;i++){ if(dist >= DIST_BASE[i] && dist <= (i==29?0xFFFFFFFFu:DIST_BASE[i+1]-1)){ sym=i; break; } }
  // dist: 5 bits fijos, canónico 0..29 → mismo valor
  bw.bits(rev_bits((uint32_t)sym, 5), 5);
  bw.bits(dist - DIST_BASE[sym], DIST_EXTRA[sym]);
}

} // namespace

std::vector<uint8_t> deflate_raw(const uint8_t* data, size_t len, int level){
  BitWriter bw;
  if(len == 0){
    bw.bits(1,1); bw.bits(1,2); // final, fixed
    // símbolo 256 = 7 bits código 0
    bw.bits(rev_bits(0,7), 7);
    bw.flush();
    return std::move(bw.out);
  }
  // un solo bloque fixed (suficiente para imágenes y documentos)
  bw.bits(1,1); // BFINAL
  bw.bits(1,2); // BTYPE = fixed

  // LZ77 con hash chains
  const int WSIZE = 32768;
  const int MIN_MATCH = 3, MAX_MATCH = 258;
  int hash_bits = level >= 7 ? 15 : 14;
  int hash_size = 1<<hash_bits;
  std::vector<int> head(hash_size, -1);
  std::vector<int> prev(len ? len : 1, -1);
  auto hash_at = [&](size_t i) -> int {
    uint32_t h = ((uint32_t)data[i]<<10) ^ ((uint32_t)data[i+1]<<5) ^ (uint32_t)data[i+2];
    return (int)(h & (hash_size-1));
  };

  size_t i = 0;
  auto emit_lit = [&](uint8_t c){
    int sym = c;
    int l = fixed_lit_len(sym);
    bw.bits(rev_bits(fixed_lit_code(sym,l), l), l);
  };

  while(i < len){
    uint32_t best_len = 0; size_t best_dist = 0;
    if(i + MIN_MATCH <= len){
      int h = hash_at(i);
      int cand = head[h];
      int chain = 64; // límite de búsqueda
      while(cand >= 0 && chain-- > 0){
        size_t d = i - (size_t)cand;
        if(d > WSIZE) break;
        // comparar
        size_t max = std::min((size_t)MAX_MATCH, len - i);
        size_t m = 0;
        while(m < max && data[cand+m] == data[i+m]) m++;
        if(m >= MIN_MATCH && m > best_len){
          best_len = (uint32_t)m; best_dist = d;
          if(m == max) break;
        }
        cand = prev[cand];
      }
      // insertar en hash
      for(size_t k=0; k<1 && i<len; k++){
        int hh = hash_at(i);
        prev[i] = head[hh]; head[hh] = (int)i;
      }
    }

    if(best_len >= MIN_MATCH){
      write_length(bw, best_len);
      write_dist(bw, (uint32_t)best_dist);
      // insertar hashes de los bytes intermedios
      size_t end = i + best_len;
      i++;
      while(i < end){
        if(i + MIN_MATCH <= len){ int hh = hash_at(i); prev[i]=head[hh]; head[hh]=(int)i; }
        i++;
      }
    } else {
      emit_lit(data[i]);
      i++;
    }
  }
  // símbolo fin 256
  bw.bits(rev_bits(fixed_lit_code(256,7), 7), 7);
  bw.flush();
  return std::move(bw.out);
}

std::vector<uint8_t> deflate_zlib(const uint8_t* data, size_t len){
  auto comp = deflate_raw(data, len);
  std::vector<uint8_t> out;
  out.reserve(comp.size() + 6);
  out.push_back(0x78); out.push_back(0x9C); // CM=8, CINFO=7, FLEVEL=2
  out.insert(out.end(), comp.begin(), comp.end());
  uint32_t a = adler32(data, len);
  out.push_back((uint8_t)(a>>24)); out.push_back((uint8_t)(a>>16));
  out.push_back((uint8_t)(a>>8));  out.push_back((uint8_t)a);
  return out;
}

std::vector<uint8_t> deflate_gzip(const uint8_t* data, size_t len){
  auto comp = deflate_raw(data, len);
  std::vector<uint8_t> out;
  out.reserve(comp.size() + 18);
  out.push_back(0x1f); out.push_back(0x8b); out.push_back(8); out.push_back(0);
  out.insert(out.end(), 4, 0); // mtime
  out.push_back(0); out.push_back(0); // XFL, OS
  out.insert(out.end(), comp.begin(), comp.end());
  uint32_t c = crc32(data, len);
  out.push_back((uint8_t)c); out.push_back((uint8_t)(c>>8));
  out.push_back((uint8_t)(c>>16)); out.push_back((uint8_t)(c>>24));
  uint32_t n = (uint32_t)len;
  out.push_back((uint8_t)n); out.push_back((uint8_t)(n>>8));
  out.push_back((uint8_t)(n>>16)); out.push_back((uint8_t)(n>>24));
  return out;
}

} // namespace jp
