// image.cpp — decodificadores PNG / JPEG baseline / GIF escritos desde cero
#include "image.hpp"
#include "inflate.hpp"
#include <cstring>
#include <cmath>
#include <algorithm>

namespace jp {

// ======================== base64 ========================
std::vector<uint8_t> base64_decode(std::string_view in){
  static int T[256];
  static bool init=false;
  if(!init){
    for(int i=0;i<256;i++) T[i]=-1;
    const char* S="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for(int i=0;S[i];i++) T[(unsigned char)S[i]]=i;
    T[(unsigned char)'-']=62; T[(unsigned char)'_']=63; // url-safe
    init=true;
  }
  std::vector<uint8_t> out;
  out.reserve(in.size()*3/4);
  int val=0, valb=-8;
  for(char ch : in){
    if(ch=='='||ch=='\n'||ch=='\r'||ch==' ') continue;
    int d = T[(unsigned char)ch];
    if(d<0) continue;
    val = (val<<6)|d; valb += 6;
    if(valb>=0){ out.push_back((uint8_t)((val>>valb)&0xFF)); valb-=8; }
  }
  return out;
}

// ======================== PNG ========================
namespace {
inline uint32_t rd32be(const uint8_t* p){ return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3]; }
inline uint16_t rd16be(const uint8_t* p){ return (uint16_t)((p[0]<<8)|p[1]); }

int paeth(int a, int b, int c){
  int p = a + b - c;
  int pa = std::abs(p-a), pb = std::abs(p-b), pc = std::abs(p-c);
  if(pa<=pb && pa<=pc) return a;
  if(pb<=pc) return b;
  return c;
}
} // namespace

std::shared_ptr<Image> decode_png(const uint8_t* data, size_t len){
  static const uint8_t SIG[8] = {137,80,78,71,13,10,26,10};
  if(len < 8 || memcmp(data, SIG, 8) != 0) return nullptr;

  uint32_t W=0,H=0;
  int bit_depth=0, color_type=0, interlace=0;
  std::vector<uint8_t> palette;   // RGB triples
  std::vector<uint8_t> trns;      // alpha para palette/gray/rgb
  std::vector<uint8_t> idat;

  size_t pos = 8;
  bool saw_ihdr = false;
  while(pos + 8 <= len){
    uint32_t clen = rd32be(data+pos);
    const uint8_t* type = data+pos+4;
    const uint8_t* cdata = data+pos+8;
    if(pos + 12 + clen > len) break;
    if(!memcmp(type,"IHDR",4) && clen>=13){
      W = rd32be(cdata); H = rd32be(cdata+4);
      bit_depth = cdata[8]; color_type = cdata[9];
      interlace = cdata[12];
      saw_ihdr = true;
    } else if(!memcmp(type,"PLTE",4)){
      palette.assign(cdata, cdata+clen);
    } else if(!memcmp(type,"tRNS",4)){
      trns.assign(cdata, cdata+clen);
    } else if(!memcmp(type,"IDAT",4)){
      idat.insert(idat.end(), cdata, cdata+clen);
    } else if(!memcmp(type,"IEND",4)){
      break;
    }
    pos += 12 + clen;
  }
  if(!saw_ihdr || W==0 || H==0 || W>20000 || H>20000) return nullptr;
  if(bit_depth != 8 && !(bit_depth<=4 && color_type==3) && bit_depth!=1 && bit_depth!=2 && bit_depth!=4 && bit_depth!=16)
    return nullptr;
  if(idat.empty()) return nullptr;

  std::vector<uint8_t> raw;
  try { raw = inflate_zlib(idat.data(), idat.size()); }
  catch(...) { return nullptr; }

  int channels = 0;
  switch(color_type){
    case 0: channels=1; break; // gray
    case 2: channels=3; break; // rgb
    case 3: channels=1; break; // palette (índices)
    case 4: channels=2; break; // gray+alpha
    case 6: channels=4; break; // rgba
    default: return nullptr;
  }
  if(bit_depth==16) channels *= 1; // tratamos 16 como 8 tomando bytes altos (simplificado)

  // bytes por pixel redondeado (mínimo 1)
  int bpp_bits = channels * bit_depth;
  int bpp = std::max(1, (bpp_bits + 7)/8);

  size_t stride = ((size_t)W * bpp_bits + 7)/8;

  if(interlace == 0){
    // desfilter
    if(raw.size() < (stride+1)*H) return nullptr;
    std::vector<uint8_t> img(stride*H);
    const uint8_t* src = raw.data();
    for(uint32_t y=0;y<H;y++){
      uint8_t filter = *src++;
      uint8_t* row = img.data() + y*stride;
      const uint8_t* prev = y ? img.data() + (y-1)*stride : nullptr;
      switch(filter){
        case 0: memcpy(row, src, stride); break;
        case 1:
          for(size_t i=0;i<stride;i++){
            int left = i>=bpp ? row[i-bpp] : 0;
            row[i] = (uint8_t)(src[i] + left);
          }
          break;
        case 2:
          for(size_t i=0;i<stride;i++){
            int up = prev ? prev[i] : 0;
            row[i] = (uint8_t)(src[i] + up);
          }
          break;
        case 3:
          for(size_t i=0;i<stride;i++){
            int left = i>=bpp ? row[i-bpp] : 0;
            int up = prev ? prev[i] : 0;
            row[i] = (uint8_t)(src[i] + ((left+up)/2));
          }
          break;
        case 4:
          for(size_t i=0;i<stride;i++){
            int left = i>=bpp ? row[i-bpp] : 0;
            int up = prev ? prev[i] : 0;
            int ul = (prev && i>=bpp) ? prev[i-bpp] : 0;
            row[i] = (uint8_t)(src[i] + paeth(left, up, ul));
          }
          break;
        default: return nullptr;
      }
      src += stride;
    }
    // convertir a RGBA
    auto img_out = std::make_shared<Image>();
    img_out->w = (int)W; img_out->h = (int)H;
    img_out->rgba.resize((size_t)W*H*4);
    uint8_t* dst = img_out->rgba.data();

    auto sample = [&](const uint8_t* row, int x, int ch)->int{
      if(bit_depth==8) return row[x*channels + ch];
      if(bit_depth==16) return row[(x*channels+ch)*2]; // byte alto
      // sub-byte
      int bits = bit_depth;
      int idx = x*channels + ch;
      int bitpos = idx*bits;
      int byte = row[bitpos/8];
      int shift = 8 - bits - (bitpos%8);
      int mask = (1<<bits)-1;
      return (byte >> shift) & mask;
    };

    for(uint32_t y=0;y<H;y++){
      const uint8_t* row = img.data() + y*stride;
      for(uint32_t x=0;x<W;x++){
        uint8_t r=0,g=0,b=0,a=255;
        if(color_type==0){
          int v = sample(row,(int)x,0);
          if(bit_depth==16){ /* ya alto */ }
          else if(bit_depth==8){}
          else { int maxv=(1<<bit_depth)-1; v = v*255/maxv; }
          r=g=b=(uint8_t)v;
          if(!trns.empty() && trns.size()>=2){
            uint16_t tv = rd16be(trns.data());
            if((uint16_t)sample(row,(int)x,0)==tv) a=0;
          }
        } else if(color_type==2){
          r=(uint8_t)sample(row,(int)x,0);
          g=(uint8_t)sample(row,(int)x,1);
          b=(uint8_t)sample(row,(int)x,2);
          if(!trns.empty() && trns.size()>=6){
            uint16_t tr=rd16be(trns.data()), tg=rd16be(trns.data()+2), tb=rd16be(trns.data()+4);
            if((uint16_t)sample(row,(int)x,0)==tr && (uint16_t)sample(row,(int)x,1)==tg &&
               (uint16_t)sample(row,(int)x,2)==tb) a=0;
          }
        } else if(color_type==3){
          int idx = sample(row,(int)x,0);
          if(idx*3+2 < (int)palette.size()){
            r=palette[idx*3]; g=palette[idx*3+1]; b=palette[idx*3+2];
          }
          if(idx < (int)trns.size()) a=trns[idx];
        } else if(color_type==4){
          int v = sample(row,(int)x,0);
          if(bit_depth!=8 && bit_depth!=16){ int maxv=(1<<bit_depth)-1; if(maxv>0) v=v*255/maxv; }
          r=g=b=(uint8_t)v;
          a=(uint8_t)sample(row,(int)x,1);
        } else if(color_type==6){
          r=(uint8_t)sample(row,(int)x,0);
          g=(uint8_t)sample(row,(int)x,1);
          b=(uint8_t)sample(row,(int)x,2);
          a=(uint8_t)sample(row,(int)x,3);
        }
        *dst++=r; *dst++=g; *dst++=b; *dst++=a;
      }
    }
    return img_out;
  }

  // Adam7
  static const int START[7] = {0,4,0,2,0,1,0};
  static const int STEP[7]  = {8,8,4,4,2,2,1};
  std::vector<uint8_t> img(stride*H, 0);
  const uint8_t* src = raw.data();
  size_t need = 0;
  for(int pass=0;pass<7;pass++){
    int pw = (W + STEP[pass]-1 - START[pass]) / STEP[pass];
    int ph = (H + STEP[pass]-1 - START[pass]) / STEP[pass];
    if(pw<=0||ph<=0) continue;
    size_t pstride = ((size_t)pw * bpp_bits + 7)/8;
    need += (pstride+1)*ph;
  }
  if(raw.size() < need) return nullptr;

  for(int pass=0;pass<7;pass++){
    int pw = (int)((W + STEP[pass]-1 - START[pass]) / STEP[pass]);
    int ph = (int)((H + STEP[pass]-1 - START[pass]) / STEP[pass]);
    if(pw<=0||ph<=0) continue;
    size_t pstride = ((size_t)pw * bpp_bits + 7)/8;
    std::vector<uint8_t> pimg(pstride*ph);
    for(int y=0;y<ph;y++){
      if(src >= raw.data()+raw.size()) return nullptr;
      uint8_t filter = *src++;
      uint8_t* row = pimg.data() + y*pstride;
      const uint8_t* prev = y ? pimg.data()+(y-1)*pstride : nullptr;
      for(size_t i=0;i<pstride;i++){
        int left = i>=(size_t)bpp ? row[i-bpp] : 0;
        int up = prev?prev[i]:0;
        int ul = (prev&&i>=(size_t)bpp)?prev[i-bpp]:0;
        int v = src[i];
        switch(filter){
          case 0: break;
          case 1: v += left; break;
          case 2: v += up; break;
          case 3: v += (left+up)/2; break;
          case 4: v += paeth(left,up,ul); break;
          default: return nullptr;
        }
        row[i] = (uint8_t)v;
      }
      src += pstride;
    }
    // copiar al lienzo
    for(int y=0;y<ph;y++){
      for(int x=0;x<pw;x++){
        int dx = START[pass] + x*STEP[pass];
        int dy = START[pass] + y*STEP[pass];
        if(dx>=(int)W||dy>=(int)H) continue;
        const uint8_t* srow = pimg.data() + y*pstride;
        uint8_t* drow = img.data() + dy*stride;
        if(bit_depth==8){
          for(int c=0;c<channels;c++)
            drow[dx*channels+c] = srow[x*channels+c];
        } else if(color_type==3){
          drow[dx] = srow[x];
        } else {
          // sub-byte: copiar bits aproximados
          drow[dx*channels] = srow[x*channels];
        }
      }
    }
  }

  auto img_out = std::make_shared<Image>();
  img_out->w=(int)W; img_out->h=(int)H;
  img_out->rgba.resize((size_t)W*H*4);
  uint8_t* dst = img_out->rgba.data();
  for(uint32_t y=0;y<H;y++){
    const uint8_t* row = img.data()+y*stride;
    for(uint32_t x=0;x<W;x++){
      uint8_t r=0,g=0,b=0,a=255;
      if(color_type==0){ r=g=b=row[x*channels]; if(bit_depth!=8){int maxv=(1<<bit_depth)-1; r=g=b=(uint8_t)(row[x]*255/maxv);} }
      else if(color_type==2){ r=row[x*channels]; g=row[x*channels+1]; b=row[x*channels+2]; }
      else if(color_type==3){
        int idx=row[x];
        if(idx*3+2<(int)palette.size()){ r=palette[idx*3]; g=palette[idx*3+1]; b=palette[idx*3+2]; }
        if(idx<(int)trns.size()) a=trns[idx];
      }
      else if(color_type==4){ r=g=b=row[x*channels]; a=row[x*channels+1]; }
      else { r=row[x*channels]; g=row[x*channels+1]; b=row[x*channels+2]; a=row[x*channels+3]; }
      *dst++=r; *dst++=g; *dst++=b; *dst++=a;
    }
  }
  return img_out;
}

// ======================== GIF (LZW) ========================
std::shared_ptr<Image> decode_gif(const uint8_t* data, size_t len){
  if(len < 13 || memcmp(data,"GIF",3)!=0) return nullptr;
  int W = data[6] | (data[7]<<8);
  int H = data[8] | (data[9]<<8);
  if(W<=0||H<=0||W>10000||H>10000) return nullptr;
  uint8_t packed = data[10];
  uint8_t bg = data[11];
  size_t pos = 13;
  std::vector<uint8_t> gct;
  if(packed & 0x80){
    int n = 1 << ((packed&7)+1);
    if(pos + n*3 > len) return nullptr;
    gct.assign(data+pos, data+pos+n*3);
    pos += n*3;
  }
  std::vector<uint8_t> lct;
  int interlace=0, img_w=W, img_h=H, img_x=0, img_y=0;
  int lzw_min = 0;
  const uint8_t* lzw_data = nullptr;
  size_t lzw_len = 0;

  while(pos < len){
    uint8_t b = data[pos];
    if(b==0x3B) break; // trailer
    if(b==0x21){ // extension
      pos++;
      if(pos>=len) break;
      pos++; // label
      while(pos<len){
        uint8_t sz = data[pos++];
        if(sz==0) break;
        pos += sz;
      }
    } else if(b==0x2C){ // image descriptor
      pos++;
      if(pos+9>len) break;
      img_x = data[pos] | (data[pos+1]<<8);
      img_y = data[pos+2] | (data[pos+3]<<8);
      img_w = data[pos+4] | (data[pos+5]<<8);
      img_h = data[pos+6] | (data[pos+7]<<8);
      uint8_t ip = data[pos+8];
      pos += 9;
      lct.clear();
      if(ip & 0x80){
        int n = 1 << ((ip&7)+1);
        if(pos+n*3>len) return nullptr;
        lct.assign(data+pos, data+pos+n*3);
        pos += n*3;
      }
      interlace = (ip & 0x40) ? 1 : 0;
      if(pos>=len) break;
      lzw_min = data[pos++];
      lzw_data = data+pos;
      // leer bloques
      lzw_len = 0;
      size_t save = pos;
      while(pos<len){
        uint8_t sz = data[pos++];
        if(sz==0) break;
        pos += sz;
      }
      lzw_len = pos - save;
      break;
    } else { pos++; }
  }
  if(!lzw_data || img_w<=0 || img_h<=0) return nullptr;

  auto& pal = lct.empty() ? gct : lct;
  if(pal.empty()) return nullptr;

  // LZW decode
  std::vector<uint8_t> indices;
  {
    int clear = 1<<lzw_min, eoi = clear+1;
    int code_size = lzw_min+1;
    int next = eoi+1;
    struct Entry { std::vector<uint8_t> seq; };
    std::vector<Entry> dict(4096);
    for(int i=0;i<clear;i++) dict[i].seq = {(uint8_t)i};
    auto reset = [&](){
      code_size = lzw_min+1; next = eoi+1;
      for(int i=clear;i<4096;i++) dict[i].seq.clear();
    };
    reset();
    uint32_t bitbuf=0; int bitcnt=0;
    size_t bp = 0;
    std::vector<uint8_t> prev;
    while(bp < lzw_len){
      while(bitcnt < code_size && bp < lzw_len){
        bitbuf |= (uint32_t)lzw_data[bp++] << bitcnt;
        bitcnt += 8;
      }
      if(bitcnt < code_size) break;
      int code = bitbuf & ((1<<code_size)-1);
      bitbuf >>= code_size; bitcnt -= code_size;
      if(code == clear){ reset(); prev.clear(); continue; }
      if(code == eoi) break;
      std::vector<uint8_t> entry;
      if(code < next && !dict[code].seq.empty()){
        entry = dict[code].seq;
      } else if(code == next && !prev.empty()){
        entry = prev;
        entry.push_back(prev[0]);
      } else break;
      indices.insert(indices.end(), entry.begin(), entry.end());
      if(!prev.empty() && next < 4096){
        dict[next].seq = prev;
        dict[next].seq.push_back(entry[0]);
        next++;
        if(next >= (1<<code_size) && code_size < 12) code_size++;
      }
      prev = entry;
    }
  }

  auto img = std::make_shared<Image>();
  img->w = W; img->h = H;
  img->rgba.assign((size_t)W*H*4, 0);
  // primer frame: recortar a img_w×img_h en (img_x, img_y)
  int fw = std::min(img_w, W), fh = std::min(img_h, H);
  size_t k = 0;
  for(int y=0;y<fh;y++){
    int sy = interlace ? y : y;
    if(interlace){
      // pasadas: 0(1),1(2),2(4),3(8)
      static const int st[]={8,8,4,4,2,2,1}, st2[]={0,4,0,2,0,1,0};
      (void)st; (void)st2;
      // simplificado: tratar como secuencial si interlaced (casi correcto para primer frame)
    }
    for(int x=0;x<fw;x++){
      if(k >= indices.size()) break;
      uint8_t idx = indices[k++];
      uint8_t* d = img->rgba.data() + ((size_t)(img_y+y)*W + img_x+x)*4;
      if(idx*3+2 < pal.size()){
        d[0]=pal[idx*3]; d[1]=pal[idx*3+1]; d[2]=pal[idx*3+2]; d[3]=255;
      }
    }
  }
  return img;
}

// ======================== JPEG baseline ========================
namespace {

struct JpegHuff { uint8_t bits[17]={}; uint8_t huffval[256]={}; int mincode[17]={}, maxcode[17]={}, valptr[17]={}; };

struct JpegDec {
  const uint8_t* d; size_t len; size_t pos=0;
  int width=0, height=0;
  int ncomp=0;
  int comp_id[4]={}, h[4]={}, v[4]={}, tq[4]={};
  int qtable[4][64]={};
  JpegHuff dc[4], ac[4];
  int restart_interval=0;
  int mcu_w=0, mcu_h=0;
  int n_mcu_x=0, n_mcu_y=0;

  // bitstream
  uint32_t bitbuf=0; int bitcnt=0;
  bool marker_hit=false; int last_marker=0;

  int next_marker(){
    while(pos<len){
      if(d[pos]==0xFF){
        while(pos<len && d[pos]==0xFF) pos++;
        if(pos<len){ int m=d[pos++]; if(m!=0x00) return m; }
      } else pos++;
    }
    return -1;
  }

  bool read_segments(){
    if(len<2 || d[0]!=0xFF || d[1]!=0xD8) return false;
    pos = 2;
    while(pos < len){
      int m = next_marker();
      if(m < 0) return false;
      if(m==0xD9) return false; // EOI sin imagen
      if(pos+2 > len) return false;
      uint16_t seglen = (d[pos]<<8)|d[pos+1];
      if(seglen < 2 || pos+seglen > len) return false;
      const uint8_t* s = d+pos+2;
      size_t sl = seglen-2;
      if(m==0xC0 || m==0xC1 || m==0xC2){ // SOF baseline/extended/progressive
        if(sl < 6) return false;
        height = (s[1]<<8)|s[2];
        width = (s[3]<<8)|s[4];
        ncomp = s[5];
        if(ncomp<1||ncomp>4||width<=0||height<=0) return false;
        for(int i=0;i<ncomp;i++){
          comp_id[i]=s[6+i*3];
          h[i]=s[7+i*3]>>4;
          v[i]=s[7+i*3]&15;
          tq[i]=s[8+i*3];
        }
        if(m==0xC2) return false; // progressive no soportado aún
      } else if(m==0xC4){ // DHT
        size_t o=0;
        while(o < sl){
          if(o+17>sl) break;
          int tc = s[o]>>4, th = s[o]&15;
          JpegHuff* hh = nullptr;
          if(tc==0 && th<4) hh=&dc[th];
          else if(tc==1 && th<4) hh=&ac[th];
          else { o += 17; for(int i=0;i<16;i++) o += s[o+1+i]; continue; } // wrong skip; arreglar abajo
          if(!hh){ break; }
          int total=0;
          for(int i=1;i<=16;i++){ hh->bits[i]=s[o+i]; total+=hh->bits[i]; }
          o += 17;
          if(o+total>sl) break;
          for(int i=0;i<total;i++) hh->huffval[i]=s[o+i];
          o += total;
          // construir mincode/maxcode/valptr
          int code=0, k=0;
          for(int i=1;i<=16;i++){
            hh->valptr[i]=k;
            hh->mincode[i]=code;
            code += hh->bits[i];
            hh->maxcode[i]=code-1;
            code <<= 1;
            k += hh->bits[i];
          }
          hh->maxcode[16] = 0xFFFFF;
        }
      } else if(m==0xDB){ // DQT
        size_t o=0;
        while(o<sl){
          int pq = s[o]>>4, tq_ = s[o]&15;
          o++;
          for(int i=0;i<64;i++){
            if(pq){ if(o+1>=sl) break; qtable[tq_][i]=(s[o]<<8)|s[o+1]; o+=2; }
            else { if(o>=sl) break; qtable[tq_][i]=s[o]; o++; }
          }
        }
      } else if(m==0xDD){ // DRI
        if(sl>=2) restart_interval = (s[0]<<8)|s[1];
      } else if(m==0xDA){ // SOS
        if(sl<1) return false;
        int ns = s[0];
        for(int i=0;i<ns && 1+i*2<(int)sl;i++){
          int id=s[1+i*2], hv=s[2+i*2];
          for(int c=0;c<ncomp;c++) if(comp_id[c]==id){ h[c]=hv>>4; v[c]=hv&15; }
        }
        pos += seglen;
        return true;
      }
      pos += seglen;
    }
    return false;
  }

  int get_bits(int n){
    while(bitcnt < n){
      if(pos>=len){ marker_hit=true; return 0; }
      uint8_t b = d[pos++];
      if(b==0xFF){
        // stuffed o marker
        if(pos<len && d[pos]==0x00){ pos++; }
        else { marker_hit=true; last_marker = pos<len?d[pos]:0; return 0; }
      }
      bitbuf = (bitbuf<<8)|b;
      bitcnt += 8;
    }
    bitcnt -= n;
    return (int)((bitbuf >> bitcnt) & ((1u<<n)-1));
  }
  void align_bits(){ bitcnt=0; bitbuf=0; }
  int receive_extend(int s){
    if(s==0) return 0;
    int v = get_bits(s);
    int vt = 1<<(s-1);
    if(v < vt) v += (-1<<s) + 1;
    return v;
  }
  int decode_huff(const JpegHuff& h){
    int code = get_bits(1);
    int i=1;
    while(code > h.maxcode[i]){
      i++;
      if(i>16) return -1;
      code = (code<<1) | get_bits(1);
    }
    int idx = h.valptr[i] + (code - h.mincode[i]);
    if(idx<0||idx>=256) return -1;
    return h.huffval[idx];
  }
};

// IDCT separable rápido (AAN simplificado → usamos IDCT directo con precomputed)
void idct8(const float in[64], float out[64]){
  // IDCT 2D directo con cosenos precalculados (suficiente para UI/web).
  // static local inicializado con lambda: seguro entre hilos (decodificamos
  // imágenes en paralelo).
  struct CosMat { float m[8][8]; };
  static const CosMat Cm = []{
    CosMat c{};
    for(int u=0;u<8;u++) for(int x=0;x<8;x++)
      c.m[u][x] = ((u==0)?std::sqrt(1.f/8.f):0.5f)*std::cos((2*x+1)*u*3.14159265f/16.f);
    return c;
  }();
  float tmp[64];
  // filas
  for(int y=0;y<8;y++){
    for(int x=0;x<8;x++){
      float s=0;
      for(int u=0;u<8;u++) s += Cm.m[u][x]*in[y*8+u];
      tmp[y*8+x]=s;
    }
  }
  // columnas
  for(int x=0;x<8;x++){
    for(int y=0;y<8;y++){
      float s=0;
      for(int v=0;v<8;v++) s += Cm.m[v][y]*tmp[v*8+x];
      out[y*8+x]=s;
    }
  }
}

} // namespace

std::shared_ptr<Image> decode_jpeg(const uint8_t* data, size_t len){
  if(len<4 || data[0]!=0xFF || data[1]!=0xD8) return nullptr;
  JpegDec j{data,len};
  if(!j.read_segments()) return nullptr;
  if(j.width<=0||j.height<=0||j.ncomp<1) return nullptr;
  if(j.width>20000||j.height>20000) return nullptr;

  // sampling máximo
  int maxh=1, maxv=1;
  for(int c=0;c<j.ncomp;c++){ maxh=std::max(maxh,j.h[c]); maxv=std::max(maxv,j.v[c]); }
  j.mcu_w = 8*maxh; j.mcu_h = 8*maxv;
  j.n_mcu_x = (j.width + j.mcu_w-1)/j.mcu_w;
  j.n_mcu_y = (j.height + j.mcu_h-1)/j.mcu_h;

  auto img = std::make_shared<Image>();
  img->w = j.width; img->h = j.height;
  img->rgba.assign((size_t)j.width*j.height*4, 255);

  // coeficientes por componente por MCU
  int comp_blocks[4] = {}; // bloques8x8 por dimensión de MCU
  for(int c=0;c<j.ncomp;c++) comp_blocks[c] = j.h[c]*j.v[c];

  int mcu_count = 0;
  struct TmpBlk { float d[64]; };
  std::vector<TmpBlk> mcu_store[4];
  int dc_pred[4] = {0,0,0,0};

  for(int my=0; my<j.n_mcu_y; my++){
    for(int mx=0; mx<j.n_mcu_x; mx++){
      // restart
      if(j.restart_interval && mcu_count>0 && mcu_count % j.restart_interval==0){
        j.align_bits();
        // buscar RSTn
        while(j.pos<j.len){
          if(j.d[j.pos]==0xFF && j.pos+1<j.len && j.d[j.pos+1]>=0xD0 && j.d[j.pos+1]<=0xD7){ j.pos+=2; break; }
          j.pos++;
        }
        j.bitcnt=0; j.bitbuf=0;
        for(int ci=0;ci<4;ci++) dc_pred[ci]=0;
      }
      mcu_count++;
      for(int c=0;c<4;c++) mcu_store[c].clear();
      for(int c=0;c<j.ncomp;c++){
        int nblocks = comp_blocks[c];
        // predicción DC por bloque se reinicia en scan (DC differential por bloque)
        // inicializar coeficientes
        for(int b=0;b<nblocks;b++){
          float coef[64]={};
          // DC
          int t = j.decode_huff(j.dc[j.tq[c]<4?j.tq[c]:0]);
          if(t<0) t=0;
          if(t>15) t=15;
          int diff = j.receive_extend(t);
          // predicción DC: necesitamos estado por componente — uso simplificado:
          dc_pred[c] += diff;
          coef[0] = (float)dc_pred[c];
          // AC
          int k=1;
          while(k<64){
            int rs = j.decode_huff(j.ac[j.tq[c]<4?j.tq[c]:0]);
            if(rs<0) break;
            int s = rs&15, r = rs>>4;
            if(s==0){ if(r==15){ k+=16; continue; } else break; }
            k += r;
            if(k>=64) break;
            static const int ZIGZAG[64] = {
              0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,
              21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,
              60,61,54,47,55,62,63};
            int zz = ZIGZAG[k];
            coef[zz] = (float)j.receive_extend(s);
            k++;
          }
          // desquantizar + IDCT
          const int* qt = j.qtable[j.tq[c]];
          float fin[64], fout[64];
          for(int i=0;i<64;i++) fin[i] = coef[i] * (float)qt[i];
          idct8(fin, fout);
          for(int i=0;i<64;i++) fout[i] += 128.f;
          // almacenar en plano del componente
          int bw = j.h[c], bh = j.v[c];
          int bx = b % bw, by = b / bw;
          // plano por componente a resolución completa MCU
          size_t need = (size_t)(my*j.mcu_h/8 * j.mcu_w/8 + mx*j.mcu_w/8) * 64 * nblocks;
          (void)need;
          // simplificado: componemos directamente al final por píxel — guardamos bloques temporalmente
          TmpBlk tb; memcpy(tb.d, fout, sizeof tb.d);
          mcu_store[c].push_back(tb);
        }
      }
      // componer MCU
      for(int y=0;y<j.mcu_h;y++){
        int py = my*j.mcu_h + y;
        if(py>=j.height) break;
        for(int x=0;x<j.mcu_w;x++){
          int px = mx*j.mcu_w + x;
          if(px>=j.width) continue;
          float Y=128,Cb=128,Cr=128;
          if(j.ncomp>=3){
            // Y del primer componente
            {
              int bx = x, by = y;
              int blk_idx = (by/8) * j.h[0] + (bx/8);
              auto& store = mcu_store[0];
              if(blk_idx < (int)store.size()){
                int ox = bx%8, oy = by%8;
                Y = store[blk_idx].d[oy*8+ox];
              }
            }
            {
              int sx = x * j.h[1] / maxh, sy = y * j.v[1] / maxv;
              int blk_idx = (sy/8) * j.h[1] + (sx/8);
              auto& store = mcu_store[1];
              if(blk_idx < (int)store.size()){
                int ox = sx%8, oy = sy%8;
                Cb = store[blk_idx].d[oy*8+ox];
              }
            }
            {
              int sx = x * j.h[2] / maxh, sy = y * j.v[2] / maxv;
              int blk_idx = (sy/8) * j.h[2] + (sx/8);
              auto& store = mcu_store[2];
              if(blk_idx < (int)store.size()){
                int ox = sx%8, oy = sy%8;
                Cr = store[blk_idx].d[oy*8+ox];
              }
            }
            float r = Y + 1.402f*(Cr-128);
            float g = Y - 0.344136f*(Cb-128) - 0.714136f*(Cr-128);
            float b = Y + 1.772f*(Cb-128);
            uint8_t* d = img->rgba.data() + ((size_t)py*j.width+px)*4;
            d[0]=(uint8_t)std::clamp(r,0.f,255.f);
            d[1]=(uint8_t)std::clamp(g,0.f,255.f);
            d[2]=(uint8_t)std::clamp(b,0.f,255.f);
            d[3]=255;
          } else {
            int bx=x, by=y;
            int blk_idx=(by/8)*j.h[0]+(bx/8);
            auto& store = mcu_store[0];
            float v=128;
            if(blk_idx<(int)store.size()){
              int ox=bx%8, oy=by%8;
              v = store[blk_idx].d[oy*8+ox];
            }
            uint8_t* d = img->rgba.data()+((size_t)py*j.width+px)*4;
            uint8_t vv=(uint8_t)std::clamp(v,0.f,255.f);
            d[0]=d[1]=d[2]=vv; d[3]=255;
          }
        }
      }
      if(j.marker_hit && j.last_marker>=0xD0 && j.last_marker<=0xD7){
        j.marker_hit=false;
      }
      if(j.marker_hit && j.last_marker==0xD9) break;
    }
    if(j.marker_hit && j.last_marker==0xD9) break;
  }
  return img;
}

// ======================== dispatcher ========================
std::shared_ptr<Image> decode_image(const uint8_t* data, size_t len){
  if(!data || len<4) return nullptr;
  if(len>=8 && data[0]==137 && data[1]=='P' && data[2]=='N' && data[3]=='G')
    return decode_png(data,len);
  if(data[0]==0xFF && data[1]==0xD8)
    return decode_jpeg(data,len);
  if(len>=6 && !memcmp(data,"GIF8",4))
    return decode_gif(data,len);
  // WebP/SVG/BMP: no soportados aún
  return nullptr;
}
std::shared_ptr<Image> decode_image(const std::vector<uint8_t>& data){
  return decode_image(data.data(), data.size());
}

} // namespace jp
