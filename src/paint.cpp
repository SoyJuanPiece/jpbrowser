// paint.cpp — renderiza cajas: fondos, bordes, texto, imágenes, scroll, clips
#include "paint.hpp"
#include "util.hpp"
#include <cmath>
#include <algorithm>

namespace jp {

namespace {

struct PaintCtx {
  Canvas* c;
  const PaintOptions* opts;

  void paint_box(LayoutBox* b){
    if(!b) return;
    const Style* st = b->style;

    // coordenadas de pantalla
    float sx = b->x - opts->scroll_x + opts->clip_x;
    float sy = b->y - opts->scroll_y + opts->clip_y;

    // visibilidad de viewport (culling simple)
    if(sy > opts->clip_y + opts->viewport_h + 200) return;
    if(sy + b->h < opts->clip_y - 200) return;
    if(sx > opts->clip_x + opts->viewport_w + 400) return;
    if(sx + b->w < opts->clip_x - 400) return;

    // establecer clip si hay overflow
    bool clipped = false;
    if(st && (st->overflow_x!=Overflow::Visible || st->overflow_y!=Overflow::Visible)){
      int cx = (int)std::floor(sx);
      int cy = (int)std::floor(sy);
      int cw = (int)std::ceil(b->w);
      int ch = (int)std::ceil(b->h);
      // intersectar con clip padre actual
      RectI old = c->clip;
      int nx = std::max(old.x, cx), ny = std::max(old.y, cy);
      int nx1 = std::min(old.x+old.w, cx+cw), ny1 = std::min(old.y+old.h, cy+ch);
      c->set_clip(nx, ny, nx1-nx, ny1-ny);
      clipped = true;
    }

    // background
    if(st){
      Color bg = st->background_color;
      bool paint_bg = bg.a > 0;
      // hover de enlace → tinte suave
      if(b->href.empty()==false && opts->hover_el && b->el && b->el->tag=="a"){
        // el hover se resuelve por elemento; el background del <a> se pinta igual
      }
      if(paint_bg && (b->kind==LayoutBox::Block || b->kind==LayoutBox::Atomic ||
                      b->kind==LayoutBox::Anonymous)){
        int ix = (int)std::floor(sx), iy = (int)std::floor(sy);
        int iw = (int)std::ceil(b->w), ih = (int)std::ceil(b->h);
        // border-radius en % (50% = círculo): antes solo se leía .px y se perdía
        float radius = 0;
        const Length& br0 = st->border_radius[0];
        if(br0.is_percent) radius = std::min(iw, ih) * br0.percent / 100.f;
        else if(br0.px > 0) radius = br0.px;
        radius = std::min(radius, std::min(iw, ih) * 0.5f);
        if(radius > 0.5f)
          c->fill_round_rect(ix, iy, iw, ih, radius, bg);
        else
          c->fill_rect(ix, iy, iw, ih, bg);
      }
      // bordes
      if(b->kind==LayoutBox::Block || b->kind==LayoutBox::Atomic ||
         b->kind==LayoutBox::Anonymous){
        int ix = (int)std::floor(sx), iy = (int)std::floor(sy);
        int iw = (int)std::ceil(b->w), ih = (int)std::ceil(b->h);
        int bl = (int)b->border_left, bt = (int)b->border_top;
        int br = (int)b->border_right, bb = (int)b->border_bottom;
        if(bl>0 && st->border_style[3]!=BorderStyle::None)
          c->fill_rect(ix, iy, bl, ih, st->border_color[3].a?st->border_color[3]:Color{128,128,128,255});
        if(br>0 && st->border_style[1]!=BorderStyle::None)
          c->fill_rect(ix+iw-br, iy, br, ih, st->border_color[1].a?st->border_color[1]:Color{128,128,128,255});
        if(bt>0 && st->border_style[0]!=BorderStyle::None)
          c->fill_rect(ix, iy, iw, bt, st->border_color[0].a?st->border_color[0]:Color{128,128,128,255});
        if(bb>0 && st->border_style[2]!=BorderStyle::None)
          c->fill_rect(ix, iy+ih-bb, iw, bb, st->border_color[2].a?st->border_color[2]:Color{128,128,128,255});
      }
    }

    // marcadores de lista (li): disc/circle/square/decimal
    if(b->kind==LayoutBox::Block && st && st->display==Display::ListItem &&
       st->list_style_type!=ListStyleType::None && b->el){
      paint_list_marker(b, st, sx, sy);
    }

    // imágenes
    if(b->is_image && b->image && b->image->valid()){
      int ix = (int)std::floor(sx + b->border_left + b->padding_left);
      int iy = (int)std::floor(sy + b->border_top + b->padding_top);
      float cw = b->content_w(), ch = b->content_h();
      // escalado simple nearest-neighbor si el tamaño difiere
      int dw = (int)std::ceil(cw), dh = (int)std::ceil(ch);
      if(dw>0 && dh>0){
        auto& img = *b->image;
        if(img.w==dw && img.h==dh){
          c->blit_rgba(ix, iy, dw, dh, img.rgba.data());
        } else {
          // escalar
          std::vector<uint8_t> tmp((size_t)dw*dh*4);
          for(int y=0;y<dh;y++){
            int syi = y * img.h / dh;
            for(int x=0;x<dw;x++){
              int sxi = x * img.w / dw;
              const uint8_t* s = img.rgba.data() + ((size_t)syi*img.w+sxi)*4;
              uint8_t* d = tmp.data() + ((size_t)y*dw+x)*4;
              d[0]=s[0]; d[1]=s[1]; d[2]=s[2]; d[3]=s[3];
            }
          }
          c->blit_rgba(ix, iy, dw, dh, tmp.data());
        }
      }
    }

    // texto
    if(b->kind==LayoutBox::Text && !b->run.text.empty() && b->run.font){
      paint_text_run(b, sx, sy);
    }

    // hijos
    for(auto& child : b->children)
      paint_box(child.get());

    if(clipped) c->reset_clip();
    // nota: reset al clip completo; el clip de overflow anidado se reconstruye
    // arriba hacia abajo — para anidamiento correcto guardar/restaurar:
    // (simplificación: aceptamos pérdida de clip anidado en overflow profundo)
  }

  // primer baseline de texto descendiente (para alinear el marcador)
  float first_baseline(LayoutBox* b){
    if(!b) return -1;
    if(b->kind==LayoutBox::Text && !b->run.text.empty()) return b->run.y;
    for(auto& c : b->children){
      float r = first_baseline(c.get());
      if(r >= 0) return r;
    }
    return -1;
  }

  void paint_list_marker(LayoutBox* b, const Style* st, float sx, float sy){
    // ordinal decimal = nº de hermanos <li> anteriores
    std::string marker;
    switch(st->list_style_type){
      case ListStyleType::Circle:  marker = "\u25CB"; break; // ◯
      case ListStyleType::Square:  marker = "\u25AA"; break; // ▪
      case ListStyleType::Decimal: {
        int nth = 1;
        if(b->el && b->el->parent){
          Node* par = b->el->parent;
          for(auto& sib : par->children){
            if(sib.get() == (Node*)b->el) break;
            if(sib->type==Node::ElementNode){
              Element* e = static_cast<Element*>(sib.get());
              if(e->tag=="li") nth++;
            }
          }
        }
        marker = std::to_string(nth) + ".";
        break;
      }
      case ListStyleType::Disc:
      default: marker = "\u2022"; break; // •
    }

    auto& db = FontDb::get();
    std::string generic = "sans-serif";
    if(!st->font_family.empty()){
      std::string lf = to_lower(st->font_family.back());
      if(lf=="monospace") generic="monospace";
      else if(lf=="serif") generic="serif";
    }
    auto font = db.resolve(st->font_family, generic,
                           st->font_weight, st->font_style==FontStyle::Italic);
    if(!font) font = db.default_sans();
    if(!font) return;

    float size = st->font_size;
    float upem = font->units_per_em();
    float ascent = font->ascent() * size / upem;

    // baseline de la primera línea del li
    float baseline = first_baseline(b);
    if(baseline < 0) baseline = b->content_y() + ascent;
    float pen_y = baseline - opts->scroll_y + opts->clip_y;

    // x: en el gutter de padding izquierdo; decimal alineado a la derecha del gutter
    float mw = measure_text_width(font.get(), size, marker, st->letter_spacing);
    float content_x = b->content_x();
    float gutter = content_x - 6; // borde derecho del gutter
    float pen_x;
    if(st->list_style_type==ListStyleType::Decimal)
      pen_x = gutter - mw;        // "3." termina junto al texto
    else
      pen_x = gutter - mw*0.6f;   // símbolo casi centrado en el gutter
    // sin clamp contra b->x: el gutter es el padding-left del ul (a la izq. de li.x)
    pen_x = pen_x - opts->scroll_x + opts->clip_x;

    Color color = st->color;
    Font* f = font.get();
    size_t i = 0;
    while(i < marker.size()){
      uint32_t cp; int k = utf8_decode(marker.data()+i, marker.size()-i, cp);
      if(!k){ i++; continue; }
      i += k;
      uint32_t gid = f->glyph_for_codepoint(cp);
      bool oblique = st->font_style==FontStyle::Italic && !f->is_italic();
      GlyphBitmap gb = f->rasterize(gid, size, oblique);
      if(gb.w>0 && gb.h>0 && !gb.cover.empty()){
        int dx = (int)std::floor(pen_x + gb.left + 0.5f);
        int dy = (int)std::floor(pen_y + gb.top + 0.5f);
        c->draw_coverage(dx, dy, gb.w, gb.h, gb.cover.data(), color);
      }
      pen_x += gb.advance + st->letter_spacing;
    }
  }

  void paint_text_run(LayoutBox* b, float sx, float sy){
    (void)sy;
    const TextRun& run = b->run;
    const Style* st = run.style;
    if(!st || !run.font) return;

    Color color = st->color;
    // hover de enlace: subrayar más y cambiar color
    bool is_link = !run.href.empty();
    bool hovered = opts->hover_el && run.el && opts->hover_el==run.el;
    if(is_link && hovered){
      color = Color{0, 60, 170, 255};
    } else if(is_link && st){
      color = st->color;
    }

    float baseline = run.y - opts->scroll_y + opts->clip_y;
    float pen_x = run.x - opts->scroll_x + opts->clip_x;
    float size = run.size;
    Font* f = run.font.get();

    // dibujar glifos
    size_t i = 0;
    std::string_view txt = run.text;
    float letter_spacing = st->letter_spacing;
    while(i < txt.size()){
      uint32_t cp; int k = utf8_decode(txt.data()+i, txt.size()-i, cp);
      if(!k){ i++; continue; }
      i += k;
      if(cp=='\n') continue;
      uint32_t gid = f->glyph_for_codepoint(cp);
      bool oblique = st->font_style==FontStyle::Italic && !f->is_italic();
      GlyphBitmap gb = f->rasterize(gid, size, oblique);
      if(gb.w>0 && gb.h>0 && !gb.cover.empty()){
        int dx = (int)std::floor(pen_x + gb.left + 0.5f);
        int dy = (int)std::floor(baseline + gb.top + 0.5f);
        c->draw_coverage(dx, dy, gb.w, gb.h, gb.cover.data(), color);
      }
      pen_x += gb.advance + letter_spacing;
    }

    // subrayado / tachado
    if(st->text_decoration != TextDecoration::None || (is_link && hovered)){
      int x0 = (int)std::floor(pen_x == 0 ? 0 : 0);
      int ux0 = (int)std::floor(run.x - opts->scroll_x + opts->clip_x);
      int ux1 = (int)std::floor(run.x + run.width - opts->scroll_x + opts->clip_x);
      int uy = (int)std::floor(baseline + size*0.1f);
      if(st->text_decoration==TextDecoration::Underline || (is_link && hovered))
        c->hline(ux0, ux1, uy, color);
      else if(st->text_decoration==TextDecoration::LineThrough)
        c->hline(ux0, ux1, (int)std::floor(baseline - size*0.3f), color);
      else if(st->text_decoration==TextDecoration::Overline)
        c->hline(ux0, ux1, (int)std::floor(baseline - size*0.85f), color);
      (void)x0;
    }
  }
};

} // namespace

void paint_document(Canvas& c, LayoutResult& lr, const PaintOptions& opts){
  if(!lr.root) return;
  PaintCtx ctx;
  ctx.c = &c;
  ctx.opts = &opts;
  c.reset_clip();
  // fondo del viewport: propagación del root (como Chrome) — si html/body
  // tiene background, cubre TODO el frame; si no, blanco por defecto
  Color viewport_bg{255,255,255,255};
  const Style* bgst = nullptr;
  if(lr.root->style && lr.root->style->background_color.a > 0){
    bgst = lr.root->style;
  } else {
    // el fondo de <body> se propaga al viewport (no el del primer hijo, que
    // suele ser <head>): sin esto quedaba una banda blanca bajo el contenido.
    for(auto& ch : lr.root->children){
      if(ch && ch->el && ch->el->tag == "body" && ch->style &&
         ch->style->background_color.a > 0){
        bgst = ch->style;
        break;
      }
    }
  }
  if(bgst) viewport_bg = bgst->background_color;
  c.fill_rect((int)opts.clip_x, (int)opts.clip_y, (int)opts.viewport_w, (int)opts.viewport_h,
              viewport_bg);
  ctx.paint_box(lr.root.get());
}

// ======================== hit-testing ========================
namespace {

LayoutBox* deepest_at(LayoutBox* b, float x, float y){
  if(!b) return nullptr;
  if(!b->contains(x,y)) return nullptr;
  LayoutBox* best = b;
  // orden inverso: el último hijo pintado está encima
  for(auto it = b->children.rbegin(); it != b->children.rend(); ++it){
    LayoutBox* hit = deepest_at(it->get(), x, y);
    if(hit) return hit;
  }
  return best;
}

Element* find_link_ancestor(LayoutBox* b, LayoutBox* leaf){
  // caminar desde leaf hacia arriba buscando href — perdemos padres en el árbol,
  // usamos el href guardado en la caja
  (void)b;
  if(leaf && !leaf->href.empty()) return leaf->el;
  return nullptr;
}

} // namespace

std::string hit_test_link(LayoutResult& lr, float doc_x, float doc_y){
  if(!lr.root) return "";
  LayoutBox* leaf = deepest_at(lr.root.get(), doc_x, doc_y);
  while(leaf){
    if(!leaf->href.empty()) return leaf->href;
    // buscar en ancestros... no hay puntero padre; usar href de la caja más profunda con href
    break;
  }
  // alternativa: recorrer todo buscando la caja con href más específica que contenga el punto
  std::string best;
  float best_area = 1e18f;
  std::function<void(LayoutBox*)> walk = [&](LayoutBox* b){
    if(!b || !b->contains(doc_x, doc_y)) return;
    if(!b->href.empty()){
      float area = b->w * b->h;
      if(area < best_area){ best_area = area; best = b->href; }
    }
    for(auto& c : b->children) walk(c.get());
  };
  walk(lr.root.get());
  return best;
}

Element* hit_test_element(LayoutResult& lr, float doc_x, float doc_y){
  if(!lr.root) return nullptr;
  Element* best = nullptr;
  float best_area = 1e18f;
  std::function<void(LayoutBox*)> walk = [&](LayoutBox* b){
    if(!b || !b->contains(doc_x, doc_y)) return;
    if(b->el){
      float area = b->w * b->h;
      if(area <= best_area){ best_area = area; best = b->el; }
    }
    for(auto& c : b->children) walk(c.get());
  };
  walk(lr.root.get());
  return best;
}

} // namespace jp
