// canvas.hpp — framebuffer RGBA + primitivas de dibujo + codificación PNG (desde cero)
#pragma once
#include <vector>
#include <cstdint>
#include <string>
#include <string_view>
#include "css.hpp"
#include <algorithm>
#include <cmath>

namespace jp {

struct RectI { int x=0,y=0,w=0,h=0; bool empty() const { return w<=0||h<=0; } };

class Canvas {
public:
  Canvas() = default;
  Canvas(int w, int h){ resize(w,h); }

  int w = 0, h = 0;
  std::vector<uint8_t> px; // RGBA8

  void resize(int nw, int nh){
    w = nw; h = nh;
    px.assign((size_t)std::max(0,w) * std::max(0,h) * 4, 0);
    reset_clip();
  }
  RectI clip; // rect de recorte actual (inicializado al completo en resize)
  void set_clip(int x, int y, int cw, int ch){
    int x0=std::max(0,x), y0=std::max(0,y);
    int x1=std::min(w,x+cw), y1=std::min(h,y+ch);
    clip = {x0,y0,std::max(0,x1-x0),std::max(0,y1-y0)};
  }
  void reset_clip(){ clip = {0,0,w,h}; }
  inline bool clipped(int x, int y) const {
    return x<clip.x || y<clip.y || x>=clip.x+clip.w || y>=clip.y+clip.h;
  }
  uint8_t* at(int x, int y){ return px.data() + ((size_t)y*w + x)*4; }
  const uint8_t* at(int x, int y) const { return px.data() + ((size_t)y*w + x)*4; }

  void clear(Color c){
    for(size_t i=0;i<px.size();i+=4){ px[i]=c.r; px[i+1]=c.g; px[i+2]=c.b; px[i+3]=c.a; }
  }

  // blending source-over en un píxel
  void blend(int x, int y, Color c, float coverage = 1.f){
    if((unsigned)x>=(unsigned)w || (unsigned)y>=(unsigned)h) return;
    if(clipped(x,y)) return; // fuera del clip actual
    float a = (c.a/255.f) * coverage;
    if(a <= 0.f) return;
    uint8_t* p = at(x,y);
    if(a >= 0.999f){ p[0]=c.r; p[1]=c.g; p[2]=c.b; p[3]=255; return; }
    float ia = 1.f - a;
    p[0] = (uint8_t)(c.r*a + p[0]*ia + 0.5f);
    p[1] = (uint8_t)(c.g*a + p[1]*ia + 0.5f);
    p[2] = (uint8_t)(c.b*a + p[2]*ia + 0.5f);
    p[3] = (uint8_t)std::min(255.f, 255.f*a + p[3]*ia + 0.5f);
  }

  void fill_rect(int x, int y, int rw, int rh, Color c){
    int x0 = std::max(0,x), y0 = std::max(0,y);
    int x1 = std::min(w, x+rw), y1 = std::min(h, y+rh);
    x0 = std::max(x0, clip.x); y0 = std::max(y0, clip.y);
    x1 = std::min(x1, clip.x+clip.w); y1 = std::min(y1, clip.y+clip.h);
    if(x0>=x1 || y0>=y1) return;
    if(c.a == 255){
      for(int yy=y0; yy<y1; yy++){
        uint8_t* p = at(x0,yy);
        for(int xx=x0; xx<x1; xx++){ p[0]=c.r; p[1]=c.g; p[2]=c.b; p[3]=255; p+=4; }
      }
    } else {
      for(int yy=y0; yy<y1; yy++)
        for(int xx=x0; xx<x1; xx++) blend(xx,yy,c);
    }
  }

  // rect con bordes redondeados (AA por distancia signed)
  void fill_round_rect(int x, int y, int rw, int rh, float radius, Color c){
    if(rw<=0 || rh<=0) return;
    radius = std::min(radius, std::min(rw,rh)/2.f);
    if(radius < 0.5f){ fill_rect(x,y,rw,rh,c); return; }
    int x0 = std::max(0,x-2), y0 = std::max(0,y-2);
    int x1 = std::min(w, x+rw+2), y1 = std::min(h, y+rh+2);
    x0 = std::max(x0, clip.x); y0 = std::max(y0, clip.y);
    x1 = std::min(x1, clip.x+clip.w); y1 = std::min(y1, clip.y+clip.h);
    float fx = (float)x, fy = (float)y, fw = (float)rw, fh = (float)rh, fr = radius;
    for(int yy=y0; yy<y1; yy++){
      for(int xx=x0; xx<x1; xx++){
        // caja local centrada en píxel
        float lx = xx + 0.5f - fx;
        float ly = yy + 0.5f - fy;
        // caja interior (centro del borde redondeado)
        float qx = std::fabs(lx - fw*0.5f) - (fw*0.5f - fr);
        float qy = std::fabs(ly - fh*0.5f) - (fh*0.5f - fr);
        float ax = std::max(qx, 0.f), ay = std::max(qy, 0.f);
        float dist = std::sqrt(ax*ax + ay*ay) + std::min(std::max(qx,qy), 0.f) - fr;
        float cov = std::clamp(0.5f - dist, 0.f, 1.f);
        if(cov > 0) blend(xx, yy, c, cov);
      }
    }
  }

  // borde de rect (4 lados)
  void stroke_rect(int x, int y, int rw, int rh, int thickness, Color c){
    fill_rect(x, y, rw, thickness, c);
    fill_rect(x, y+rh-thickness, rw, thickness, c);
    fill_rect(x, y+thickness, thickness, rh-2*thickness, c);
    fill_rect(x+rw-thickness, y+thickness, thickness, rh-2*thickness, c);
  }

  void hline(int x0, int x1, int y, Color c){
    if(y<0||y>=h) return;
    fill_rect(std::min(x0,x1), y, std::abs(x1-x0)+1, 1, c);
  }
  void vline(int x, int y0, int y1, Color c){
    if(x<0||x>=w) return;
    fill_rect(x, std::min(y0,y1), 1, std::abs(y1-y0)+1, c);
  }

  // pega un bitmap de cobertura (glifo) en (dx, dy) = esquina superior izquierda
  void draw_coverage(int dx, int dy, int gw, int gh, const uint8_t* cov, Color color){
    for(int j=0;j<gh;j++){
      int yy = dy+j;
      if(yy<0||yy>=h) continue;
      const uint8_t* row = cov + (size_t)j*gw;
      for(int i=0;i<gw;i++){
        if(row[i]==0) continue;
        blend(dx+i, yy, color, row[i]/255.f);
      }
    }
  }

  // pega RGBA
  void blit_rgba(int dx, int dy, int sw, int sh, const uint8_t* src, float alpha=1.f){
    for(int j=0;j<sh;j++){
      int yy = dy+j;
      if(yy<0||yy>=h) continue;
      for(int i=0;i<sw;i++){
        int xx = dx+i;
        if(xx<0||xx>=w) continue;
        const uint8_t* s = src + ((size_t)j*sw+i)*4;
        Color c{s[0],s[1],s[2],(uint8_t)(s[3]*alpha)};
        blend(xx,yy,c);
      }
    }
  }

  // recorta copia (para scroll de contenido)
  Canvas cropped(int x, int y, int cw, int ch) const;

  // PNG (RGBA) — usa deflate propio
  std::vector<uint8_t> encode_png() const;
  static std::vector<uint8_t> encode_png_region(const Canvas& src, int x, int y, int w, int h);
};

} // namespace jp
