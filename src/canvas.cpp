// canvas.cpp — codificación PNG desde cero (usa inflate.cpp para deflate)
#include "canvas.hpp"
#include "inflate.hpp"
#include <cstring>
#include <algorithm>

namespace jp {

Canvas Canvas::cropped(int x, int y, int cw, int ch) const {
  Canvas out(cw, ch);
  for(int j=0;j<ch;j++){
    int sy = y+j;
    if(sy<0||sy>=h) continue;
    int dy = j;
    if(sy>=0 && sy<h){
      for(int i=0;i<cw;i++){
        int sx = x+i;
        if(sx<0||sx>=w) continue;
        memcpy(out.at(i,dy), at(sx,sy), 4);
      }
    }
  }
  return out;
}

static void put32(std::vector<uint8_t>& v, uint32_t n){
  v.push_back((uint8_t)(n>>24)); v.push_back((uint8_t)(n>>16));
  v.push_back((uint8_t)(n>>8)); v.push_back((uint8_t)n);
}
static void put_chunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& data){
  put32(out, (uint32_t)data.size());
  size_t type_off = out.size();
  out.insert(out.end(), type, type+4);
  out.insert(out.end(), data.begin(), data.end());
  uint32_t crc = crc32(out.data()+type_off, 4 + data.size());
  put32(out, crc);
}

static std::vector<uint8_t> encode_rgba(int W, int H, const uint8_t* pixels){
  // filtro: none por fila (rápido; deflate se encarga)
  std::vector<uint8_t> raw;
  raw.reserve((size_t)H * (1 + (size_t)W*4));
  for(int y=0;y<H;y++){
    raw.push_back(0); // filter None
    const uint8_t* row = pixels + (size_t)y*W*4;
    raw.insert(raw.end(), row, row + (size_t)W*4);
  }
  auto idat = deflate_zlib(raw.data(), raw.size());

  std::vector<uint8_t> png;
  png.reserve(idat.size() + 128);
  static const uint8_t SIG[8] = {137,80,78,71,13,10,26,10};
  png.insert(png.end(), SIG, SIG+8);

  // IHDR
  std::vector<uint8_t> ihdr;
  put32(ihdr, (uint32_t)W);
  put32(ihdr, (uint32_t)H);
  ihdr.push_back(8);  // bit depth
  ihdr.push_back(6);  // RGBA
  ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);
  put_chunk(png, "IHDR", ihdr);
  put_chunk(png, "IDAT", idat);
  put_chunk(png, "IEND", {});
  return png;
}

std::vector<uint8_t> Canvas::encode_png() const {
  if(w<=0||h<=0) return {};
  return encode_rgba(w, h, px.data());
}

std::vector<uint8_t> Canvas::encode_png_region(const Canvas& src, int x, int y, int rw, int rh){
  if(rw<=0||rh<=0) return {};
  int x0 = std::max(0,x), y0 = std::max(0,y);
  int x1 = std::min(src.w, x+rw), y1 = std::min(src.h, y+rh);
  if(x0>=x1||y0>=y1) return {};
  Canvas region = src.cropped(x0, y0, x1-x0, y1-y0);
  return region.encode_png();
}

} // namespace jp
